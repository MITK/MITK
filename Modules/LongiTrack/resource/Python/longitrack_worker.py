# ============================================================================
#
# The Medical Imaging Interaction Toolkit (MITK)
#
# Copyright (c) German Cancer Research Center (DKFZ)
# All rights reserved.
#
# Use of this source code is governed by a 3-clause BSD license that can be
# found in the LICENSE file.
#
# ============================================================================

# The LongiTrack backend client in a worker of mitk::LongiTrack::WorkerBackend.
#
# MITK addresses scans by the paths of its local scan files. This module
# uploads them and keeps their paths on the server, which belong to the
# client's backend session and change with it.
#
# The client is BackendClient of the longitrack-napari package, installed
# without its dependencies: no other package ships it, and its import needs
# nothing beyond longitrack-backend.

import functools
import json
import os
import sys
import threading

import mitk_worker

# The backend reports errors as text only. These are parts of its messages at
# the pinned revision.
_EXPIRED_SESSION = 'Unknown or expired backend session'
_NOT_INITIALIZED = 'Initialize the model'
_INCOMPATIBLE = 'did not identify itself as a compatible LongiTrack backend'

_CLIENT_MODULE = 'longitrack_napari.backend.client'

_POLL_SECONDS = 0.02


class Cancelled(Exception):
    """MITK asked to cancel the call."""


class ConnectionFailed(Exception):
    """The backend could not be reached, or did not accept the key."""


class IncompatibleBackend(Exception):
    """The server is no LongiTrack backend of protocol 1."""


class RequestRejected(Exception):
    """The backend rejected a request."""


_settings = None
_client = None
_model_location = ''

# The location of the last initialize this worker started. None before the
# first, so that every worker initializes before its first request sequence
# (see _with_backend): that also clears what an earlier worker left in the
# backend's scan cache, which no session end does.
_initialized_location = None
_model = None

# Local scan path -> its path on the server, for the scans the current
# client uploaded.
_uploaded = {}

# Local scan paths whose scans the backend holds for this client.
_loaded = set()

# Server paths the backend may hold for this worker that no scan in _loaded
# stands for: those an earlier client loaded, and those of a load that was
# cancelled or failed.
_stale = []


def check_install(distributions, cache):
    """Reports the installed distributions and whether the client imports."""
    import importlib.metadata

    _use_cache(cache)
    packages = {}

    for name in distributions:
        try:
            distribution = importlib.metadata.distribution(name)
        except importlib.metadata.PackageNotFoundError:
            packages[name] = None
            continue

        # pip records where a package came from; for an archive URL, the
        # revision is visible only there.
        direct_url = distribution.read_text('direct_url.json')
        packages[name] = {
            'version': distribution.version,
            'url': json.loads(direct_url).get('url') if direct_url else None,
        }

    try:
        _client_module()
        import_error = None
    except Exception as error:
        import_error = f'{type(error).__name__}: {error}'

    return {'packages': packages, 'import_error': import_error}


# The key functions do without _public: it would turn FileExistsError and
# PermissionError, which are OSErrors, into a failed backend connection. MITK
# tells their errors apart by the Python type. Both set the cache folder
# before the import, since importing longitrack_backend creates its cache
# folders.

def create_identity(name, force, cache):
    """Creates a backend key with the client's remote_identity tooling."""
    _use_cache(cache)
    from longitrack_backend import remote_identity

    private_path, public_path, fingerprint = remote_identity.create_identity(name, force=force)
    return {'private': str(private_path), 'public': str(public_path), 'fingerprint': fingerprint}


def identity_folder(cache):
    """The folder in which the client's tooling keeps keys by name."""
    _use_cache(cache)
    from longitrack_backend import remote_identity

    return str(remote_identity.IDENTITY_DIR)


def _public(function):
    """Turns what a call raises into the exceptions MITK distinguishes."""
    @functools.wraps(function)
    def call(*args, **kwargs):
        try:
            return function(*args, **kwargs)
        except (Cancelled, ConnectionFailed, IncompatibleBackend, RequestRejected):
            raise
        except OSError as error:
            raise ConnectionFailed(f'The connection to the LongiTrack backend failed: {_describe(error)}') from error
        except Exception as error:
            if _is_backend_error(error):
                raise RequestRejected(str(error)) from error
            raise

    return call


@_public
def connect(host, port, private_key, cache):
    global _settings

    _use_cache(cache)
    _settings = (host, int(port), private_key or None)
    _connect()
    return _result()


@_public
def close():
    """Ends the session on the backend, best effort; a cancel ends the wait for it."""
    if _client is not None:
        _run(_client, lambda progress: _client.shutdown())

    return _result()


