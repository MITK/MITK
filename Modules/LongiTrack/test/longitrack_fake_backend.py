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

"""The LongiTrack backend with canned compute, for tests without a GPU or model.

Runs the server of the installed longitrack-backend (base install, no gpu
extra): its transport, Ed25519 authentication, sessions and uploads. Every
request handler that would touch the model is replaced by a canned one that
follows the scans' world coordinates:
- propagate maps each point through world space from baseline to follow-up;
- track returns a ball of a fixed radius in mm around each point.

The canned handlers keep the server's rules: they run serially on its compute
thread, load_scans and track need initialize, initialize clears all results,
and a registration is reused until the pair or the refinement steps change.

Linux only, like the backend. Prints READY <host>:<port> once it listens.
Follows the pinned backend revision b197cad.
"""

import argparse
import math
import os
import shutil
import signal
import sys
import tempfile
import threading
import time
from pathlib import Path

_BLOCKED_IMPORTS = (
    'huggingface_hub',
    'icon_registration',
    'itk',
    'longiseg',
    'longitrack_backend.export',
    'longitrack_backend.inference',
    'longitrack_backend.model',
    'longitrack_backend.pantrack',
    'longitrack_backend.registration',
    'longitrack_backend.scan_io',
    'torch',
    'unigradicon',
)

_REPLACED_HANDLERS = (
    'export',
    'initialize',
    'invalidate_registration',
    'load_scan',
    'load_scans',
    'preload_registration_scans',
    'propagate',
    'release_scan',
    'track',
    'warm_up_registration',
)


def _is_blocked(name):
    return any(name == blocked or name.startswith(blocked + '.') for blocked in _BLOCKED_IMPORTS)


class _ImportBlocker:
    """Makes any import of model code fail, so nothing can download, load or run the model."""

    def find_spec(self, name, path=None, target=None):
        if _is_blocked(name):
            raise ImportError(f'The fake-compute backend must not import {name}.')

        return None


def _parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--host', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=0, help='0 picks a free port')
    parser.add_argument('--key', type=Path, required=True,
                        help='Ed25519 private key (PEM) of the client; created if missing')
    parser.add_argument('--radius-mm', type=float, default=5.0, help='radius of the canned masks')
    parser.add_argument('--initialize-seconds', type=float, default=0.0)
    parser.add_argument('--propagate-seconds', type=float, default=0.0,
                        help='time a registration takes; a reused registration takes none')
    parser.add_argument('--track-seconds', type=float, default=0.0)
    parser.add_argument('--session-idle-seconds', type=float, default=None,
                        help='replaces the server\'s 1 h session expiry')
    parser.add_argument('--work-dir', type=Path, default=None,
                        help='a new folder for the server\'s cache and authorized keys, removed on exit; '
                             'a killed server leaves it to whoever chose it (default: a temporary folder)')
    return parser.parse_args()


def _authorize(key_path, directory):
    """Loads or creates the client key and authorizes its public half."""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

    if key_path.exists():
        key = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
    else:
        key = Ed25519PrivateKey.generate()
        key_path.parent.mkdir(parents=True, exist_ok=True)
        # The mode is given at creation: a chmod afterwards fails on Windows drives mounted in WSL.
        with os.fdopen(os.open(key_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as file:
            file.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                         serialization.NoEncryption()))

    directory.mkdir(parents=True)
    public = key.public_key().public_bytes(serialization.Encoding.OpenSSH, serialization.PublicFormat.OpenSSH)
    (directory / 'client.pub').write_bytes(public + b'\n')


class _Scan:
    """The voxel grid of a scan file, in the backend's (z,y,x) index order."""

    def __init__(self, path):
        import numpy as np
        import SimpleITK as sitk

        reader = sitk.ImageFileReader()
        reader.SetFileName(str(path))
        reader.ReadImageInformation()

        self.path = Path(path)
        self.shape = tuple(reversed(reader.GetSize()))
        self.spacing_zyx = tuple(reversed(reader.GetSpacing()))
        self._origin = np.asarray(reader.GetOrigin(), dtype=float)
        self._spacing_xyz = np.asarray(reader.GetSpacing(), dtype=float)
        self._direction = np.asarray(reader.GetDirection(), dtype=float).reshape(3, 3)
        self.properties = {
            'spacing': list(self.spacing_zyx),
            'sitk_stuff': {
                'spacing': list(reader.GetSpacing()),
                'origin': list(reader.GetOrigin()),
                'direction': list(reader.GetDirection()),
            },
        }

    def to_world(self, index_zyx):
        import numpy as np

        index_xyz = np.asarray(index_zyx, dtype=float)[::-1]
        return self._origin + self._direction @ (index_xyz * self._spacing_xyz)

    def to_index(self, world):
        import numpy as np

        index_xyz = np.linalg.solve(self._direction, np.asarray(world, dtype=float) - self._origin) / self._spacing_xyz
        return [float(c) for c in index_xyz[::-1]]


def _signature(path):
    stat = Path(path).stat()
    return str(Path(path).resolve()), stat.st_mtime_ns, stat.st_size


