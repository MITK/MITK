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

# A stand-in for the LongiTrack client and its backend, for
# mitkLongiTrackWorkerBackendTest. Run before longitrack_worker, it registers
# itself as longitrack_napari.backend.client, so the worker module imports it
# without a test hook. It also stands in for the key tooling,
# longitrack_backend.remote_identity, so that no test reaches a real package
# or the user's home folder.
#
# The backend's state lives in a JSON file, so that it outlives a worker, as
# a server does, and the test can read and steer it between calls. The test
# puts the file's path in front of this source as _STATE_FILE.
#
# The backend's rules as the fake follows them: every request but a connect
# needs a known session; load_scans and track need an initialized model;
# initialize empties the scan cache; a job's effect stands even when its
# client cancels, since the server finishes it.

import importlib.metadata
import json
import os
import pathlib
import sys
import threading
import time
import types
import uuid


class BackendError(RuntimeError):
    pass


class PointPropagation:
    def __init__(self, baseline_index, followup_index, out_of_bounds, error):
        self.baseline_index = baseline_index
        self.followup_index = followup_index
        self.out_of_bounds = out_of_bounds
        self.error = error


def _load():
    with open(_STATE_FILE, encoding='utf-8') as file:
        return json.load(file)


def _save(state):
    with open(_STATE_FILE, 'w', encoding='utf-8') as file:
        json.dump(state, file)


def _options():
    return _load().get('options', {})


class BackendClient:
    def __init__(self):
        self._session = None
        self._lock = threading.Lock()
        self._active = 0
        self._cancel = threading.Event()

    def connect_tcp(self, host, port, private_key=None):
        # Like the real client's handshake, which cancel_active does not reach.
        time.sleep(_options().get('delays', {}).get('connect_tcp', 0))

        state = _load()
        error = state['options'].get('connect_error')
        state['calls'].append({'name': 'connect_tcp', 'host': host, 'port': port, 'key': private_key})

        if error == 'refused':
            _save(state)
            raise ConnectionRefusedError(10061, 'The target machine actively refused it')

        if error == 'incompatible':
            _save(state)
            raise BackendError('Endpoint did not identify itself as a compatible LongiTrack backend.')

        if error == 'authentication':
            _save(state)
            raise BackendError('authentication failed')

        self._session = uuid.uuid4().hex
        state['sessions'].append(self._session)
        _save(state)

    def shutdown(self):
        time.sleep(_options().get('delays', {}).get('shutdown', 0))
        state = _load()
        state['calls'].append({'name': 'close_session'})
        if self._session in state['sessions']:
            state['sessions'].remove(self._session)
        _save(state)

    def cancel_active(self):
        with self._lock:
            if self._active > 0:
                self._cancel.set()

    def initialize(self, location, device, progress=None):
        state = self._begin('initialize', location=location)
        state['initialized'] = location if location is not None else ''
        state['engine'] = []
        _save(state)
        self._work('initialize', progress, 'Loading the model...')
        return {'dataset': 'FakeLongiTrack', 'folder': '/models/fake', 'device': 'cpu', 'folds': [0]}

    def upload_scan(self, path, progress=None):
        state = self._begin('upload_scan', path=str(path))
        _save(state)
        return f'/srv/sessions/{self._session}/{os.path.basename(str(path))}'

    def load_scans(self, paths, progress=None):
        state = self._begin('load_scans', paths=list(paths))
        if state['initialized'] is None:
            _save(state)
            raise BackendError('Initialize the model before preparing scans.')
        state['engine'] = sorted(set(state['engine']) | set(paths))
        _save(state)
        self._work('load_scans', progress, 'Loading the scans...')
        return [{'path': path} for path in paths]

    def preload_registration_scans(self, paths, progress=None):
        _save(self._begin('preload_registration_scans', paths=list(paths)))

    def release_scan(self, path):
        state = self._begin('release_scan', path=path)
        if path in state['engine']:
            state['engine'].remove(path)
        _save(state)
        self._work('release_scan', None, '')

    def propagate(self, baseline_path, followup_path, points, followup_shape, refinement_steps=None, progress=None):
        state = self._begin('propagate', baseline=baseline_path, followup=followup_path, points=points,
                            shape=list(followup_shape), refinement_steps=refinement_steps)
        _save(state)
        self._work('propagate', progress, 'Registering...')
        return [PointPropagation(point, [point[0] + 1, point[1], point[2]], False, None) for point in points]

    def track(self, baseline_path, baseline_point, followup_path, followup_point, segment_baseline=True,
              lesion_id=None, lesion_number=None, propagated_point=None, disable_tta=False, progress=None):
        import numpy as np

        state = self._begin('track', baseline=baseline_path, followup=followup_path, segment_baseline=segment_baseline,
                            disable_tta=disable_tta)
        _save(state)

        if state['initialized'] is None:
            raise BackendError('Initialize the model before segmenting.')

        for path in (baseline_path, followup_path):
            if path not in state['engine']:
                raise BackendError(f'Scan {path} is not loaded.')

        self._work('track', progress, 'Segmenting...')

        def box(point):
            if _options().get('empty_masks'):
                return {'mask': None, 'bounds': None, 'voxels': 0, 'volume_ml': 0.0}

            bounds = [[int(round(c)) - 1, int(round(c)) + 2] for c in point]
            return {'mask': np.ones((3, 3, 3), dtype=np.uint8), 'bounds': bounds, 'voxels': 27, 'volume_ml': 0.027}

        return {
            'reused': False,
            'seconds': 0.0,
            'notes': ['A fake mask.'],
            'followup': box(followup_point),
            'baseline': box(baseline_point) if segment_baseline else None,
        }

    def _begin(self, name, **fields):
        """Logs the request and applies the session rules and the one-shot options."""
        state = _load()
        options = state['options']
        state['calls'].append({'name': name, 'session': self._session, **fields})

        if options.get('crash_on') == name:
            options['crash_on'] = None
            _save(state)
            os._exit(3)

        if options.get('exit_after') == name:
            options['exit_after'] = None
            # The request and its call complete; the process ends shortly after, between calls.
            threading.Timer(1.0, os._exit, (3,)).start()

        if options.get('expire_next'):
            options['expire_next'] = False
            state['sessions'] = []
            if options.get('restart'):
                options['restart'] = False
                state['initialized'] = None
                state['engine'] = []

        if self._session not in state['sessions']:
            _save(state)
            raise BackendError('Unknown or expired backend session.')

        rejected = options.get('reject', {}).pop(name, None)
        if rejected is not None:
            _save(state)
            raise BackendError(rejected)

        return state

    def _work(self, name, progress, message):
        """Takes the time the test asked for, and ends when the client cancels."""
        delay = _options().get('delays', {}).get(name, 0)

        with self._lock:
            self._active += 1
            self._cancel.clear()

        try:
            if progress is not None:
                progress(_options().get('progress_message', message))

            if delay > 0 and self._cancel.wait(delay):
                raise OSError('The connection was closed.')
        finally:
            with self._lock:
                self._active -= 1