@_public
def prepare(scans, model_location):
    _set_model_location(model_location)
    _with_backend(lambda: _prepare([str(scan) for scan in scans]))
    return _result()


@_public
def propagate(baseline_scan, followup_scan, points, followup_shape, refinement_steps, model_location):
    _set_model_location(model_location)
    scans = [str(baseline_scan), str(followup_scan)]

    def run():
        _ensure(scans)
        baseline, followup = _uploaded[scans[0]], _uploaded[scans[1]]
        return _request(lambda progress: _client.propagate(
            baseline, followup, points, followup_shape, refinement_steps, progress=progress))

    proposals = _with_backend(run)

    return _result(proposals=[{
        'followup_index': None if proposal.followup_index is None else [float(c) for c in proposal.followup_index],
        'out_of_bounds': bool(proposal.out_of_bounds),
        'error': proposal.error,
    } for proposal in proposals])


@_public
def track(baseline_scan, baseline_point, followup_scan, followup_point, segment_baseline, disable_tta, model_location,
          followup_mask, baseline_mask=None):
    """Segments one lesion; writes each mask into its full-size buffer."""
    _set_model_location(model_location)
    baseline_scan, followup_scan = str(baseline_scan), str(followup_scan)
    scans = list(dict.fromkeys([baseline_scan, followup_scan]))

    def run():
        _ensure(scans)
        baseline, followup = _uploaded[baseline_scan], _uploaded[followup_scan]
        return _request(lambda progress: _client.track(
            baseline, baseline_point, followup, followup_point, segment_baseline=bool(segment_baseline),
            disable_tta=bool(disable_tta), progress=progress))

    response = _with_backend(run)

    # Nothing in MITK shows them; the worker's log keeps them for whoever looks into a result.
    for note in response.get('notes') or []:
        print(f'LongiTrack backend: {note}', file=sys.stderr)

    result = {'followup': _write_mask(response.get('followup'), followup_mask)}

    if segment_baseline:
        result['baseline'] = _write_mask(response.get('baseline'), baseline_mask)

    return _result(**result)


@_public
def release(scan):
    scan = str(scan)

    # Forgotten once the backend released it, also when the release was
    # cancelled, which the backend finishes; after a failed one the next
    # preparation, or a reconnect, releases it.
    if scan in _loaded:
        try:
            released = _release(_uploaded[scan])
        except Cancelled:
            _loaded.discard(scan)
            raise
        if released:
            _loaded.discard(scan)

    return _result()


def _use_cache(cache):
    # Importing the client creates the backend package's cache folders, by
    # default under the home directory. An empty path would put them into the
    # working directory.
    if cache:
        os.environ['LONGITRACK_CACHE'] = cache


def _client_module():
    __import__(_CLIENT_MODULE)
    return sys.modules[_CLIENT_MODULE]


def _is_backend_error(error):
    # Not imported here: a failed import must not hide the original error.
    module = sys.modules.get(_CLIENT_MODULE)
    return module is not None and isinstance(error, module.BackendError)


def _describe(error):
    return str(error) or type(error).__name__


def _result(**fields):
    return {**fields, 'model': _model}


def _set_model_location(location):
    global _model_location
    _model_location = location or ''


def _report(message):
    mitk_worker.report_progress(message=message)


def _run(client, work):
    """Runs one request of the client on a thread of its own.

    The calling thread watches for a cancel meanwhile, so that it takes effect
    also while the backend sends nothing.
    """
    outcome = {}

    def target():
        try:
            outcome['result'] = work(_report)
        except BaseException as error:
            outcome['error'] = error

    thread = threading.Thread(target=target, name='longitrack request', daemon=True)
    thread.start()

    while thread.is_alive():
        thread.join(_POLL_SECONDS)

        if thread.is_alive() and mitk_worker.is_cancel_requested():
            # Closes the request's connection. The backend finishes the job
            # anyway, and its next request waits for that.
            client.cancel_active()
            raise Cancelled('Cancelled.')

    if 'error' in outcome:
        raise outcome['error']

    return outcome.get('result')


def _request(work):
    if _client is None:
        raise ConnectionFailed('Not connected to the LongiTrack backend.')

    return _run(_client, work)


def _connect():
    global _client

    client = _client_module().BackendClient()
    host, port, key = _settings

    try:
        _run(client, lambda progress: client.connect_tcp(host, port, key))
    except Cancelled:
        raise
    except ConnectionRefusedError as error:
        raise ConnectionFailed(
            f'Nothing accepts connections at {host}:{port}. Is the backend running, and is the port right?') from error
    except Exception as error:
        if _INCOMPATIBLE in str(error):
            raise IncompatibleBackend(f'{host}:{port} is not a compatible LongiTrack backend.') from error

        raise ConnectionFailed(
            f'Could not connect to the LongiTrack backend at {host}:{port}: {_describe(error)}') from error

    # A new client gets a new session, which knows none of the earlier
    # uploads. The backend still holds the scans the old one loaded.
    _stale.extend(_uploaded[scan] for scan in _loaded)
    _uploaded.clear()
    _loaded.clear()
    _client = client