class _FakeEngine:
    """Stands in for the TrackingEngine that initialize builds."""

    def __init__(self):
        self.scans = {}

    def preload(self, path):
        scan = _Scan(path)
        self.scans[_signature(path)] = scan
        return scan

    def scan(self, path):
        return self.scans.get(_signature(path)) or self.preload(path)

    def release(self, path):
        for key in [key for key, scan in self.scans.items() if str(scan.path) == str(path)]:
            del self.scans[key]


class _FakeRegistration:
    """Stands in for the RegistrationService: one registration, kept until the pair changes."""

    def __init__(self):
        self.key = None

    def invalidate(self):
        self.key = None


def _work(progress, seconds, message):
    """Takes the given time on the compute thread, reporting like a long backend step."""
    if seconds <= 0:
        return

    start = time.monotonic()
    while (elapsed := time.monotonic() - start) < seconds:
        progress(f'{message}: {elapsed:.1f} of {seconds:.1f} s (fake compute)')
        time.sleep(min(0.5, seconds - elapsed))


def _mask(scan, point, radius_mm):
    """A ball around the point, as the tight patch the real track returns."""
    import numpy as np
    from longitrack_backend.geometry import snap_to_volume

    centre = snap_to_volume(point, scan.shape)
    lower = [max(0, c - math.ceil(radius_mm / s)) for c, s in zip(centre, scan.spacing_zyx)]
    upper = [min(n, c + math.ceil(radius_mm / s) + 1) for c, s, n in zip(centre, scan.spacing_zyx, scan.shape)]
    grids = np.ogrid[tuple(slice(begin, end) for begin, end in zip(lower, upper))]
    distance = sum(((grid - c) * s) ** 2 for grid, c, s in zip(grids, centre, scan.spacing_zyx))
    mask = (distance <= radius_mm ** 2).astype(np.uint8)

    filled = np.argwhere(mask)
    first = filled.min(axis=0)
    last = filled.max(axis=0) + 1
    mask = np.ascontiguousarray(mask[tuple(slice(a, b) for a, b in zip(first, last))])
    bounds = [[int(lower[d] + first[d]), int(lower[d] + last[d])] for d in range(3)]
    voxels = int(mask.sum())

    return {
        'mask': mask,
        'point': centre,
        'spacing_zyx': list(scan.spacing_zyx),
        'scan': str(scan.path),
        'properties': scan.properties,
        'bounds': bounds,
        'original_shape': list(scan.shape),
        'volume_ml': float(voxels * np.prod(scan.spacing_zyx) / 1000.0),
        'voxels': voxels,
    }