class _Distribution:
    def __init__(self, version, url):
        self.version = version
        self._url = url

    def read_text(self, name):
        return json.dumps({'url': self._url}) if name == 'direct_url.json' and self._url is not None else None


_real_distribution = importlib.metadata.distribution


def _distribution(name):
    installed = _options().get('distributions')
    if installed is None:
        return _real_distribution(name)
    if installed.get(name) is None:
        raise importlib.metadata.PackageNotFoundError(name)
    return _Distribution(installed[name]['version'], installed[name]['url'])


importlib.metadata.distribution = _distribution

if not _options().get('client_missing'):
    _package = types.ModuleType('longitrack_napari')
    _package.__path__ = []
    _backend = types.ModuleType('longitrack_napari.backend')
    _backend.__path__ = []
    sys.modules['longitrack_napari'] = _package
    sys.modules['longitrack_napari.backend'] = _backend
    sys.modules['longitrack_napari.backend.client'] = sys.modules[__name__]
    _package.backend = _backend
    _backend.client = sys.modules[__name__]


# The key tooling. Its folder is the test's, from the option identity_dir or
# next to the state file.
_identity = types.ModuleType('longitrack_backend.remote_identity')
_identity.IDENTITY_DIR = pathlib.Path(_options().get('identity_dir') or os.path.join(os.path.dirname(_STATE_FILE), 'identity'))
_identity.FINGERPRINT = 'f' * 64


def _create_identity(name, *, force=False):
    state = _load()
    state['calls'].append({'name': 'create_identity', 'identity': name, 'force': force})
    _save(state)

    if state['options'].get('identity_error'):
        raise RuntimeError('The key tooling broke.')

    # MITK refuses every name the tooling refuses, so only this option lets a test reach the refusal.
    if state['options'].get('identity_name_error') or pathlib.Path(name).name != name or name in {'', '.', '..'}:
        raise ValueError('--name must be a simple file name, not a path')

    private_path = _identity.IDENTITY_DIR / name
    public_path = private_path.with_suffix(private_path.suffix + '.pub')
    if (private_path.exists() or public_path.exists()) and not force:
        raise FileExistsError(f'{private_path} already exists; use --force only if it is safe to replace it')

    _identity.IDENTITY_DIR.mkdir(parents=True, exist_ok=True)
    private_path.write_text(f'private {uuid.uuid4().hex}\n', encoding='utf-8')
    public_path.write_text(f'ssh-ed25519 {uuid.uuid4().hex}\n', encoding='utf-8')
    return private_path, public_path, _identity.FINGERPRINT


_identity.create_identity = _create_identity


def _backend_attribute(name):
    # The real package creates its cache folders when it is imported, so the
    # log shows LONGITRACK_CACHE at that moment.
    if name == 'remote_identity':
        state = _load()
        state['calls'].append({'name': 'import_backend', 'cache': os.environ.get('LONGITRACK_CACHE')})
        _save(state)
        return _identity
    raise AttributeError(f"module 'longitrack_backend' has no attribute {name!r}")


if 'longitrack_backend' not in sys.modules:
    _backend_package = types.ModuleType('longitrack_backend')
    _backend_package.__path__ = []
    sys.modules['longitrack_backend'] = _backend_package

# Handed out by the module __getattr__ only, not as an attribute, so that each
# import goes through _backend_attribute.
sys.modules['longitrack_backend'].__getattr__ = _backend_attribute
sys.modules['longitrack_backend.remote_identity'] = _identity