def _initialize():
    global _initialized_location, _model

    location = _model_location

    # Counts as done from here on, also if it is cancelled: the backend
    # finishes the job anyway, and every initialize rebuilds its engine, which
    # every client's state goes with. If it never finished, the next request
    # says so and _with_backend initializes again.
    _initialized_location = location

    # The engine is rebuilt from here on, so it holds no scan; which model it
    # loads is known only once the initialize returns.
    _loaded.clear()
    _stale.clear()
    _model = None

    try:
        info = _request(lambda progress: _client.initialize(location or None, None, progress=progress))
    except Cancelled:
        raise
    except BaseException:
        _initialized_location = None
        raise

    _model = {
        'name': str(info.get('dataset') or ''),
        'folder': str(info.get('folder') or ''),
        'device': str(info.get('device') or ''),
    }


def _with_backend(run):
    """Runs a request sequence, after an initialize if one is due.

    An expired session is reopened once and the sequence run again, which
    uploads and loads its scans anew. An idle expiry and a server restart give
    the same error, but a restart also loses the model; the backend then says
    so, and the model is initialized once.
    """
    reconnected = False
    initialized = False

    while True:
        try:
            if _initialized_location != _model_location:
                _initialize()
                initialized = True

            return run()
        except Exception as error:
            if not _is_backend_error(error):
                raise

            message = str(error)

            if _EXPIRED_SESSION in message and not reconnected:
                _report('The backend session expired. Reconnecting...')
                _connect()
                reconnected = True
            elif _NOT_INITIALIZED in message and not initialized:
                _initialize()
                initialized = True
            else:
                raise


def _prepare(scans):
    """Makes the backend hold exactly these scans for this client.

    The backend's scan cache fails at its fifth scan. It holds a client's
    scans until they are released or an initialize rebuilds the engine, also
    after their session has ended.
    """
    for scan in [scan for scan in _loaded if scan not in scans]:
        try:
            released = _release(_uploaded[scan])
        except Cancelled:
            _loaded.discard(scan)
            raise
        if released:
            _loaded.discard(scan)

    # A stale path whose release fails is dropped: kept, it would be retried
    # forever while the session is expired.
    while _stale:
        _release(_stale.pop())

    if all(scan in _loaded for scan in scans):
        return

    for scan in scans:
        if scan not in _uploaded:
            _uploaded[scan] = _request(lambda progress, scan=scan: _client.upload_scan(scan, progress=progress))

    paths = [_uploaded[scan] for scan in scans]
    try:
        _request(lambda progress: _client.load_scans(paths, progress=progress))
        _request(lambda progress: _client.preload_registration_scans(paths, progress=progress))
    except Exception:
        # The backend may hold the scans: it finishes a cancelled load, and a
        # failure can come after the load. So the next preparation releases
        # them; meanwhile they count as not loaded, so a call loads them anew.
        _loaded.difference_update(scans)
        _stale.extend(paths)
        raise
    _loaded.update(scans)


def _ensure(scans):
    """Loads the scans of a call that the backend does not hold for this
    client, e.g. after a reconnect, an initialize, or a release by another
    call's preparation."""
    if not all(scan in _loaded for scan in scans):
        _prepare(scans)


def _release(path):
    """Returns whether the backend released the scan."""
    try:
        _request(lambda progress: _client.release_scan(path))
        return True
    except Cancelled:
        raise
    except Exception as error:
        print(f'LongiTrack: could not release {path} on the backend: {_describe(error)}', file=sys.stderr)
        return False


def _write_mask(entry, target):
    if entry is None or target is None:
        raise RequestRejected('The backend returned no mask.')

    voxels = int(entry.get('voxels') or 0)
    bounds = entry.get('bounds')

    if voxels > 0:
        if bounds is None:
            raise RequestRejected('The backend returned a mask without bounds.')

        region = tuple(slice(int(begin), int(end)) for begin, end in bounds)
        mask = entry['mask']

        if target[region].shape != mask.shape:
            raise RequestRejected(f'The backend returned a mask of shape {tuple(mask.shape)} for the bounds {bounds}.')

        target[region] = mask != 0

    return {
        'bounds': [[int(begin), int(end)] for begin, end in bounds] if bounds is not None else [[0, 0]] * 3,
        'voxels': voxels,
    }