def _install_handlers(server, options):
    def engine_of(state, purpose):
        with state.lock:
            engine = state.engine
        if engine is None:
            raise RuntimeError(f'Initialize the model before {purpose}.')
        return engine

    def registration_of(state):
        with state.lock:
            if state.registration is None:
                state.registration = _FakeRegistration()
            return state.registration

    def scan_entry(scan):
        return {
            'path': str(scan.path),
            'original_shape': list(scan.shape),
            'preprocessed_shape': list(scan.shape),
            'spacing_zyx': list(scan.spacing_zyx),
            'device': 'cpu',
        }

    def initialize(state, request, progress):
        progress('Loading the model (fake compute)...')
        _work(progress, options.initialize_seconds, 'Loading the model')
        registration_of(state)
        with state.lock:
            state.engine = _FakeEngine()
            state.device = 'cpu'
            state.results.clear()
            state.lesions.clear()
        return {
            'folder': 'fake-compute',
            'dataset': 'fake-compute',
            'labels': {'background': 0, 'lesion': 1},
            'file_ending': '.nii.gz',
            'folds': [0],
            'patch_size': None,
            'spacing': None,
            'device': 'cpu',
        }

    def load_scan(state, request, progress):
        return scan_entry(engine_of(state, 'preparing a scan').preload(request['path']))

    def load_scans(state, request, progress):
        engine = engine_of(state, 'preparing scans')
        return {'scans': [scan_entry(engine.preload(path)) for path in request['paths']]}

    def preload_registration_scans(state, request, progress):
        registration_of(state)
        for path in request['paths']:
            _Scan(path)
        return {}

    def warm_up_registration(state, request, progress):
        registration_of(state)
        return {'device': 'cpu'}

    def release_scan(state, request, progress):
        with state.lock:
            engine = state.engine
        if engine is not None:
            engine.release(request['path'])
        return {}

    def propagate(state, request, progress):
        from longitrack_backend.geometry import snap_to_volume

        registration = registration_of(state)
        baseline = _Scan(request['baseline_path'])
        followup = _Scan(request['followup_path'])
        followup_shape = tuple(request['followup_shape'])
        steps = request.get('refinement_steps')

        key = (_signature(baseline.path), _signature(followup.path), steps)
        if key == registration.key:
            progress('Reusing the cached registration.')
        else:
            mode = 'no refinement' if steps is None else f'{steps} refinement steps'
            progress(f'Registering {baseline.path.name} -> {followup.path.name} ({mode})...')
            _work(progress, options.propagate_seconds, 'Registering')
            registration.key = key
            progress('Registration done.')

        propagations = []
        for number, point in enumerate(request['points'], start=1):
            baseline_index = [int(round(float(c))) for c in point]
            raw_index = followup.to_index(baseline.to_world(baseline_index))
            snapped = snap_to_volume(raw_index, followup_shape)
            out_of_bounds = any(abs(a - b) > 0.5 for a, b in zip(raw_index, snapped))
            suffix = '  (clipped to the volume)' if out_of_bounds else ''
            progress(f'  point {number}: {baseline_index} -> {snapped}{suffix}')
            propagations.append(
                {'baseline_index': baseline_index, 'followup_index': snapped, 'out_of_bounds': out_of_bounds,
                 'error': None})
        return {'propagations': propagations}

    def invalidate_registration(state, request, progress):
        with state.lock:
            registration = state.registration
            engine = state.engine
        if registration is not None:
            registration.invalidate()
        if request.get('clear_tracking', False):
            with state.lock:
                state.results.clear()
                state.lesions.clear()
        if request.get('clear_scans', False) and engine is not None:
            engine.scans.clear()
        return {}

    def track(state, request, progress):
        engine = engine_of(state, 'segmenting')
        segment_baseline = bool(request.get('segment_baseline', True))
        key = (
            _signature(request['baseline_path']),
            _signature(request['followup_path']),
            tuple(request['baseline_point']),
            tuple(request['followup_point']),
            segment_baseline,
            bool(request.get('disable_tta', False)),
        )

        with state.lock:
            cached = state.results.get(key)
        if cached is not None:
            progress('Unchanged since last time -- keeping the previous result.')
            return {**cached, 'reused': True}

        start = time.monotonic()
        _work(progress, options.track_seconds, 'Segmenting')
        followup = _mask(engine.scan(request['followup_path']), request['followup_point'], options.radius_mm)
        baseline = None
        if segment_baseline:
            baseline = _mask(engine.scan(request['baseline_path']), request['baseline_point'], options.radius_mm)

        result = {'seconds': time.monotonic() - start, 'notes': [], 'followup': followup, 'baseline': baseline}
        with state.lock:
            state.results[key] = result
        return {**result, 'reused': False}

    def export(state, request, progress):
        raise ValueError('The fake-compute backend does not export.')

    canned = {
        'export': export,
        'initialize': initialize,
        'invalidate_registration': invalidate_registration,
        'load_scan': load_scan,
        'load_scans': load_scans,
        'preload_registration_scans': preload_registration_scans,
        'propagate': propagate,
        'release_scan': release_scan,
        'track': track,
        'warm_up_registration': warm_up_registration,
    }

    missing = sorted(set(_REPLACED_HANDLERS) - set(server._HANDLERS))
    if missing:
        raise RuntimeError(f'The installed backend has no handlers {missing}; update the harness to its revision.')

    server._HANDLERS.update(canned)

    def logged(name, handler):
        def run(*args):
            print(f'REQUEST {name}', file=sys.stderr, flush=True)
            start = time.monotonic()
            try:
                result = handler(*args)
            except Exception as error:
                print(f'FAILED {name} after {time.monotonic() - start:.2f} s: {error}', file=sys.stderr, flush=True)
                raise
            print(f'DONE {name} in {time.monotonic() - start:.2f} s', file=sys.stderr, flush=True)
            return result

        return run

    for name, handler in list(server._HANDLERS.items()):
        server._HANDLERS[name] = logged(name, handler)

    # Uploads bypass the table; the server looks the function up per request.
    server.handle_upload_scan = logged('upload_scan', server.handle_upload_scan)


def main():
    options = _parse_arguments()
    sys.meta_path.insert(0, _ImportBlocker())

    if options.work_dir is None:
        work = Path(tempfile.mkdtemp(prefix='longitrack-fake-backend-'))
    else:
        work = options.work_dir.resolve()
        work.mkdir(parents=True)

    # Read when longitrack_backend is first imported; the server wipes its sessions folder.
    os.environ['LONGITRACK_CACHE'] = str(work / 'cache')

    try:
        from longitrack_backend import server

        _authorize(options.key, work / 'authorized_keys')
        _install_handlers(server, options)

        if options.session_idle_seconds is not None:
            server.SESSION_IDLE_SECONDS = options.session_idle_seconds

        backend = server.TcpBackendServer(options.host, options.port, authorized_keys_path=work / 'authorized_keys')
        signal.signal(signal.SIGTERM, lambda *_: threading.Thread(target=backend.shutdown, daemon=True).start())

        try:
            host, port = backend.server_address[:2]
            print(f'READY {host}:{port}', flush=True)
            backend.serve_forever()
        finally:
            backend.server_close()
    finally:
        shutil.rmtree(work, ignore_errors=True)
        loaded = sorted(name for name in sys.modules if _is_blocked(name))
        print(f'BLOCKED MODULES LOADED: {", ".join(loaded) if loaded else "none"}', file=sys.stderr, flush=True)


if __name__ == '__main__':
    main()
