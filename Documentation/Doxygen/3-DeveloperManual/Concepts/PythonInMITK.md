# Python in MITK {#PythonInMITKPage}

[TOC]

## Overview

There are at least three closely intertwined aspects to consider when working with Python in MITK:

1. **Embedding Python** using the Python C API by including Python.h and linking against the Python library in C++.
2. **Running the Python interpreter** as a separate process, either as a command-line tool or as a worker that MITK keeps running and calls into (see \ref PythonInMITKWorkersSection).
3. **Exposing MITK functionality to Python** via the mitk Python module, using pybind11 to generate the necessary bindings.

Each of these aspects comes with its own challenges, and their integration imposes certain restrictions and pitfalls that can affect one another.
As such, even minor changes to one of these components require careful consideration of the others.

The foundation for making all of this work is to ensure that **a consistent set of Python binaries** is used across all aspects.
These binaries and their environment must be **isolated from any system Python** or unrelated Python installations that may exist on the target platform.

Finally, the solution must function reliably across **Windows, Linux, and macOS**.

## Why Conda, Micromamba, official embedded builds, and similar solutions don't work

At first glance, solutions like Conda, Micromamba, or the officially provided embedded Python builds seem like silver bullets.
Their advertised features and documentation suggest that robust, ready-to-use options already exist — even multiple ones to choose from.

However, it's a classic "too good to be true" scenario. All of these solutions share a fundamental flaw: **they are not truly isolated**.
Instead, they are dynamically linked to various system libraries and other dependencies.

Sooner or later, you'll run into issues like failed builds or runtime crashes due to **binary-incompatible versions of shared dependencies** between MITK and the libraries of a Python package.
These libraries are loaded dynamically at runtime and may export the same symbols, leading to symbol collisions, undefined behavior, or crashes.

## Standalone Python Builds to the rescue?

The [Standalone Python Builds](https://github.com/astral-sh/python-build-standalone) project provides fully statically linked Python binaries and patches the CPython build system to use relative paths instead of absolute ones.

With these changes, Python is built from source across a wide matrix of versions, platforms, and build configurations, and distributed via GitHub releases.

These builds are **fully standalone**: just download, unzip, and run them on any machine, with no additional dependencies.
They do not interfere with your project’s libraries or depend on system-level Python components, making them ideal for embedding or integration into complex applications like MITK.

The downside of this approach is that these Python builds are significantly larger in file size compared to their dynamically linked counterparts.
However, this trade-off is acceptable given the improved isolation, reliability, and portability they provide.

## Standalone Python Builds in MITK

### Superbuild integration

We integrated the Standalone Python Builds as an external project in the MITK superbuild.
When `MITK_USE_Python3` is enabled (which is the default in our standard `WorkbenchRelease` configuration), this external project:

1. Downloads the platform-appropriate archive from GitHub,
2. Extracts it into `ep/src/Python3`,
3. Upgrades `pip`, and
4. Pre-installs the `numpy` package, which is required by MITK when Python is enabled.

The project is then installed by copying `ep/src/Python3/` into `MITK-build/python`.

Since our build system relies on CMake’s `find_package()` to locate external dependencies, we enforce consistency for calls to `find_package(Python3)` by passing both `Python3_ROOT_DIR` (set to `MITK-build/python`) and `Python3_EXECUTABLE` (the interpreter inside that directory) from the superbuild down to the MITK build itself. `Python3_ROOT_DIR` alone is only a search hint; `find_package(Python3)` still consults `PATH` and the Windows registry and prefers the newest version it finds there, so on a machine with a newer system Python the hint would be overruled. Pinning `Python3_EXECUTABLE` makes the MITK build skip that search and use the staged interpreter unconditionally.

MITK modules can then depend on Python either via the classic MITK syntax `PACKAGE_DEPENDS Python3|Python` or by using the native CMake target like `TARGET_DEPENDS Python3::Python`.

### CPython versions

Two independent cache variables select CPython versions. Both are fed by a committed table of the release tag, the patch version per series, and the archive hashes: `CMakeExternals/Python3/Versions.cmake`. Regenerate it on a release bump with `CMakeExternals/Python3/generate_versions.py <release> Versions.cmake`, which derives everything from the release's `SHA256SUMS` asset. The bundled OpenSSL is a property of the release rather than of one CPython series, so `MITK_REQUIRED_OPENSSL_VERSION` in the top-level `CMakeLists.txt` tracks the release tag, not the version.

`MITK_Python3_VERSION` is the interpreter embedded in MITK and staged into `MITK-build/python`. It deliberately lags the newest CPython, because the AI segmentation tools install PyTorch into their virtual environments and a new series only becomes usable there once PyTorch publishes matching wheels. The tools install torch 2.10, whose CUDA builds start at Turing. torch 2.8, the last release with Pascal kernels (`sm_61`, GeForce 10 series), keeps gigabytes per call on the CPU at the sizes nnInteractive uses and publishes no wheels for CPython 3.14, and 2.9 has a blocking defect for us. `mitk::Torch::Requirements()` in `Modules/PythonSegmentationUI/src/mitkTorchInstall.cpp` encodes the requirement, and `mitk::Torch::MinimumComputeCapability()` in `Modules/PythonSegmentation/src/mitkTorchDevice.cpp` is the compute capability floor that follows it. The device selection of the tools and their CPU hints use that floor; the GPU list in `QmitknnInteractiveToolGUI.cpp` names it as Turing.
`MITK_Python3_WHEEL_VERSIONS` lists the series the `mitk` wheel is built for and defaults to every series in the table. pybind11 has no stable-ABI support, so a wheel only installs on the series its extension module was compiled against, and one wheel per series is unavoidable. A single superbuild can still produce all of them, because the extension module is the only Python-version-dependent target in the build: it links `Python3::Module`, meaning headers plus an import library on Windows, and resolves the Python C API from the hosting interpreter at runtime. Everything else a wheel contains, from MitkCore through the auto-load modules to the pure-Python subpackages, is version agnostic and built once.

Each additional series consequently needs little more than headers. The superbuild stages one interpreter per series into `MITK-build/python-<version>`, without provisioning any packages into it, and `Wrapping/Python/mitk/CMakeLists.txt` compiles one extra extension module per series, reading the include directory and the module suffix from that interpreter's `sysconfig`. The two modules that do link libpython, **MitkPython** and **MitkPreloadPython**, are Workbench-only and never enter a wheel, so they keep building once against the embedded interpreter.

Only the `PythonWheel` configuration acts on the list. Other configurations build no wheels, so they stage no additional interpreters and create no additional extension modules, whatever the variable says.

### No more debug builds?

Historically, debug builds with Python have been problematic, as Python packages are rarely distributed in debug variants.
As a result, **debug builds are disabled** in MITK when `MITK_USE_Python3` is enabled.
Developers should instead use the `RelWithDebInfo` configuration for debugging.

## Python modules in MITK

Leaving Python wrapping aside for now, the Python integration in MITK is split into four modules:

1. **MitkPythonHelper**: This module **does not** link against the Python library.
It primarily offers utility functions for retrieving paths such as the Python home directory, the Python library, and the Python executable — all of which can differ between the build tree and installed versions of MITK, and on macOS also between a plain install and a package (see the quirks below).
It also includes functions to create, locate, and activate virtual environments.

2. **MitkPreloadPython**: This module **does not** depend on the Python library at link time.
It is automatically loaded with the **MitkCore** module. Its sole purpose is to load the correct Python library at runtime with **global symbol visibility** as early as possible to prevent later loads (e.g., via link-time dependencies of other modules) from restricting symbol visibility or accidentally loading a Python library from a different location.
It also sets and unsets a few environment variables to ensure a clean and functioning Python environment.

3. **MitkPython**: This module **does** link privately against the Python library.
It provides the `mitk::PythonContext` class, which acts as the primary bridge between MITK and Python.
The first context starts the interpreter isolated from the user's own Python setup: neither the user site-packages (packages installed with `pip install --user`, including their `.pth` files) nor the current working directory end up on `sys.path`.
Both would otherwise precede the site-packages of MITK and its virtual environments, so that, for example, a NumPy installed for some other Python of the same version would replace MITK's own.

4. **MitkPythonWorker**: This module **does not** link against the Python library, and it does not use Qt.
It provides `mitk::PythonWorker`, which runs Python code in a process of its own and calls its functions, and `mitk::SharedBuffer`, which passes arrays such as images to that process through shared memory.

In most cases, you won't need to interact with the `MitkPreloadPython` module directly.
To run the Python interpreter as a command-line tool, use `MitkPythonHelper`.
To run the Python code of a tool in its own virtual environment and process, use `MitkPythonWorker`.
To exchange data (e.g., images) with Python inside the MITK process, use `MitkPython`.

### Testing

The `MitkPython` module ships two complementary test binaries, both compiled into `MitkPythonTestDriver`:

1. **`mitkPythonContextTest`**: a CppUnit suite exercising the `mitk::PythonContext` class directly from C++ — interpreter initialization, variable exchange, `Execute()`, `ExecuteFile()`, image binding, and context isolation.
2. **`mitkPythonBindingsTest`**: a thin C++ host that spins up a dedicated `mitk_pytest` virtual environment, installs `pytest` on first run, then hands control to a pytest suite under `Modules/Python/test/pytest/`. The suite covers the `mitk` Python module's binding surface (image construction, NumPy interop, I/O, geometry, pixel types, points/vectors, auto-loaded modules) as seen from idiomatic Python.

Splitting the two lets each side use its native testing idiom: CppUnit for C++ API coverage, pytest for Python-side behavior. The `mitk_pytest` venv is reused across test runs, so the pytest install cost is paid only once per machine.

## Python Wrapping: The mitk Python module

The Python wrapping of MITK is handled by pybind11.
The bindings are defined in `Wrapping/Python/mitk/` and compiled into a native extension module (`mitk.cpXYZ-<platform>.pyd` / `.so`).

Currently, the following types and functions are exposed:

| Category | Types / Functions |
|---|---|
| **Image** | `Image` with constructor overloads (empty / numpy / file path), `initialize()`, classmethods `from_numpy()` and `load()`, `save()`, `as_numpy()`, `__array__`, geometry properties (`spacing`, `origin`, `direction`, `direction_cosines`, `ndim`, `shape`, `dtype`, `array`, `time_steps`, `time_geometry`), per-time-step accessors (`get_spacing()`, `set_spacing()`, `get_origin()`, `set_origin()`, `get_direction()`, `set_direction()`, `get_geometry()`) |
| **IO** | `IOUtil.load()`, `IOUtil.save()` |
| **Geometry** | `BaseGeometry`, `Geometry3D`, `PlaneGeometry`, `SlicedGeometry3D`, `TimeGeometry` (with `count_time_steps()`, `get_min_time_point()`, `get_max_time_point()`, `get_time_bounds()`, `time_step_to_time_point()`, `time_point_to_time_step()`, `is_valid_time_step()`, `is_valid_time_point()`, `get_geometry_for_time_step()`, `get_geometry_for_time_point()`), `ArbitraryTimeGeometry`, `ProportionalTimeGeometry` |
| **Pixel types** | `PixelType`, `make_pixel_type()` |
| **Points / Vectors** | `Point2D`, `Point3D`, `Vector2D`, `Vector3D` |
| **Exceptions** | `Exception` |
| **CppMicroServices** | `get_loaded_modules()` |

`mitk.Image` is the bound C++ class. Its constructor is overloaded by argument type so the same name handles empty construction, loading from a file, and wrapping a numpy array. `isinstance(img, mitk.Image)`, type hints, IDE autocomplete, and subclassing all work normally. Named factories `mitk.Image.from_numpy()` and `mitk.Image.load()` remain available for callers who prefer to be explicit.

Basic usage:

```python
import mitk
import numpy as np
from pathlib import Path

# Empty image (call initialize() before use)
empty = mitk.Image()
empty.initialize("float32", [64, 64, 64])

# Construct from numpy
arr = np.zeros((64, 64, 64), dtype=np.float32)
img = mitk.Image(arr, spacing=(1.0, 1.0, 2.5))

# Construct from a file path (str or pathlib.Path)
loaded = mitk.Image("output.nrrd")
loaded = mitk.Image(Path("output.nrrd"))

# In-place modification (default direct, unlocked path)
img.as_numpy(writeable=True)[32, 32, 32] = 1.0

# Read access via the array protocol
print(np.asarray(img)[32, 32, 32])  # 1.0

# Geometry access
print(img.shape, img.spacing, img.origin, img.direction)

# Persistence
img.save("output.nrrd")
```

By default, `as_numpy()` returns a *direct* numpy view that pins the underlying `mitk.Image` via a smart-pointer capsule but does **not** acquire any read/write lock. This is the preferred mode for in-process work and matches the behavior expected by `numpy.asarray()` and the `__array__` protocol. For workflows that need lock-based concurrency control (e.g. multi-threaded access from C++ and Python at the same time), pass `use_accessor=True` to safeguard image access through a `ImageReadAccessor`/`ImageWriteAccessor`-backed view, which holds the MITK accessor lock until the numpy array is garbage-collected:

```python
arr = img.as_numpy(use_accessor=True, writeable=True)
arr[5, 5, 5] = 7
del arr  # release the write accessor before re-acquiring
```

The bindings are available both within MITK applications (via the embedded Python in `MITK-build/python`) and as a standalone installable wheel (see below).

## Virtual environments

When you instantiate the `mitk::PythonContext` class, you can optionally specify the name of a virtual environment to use.
If the environment doesn’t exist yet, it will be created automatically.
This allows different MITK components — such as segmentation tools — to use isolated virtual environments, enabling them to install dependencies at runtime via pip, for example.

These virtual environments are stored in the `mitk_venvs` folder within a dedicated user-writable location:

- `%%LocalAppData%` on Windows
- `$XDG_DATA_HOME` or `$HOME/.local/share` on Linux
- `$HOME/Library/Application Support` on macOS

To avoid interference between multiple MITK versions built or installed on the same machine, we use a hash of the application path of the currently running MITK application as the top-level folder name inside `mitk_venvs`.

Virtual environments created by `mitk::PythonContext` (or the corresponding functions in the `MitkPythonHelper` module) can be listed and managed through the **Python Environments** plugin in MITK.

The `mitkPythonBindingsTest` described above relies on this mechanism and creates a dedicated `mitk_pytest` virtual environment the first time it runs.

### Several environments in one interpreter

This section applies to virtual environments activated in the embedded interpreter through `mitk::PythonContext`. Code that needs packages of its own should run in a worker process instead, which has an interpreter of its own (see \ref PythonInMITKWorkersSection). New code should not depend on the sharing described here.

A process hosts one interpreter, however many `mitk::PythonContext` instances exist. Every context has its own global variables, but the module search path and the loaded modules in `sys.modules` are shared.

Activating a context adds the `site-packages` folder of its virtual environment to `sys.path` and never removes it again. The environments of all tools used in an application run therefore end up on the path in the order of their activation. A context passes the path of its environment to Python explicitly. Python takes over the process environment only once, when the interpreter starts, so an environment that is activated later through environment variables alone would stay invisible.

This has consequences for tools that use different environments in the same application run:

- A package that several environments provide resolves to the one activated first.
- Modules that are already imported stay imported. Once a tool has imported `torch` or `nnunetv2`, another tool keeps working with those modules, not with its own.
- A tool that needs a different version of such a library does not get it until the application is restarted.
- The check that refuses to update or uninstall an environment (`mitk::PythonHelper::IsAnyVirtualEnvModuleLoaded()`) looks at the native libraries that are actually loaded. If a tool uses libraries of another tool's environment, that other environment is the one that stays locked until the application is restarted.

All of this is benign as long as the environments that share packages request the same versions. Tools that run in a separate process are not affected: nnInteractive, VoxTell and TotalSegmentator in their workers. Their checks whether a package is installed and in which version run in a short-lived worker as well (`mitk::PythonPackage::PackageProbe`), so they never activate an environment in the embedded interpreter.

## Python worker processes {#PythonInMITKWorkersSection}

The segmentation tools nnInteractive, VoxTell and TotalSegmentator run their Python code in worker processes. A `mitk::PythonWorker` starts the interpreter of a virtual environment, runs the Python modules of the tool in it, and then calls their functions on request. A separate process has three advantages over the embedded interpreter:

- Every worker has an interpreter of its own, so the packages of one environment never reach another one.
- A crash in a native library, for example in PyTorch or a CUDA driver, ends only the worker. The tool reports it together with the last lines the worker wrote and can be initialized again.
- Ending the worker frees everything it held, including GPU memory.

### How a worker runs

- **Start:** Boost.Process starts `<python of the venv> -I -c <bootstrap>`. `-I` keeps `PYTHONPATH`, `PYTHONHOME` and the user site-packages out. The bootstrap reads the runtime (`Modules/PythonWorker/resource/mitk_worker.py`) and the modules of the tool from the first line on stdin. No Python file is installed or written to disk; the modules stay resources of the C++ module of the tool.
- **Calls:** requests, results, errors and progress reports are JSON messages, one per line, on stdin and stdout of the worker. The runtime moves Python's own stdout to stderr, so a `print()` in some library cannot break the protocol. Everything on stderr goes to the MITK log, prefixed with the name of the tool. A message may have 16 MB, as large data goes through buffers: the runtime refuses to send a longer result, which fails with a Python error, and MITK ends a worker that sends one anyway.
- **Arrays:** a `mitk::SharedBuffer` is shared memory (Boost.Interprocess) that the worker maps as a NumPy array through `multiprocessing.shared_memory`. MITK creates every buffer and passes it to one call only, so a crashed worker cannot leave shared memory behind. `mitk::SharedBuffer::AsImage()` wraps a buffer as an `mitk::Image` without copying, which lets a tool write its result directly into memory that MITK displays.
- **Progress and cancellation:** `mitk::PythonWorker::Call()` returns once the call is done. Its progress hook receives the reports of `mitk_worker.report_progress()` and is called every 100 ms in between. When the hook returns false, `report_progress()` returns False in the worker, and the tool can stop. When the hook throws, the worker is ended, which stops a function that does not check for a cancellation. A call without a hook cannot be interrupted, so long calls pass one.
- **Threads:** a call can come from any thread, but the calls of a worker must not overlap, and the worker must not be destroyed while a call runs. The tools make their long calls off the GUI thread through `mitk::SegWithPreviewTool::RunOffGUIThread()` and get the outcome back on the GUI thread, posted by their GUI. The event loop therefore keeps running on its own instead of being pumped from within a call, which would re-enter the interaction that started the call. Short queries, like undoing an nnInteractive prompt, stay on the GUI thread; the tools refuse them, or their GUI disables them, while a long call runs. The hooks run on the calling thread. They check whether the user cancelled or the tool was deactivated, and may pass progress on to the GUI thread. While MITK waits for an operation like saving, which keeps the event loop running, what the tools post waits as well, as it could change the data being saved. Without a GUI, as in tests, the work runs right away on the calling thread.
- **Errors:** a Python exception arrives as `mitk::PythonWorkerError` with the Python type and traceback, and the worker keeps running. Once the process is gone, every call throws `mitk::PythonWorkerExitedException`, which contains the exit code and the last lines of stderr.
- **Lifetime:** destroying the `mitk::PythonWorker` kills the process and every process it started, like the process pools of nnU-Net. A worker also exits when its stdin closes, so neither it nor its processes outlive MITK, not even a crash of MITK (see the platform details below). A worker that ends on its own takes its processes along as well. The tools start a worker per session and end it with the session, e.g. on a tool switch. Each start imports PyTorch and the tool package anew, which takes seconds; in return every session releases all memory it used, the GPU memory included.

A virtual environment must not be updated or uninstalled while a process uses its files: on Windows the operation fails, possibly halfway, and on Linux and macOS it succeeds and breaks the code that runs from them. Only a check beforehand prevents this. For the environments of workers and of the embedded interpreter, that check is `mitk::GetVirtualEnvUse()`. It combines `mitk::PythonWorker::IsAnyRunning()`, which tells whether a worker of the environment runs, with the check for the embedded interpreter, and tells which of the two frees the environment.

`mitkPythonWorkerTest` covers the transport, the shared buffers, progress and cancellation, Python errors, crashes, and the end of the processes that a worker started, also when MITK is killed. It uses the Python of MITK, and on Windows a virtual environment without packages for the launcher.

### Platform details

- **Windows:** the `python.exe` of a virtual environment is a launcher that starts the base interpreter as its child, in a job object of its own that ends the interpreter with the launcher but lets the children of the interpreter break away. Each worker therefore starts suspended in a job object of MITK that forbids breaking away. Killing the worker ends the job, and so does the system when it closes the last handle of the job as MITK crashes. Workers start without a console window, since every start would open one otherwise.
- **Linux and macOS:** a worker leads a process group of its own, which the processes it starts join. MITK kills the group only while the worker is not reaped, as its process ID could name another group afterwards. When MITK crashes, the worker sees its stdin close and kills its group itself.
- **NumPy:** the runtime creates arrays on shared memory with `np.frombuffer()`. An array from `np.ndarray(buffer=...)` does not hold on to the memory, so closing the segment would unmap memory still in use.
- **Python before 3.13:** on Linux and macOS, attaching to shared memory registers it with the resource tracker, which would remove MITK's segments when the worker exits. The runtime suppresses that registration; Python 3.13 and later offer `track=False` for it.
- **macOS:** see \ref PythonInMITKWorkersMacOSSection.

## Python Wheel

The `mitk` Python module can be packaged as a standalone, redistributable wheel (`mitk_python-*.whl`).
This allows users to `pip install` the MITK bindings into any compatible Python environment without building MITK from source.

### What is in the wheel?

The wheel bundles:

- The compiled pybind11 extension module (`mitk.cpXYZ-<platform>.pyd` / `.so`)
- All CppMicroServices auto-load modules (IO readers/writers, model fit services, etc.)
- All native library dependencies (ITK, VTK, CppMicroServices, MITK modules, etc.), vendored via a platform-specific delocator

On import, `mitk/__init__.py` sets up the environment so that CppMicroServices auto-loading works transparently — the same IO file formats are available as in a full MITK application.
It takes that setup back once the libraries are loaded (see \ref PythonInMITKImportEnvironmentSection).

### Building the wheel

Use the `PythonWheel` build configuration, which is a headless configuration (no Qt, BlueBerry, or plugins) locked to Release builds:

```bash
cmake -S . -B ../MITK-superbuild -DMITK_BUILD_CONFIGURATION=PythonWheel
cmake --build ../MITK-superbuild
```

The SuperBuild build chains into the inner MITK build, which builds all MITK modules and then produces the wheel in `../MITK-superbuild/MITK-build/` via the `mitk_python_wheel` target (included in the default build for this configuration).

This produces one wheel per CPython series in `MITK_Python3_WHEEL_VERSIONS`, which by default is every series MITK supports. Narrow it (for example `-DMITK_Python3_WHEEL_VERSIONS=3.12`) to build fewer. See "CPython versions" above.

The target:
1. Installs pip packaging dependencies (`wheel` + platform delocator) into the build Python
2. For each requested series, stages the shared payload and that series' extension module via `cmake --install --component wheel` and `--component wheel_cp3XY`
3. Packs a raw wheel and repairs it with the platform delocator to bundle all native dependencies

The embedded interpreter drives every run, regardless of which series is being packed: it is the only one provisioned with pip packages, and the delocators inspect binaries rather than caring which interpreter hosts them. `build_wheel.py --abi cp3XY` therefore selects the target series explicitly instead of deriving it from `sys.version_info`.

The platform delocators are:
- **Windows**: [delvewheel](https://github.com/adang1345/delvewheel) — copies DLLs into `mitk_python.libs/`
- **Linux**: [auditwheel](https://github.com/pypa/auditwheel) — copies shared libraries into `mitk_python.libs/` and patches RPATH
- **macOS**: [delocate](https://github.com/matthew-brett/delocate) — copies dylibs into `mitk/.dylibs/` and rewrites load commands

### Testing the wheel

A self-contained smoke test script is provided:

```bash
python Wrapping/Python/wheel/test_wheel.py --build-dir ../MITK-superbuild/MITK-build
```

This automatically creates a temporary virtual environment, installs the wheel, runs the tests, and cleans up.
When the build produced wheels for several CPython series, pass `--python ../MITK-superbuild/MITK-build/python-3.14/python.exe` (or the POSIX equivalent) to test one of the others; the wheel is selected by the ABI tag of the interpreter under test.
The test scope is deliberately narrow: it covers wheel-specific concerns (import, `__version__`, CppMicroServices auto-load bundling, the environment after the import) plus a single functional sanity check.
Comprehensive binding coverage lives in the `mitkPythonBindingsTest` pytest suite described above — running those against the wheel would be redundant.

### Standalone usage

The `build_wheel.py` script can also be invoked manually outside of the CMake build:

```bash
python Wrapping/Python/wheel/build_wheel.py --build-dir <MITK-build>
```

The wheel is written to the build directory by default.
Use `--output-dir` to write it elsewhere, or `--skip-repair` to skip the delocator step for debugging.

## API documentation (Sphinx)

Doxygen does not handle Python well: it does not understand Google-style docstrings, dataclasses, or `typing.Literal`/union hints, and its native Python rendering undersells a typed binding surface.
For that reason, the `mitk` Python package has its own Sphinx-based documentation site, built and published independently of this C++ Doxygen site.

The Python documentation lives at <https://mitk-python.readthedocs.io/en/2026.12/>.
It is also reachable from the "Python API" tab in the top navigation bar of this Doxygen site.

### Sources

The Sphinx project sits next to the bindings, in `Wrapping/Python/docs/`:

- `conf.py`: Sphinx configuration (autodoc + napoleon + autosummary + autodoc-typehints + myst-parser + sphinx-copybutton + `sphinx_book_theme`).
- `requirements.txt`: pinned toolchain.
- `index.md`, `installation.md`, `getting_started.md`, `user_guide/*.md`, `api/index.md`: narrative pages and the autosummary-driven API reference.

The auto-generated API reference is populated by importing the freshly-built `mitk` package and reading docstrings off the compiled pybind11 extension.
Google-style docstrings (with `Args:` / `Returns:` / `Raises:` / `Examples:` sections) on each binding are the source of truth; keep them in sync when the bindings change.

### Building the docs locally

There is a dedicated CMake target:

```bash
cmake --build <build-dir> --target mitk_python_docs
```

The target depends on `mitk_python_bindings`.
On first invocation it creates a dedicated venv at `<build-dir>/mitk_python_docs_venv` (with `--system-site-packages` so the just-built `mitk` package is importable) and pip-installs the Sphinx toolchain from `requirements.txt` into that venv.
The venv is reused on subsequent runs.
This deliberately keeps the toolchain out of the embedded build Python, because on Windows the standalone Python's user-site directory is shared with the system Python and pollutes both.

The HTML lands in `<build-dir>/Documentation/Python/html/`.

The `-W` flag (warnings-as-errors) is passed to `sphinx-build`, so docstring syntax errors or duplicated definitions fail the build.
Missing-target cross-references (e.g. a stale `:py:class:` pointing at a name that no longer exists) only fail the build when `nitpicky = True` is set in `conf.py`; the default is off, so silently-broken cross-refs need to be caught at review time.

### Publishing

The published site is hosted on Read the Docs at <https://mitk-python.readthedocs.io/en/2026.12/>. A separate repository, `MITK/mitk-python-docs`, drives the build: it fetches `Wrapping/Python/docs` from here and runs `sphinx-build` against the `mitk-python` wheel installed from PyPI, so the site tracks the bindings without keeping a second copy of the sources.

### What goes where

- Consumer-facing (`pip install mitk-python`, NumPy interop, file I/O, geometry, properties) lives on the Sphinx site.
- This Doxygen page (`PythonInMITK`) is the developer-facing reference: how the wheel is built, how the C++ side embeds Python, why Standalone Python Builds, platform quirks, and so on.

The two are intentionally complementary, not duplicates.

## Quirks

As mentioned at the beginning, Python integration is a complex and sometimes fragile feature that can easily break in certain scenarios.
In particular, differences between our supported platforms—Windows, Linux, and macOS—can be challenging.
This section collects a few non-obvious quirks.

### Python home on macOS

Python derives its home from the location of the executable, which does not work for an executable inside an application bundle.
On macOS, `mitk::PythonContext` therefore passes the home determined by `mitk::PythonHelper::GetHomePath()` to the interpreter when it starts it.
`MitkPreloadPython` unsets the `PYTHONHOME` environment variable on all platforms.

### OpenMP on macOS

While Python Standalone Builds have proven to be the most reliable and isolated solution for us, we have encountered conflicts between the OpenMP libraries used by MITK and certain Python packages on macOS.
To avoid these issues, OpenMP is automatically disabled on macOS whenever Python is enabled in the build system.

### Worker processes on macOS {#PythonInMITKWorkersMacOSSection}

Boost.Process normally waits for its children through a `SIGCHLD` handler, which would replace the one Qt installs for `QProcess`. Downloads and package installations run through `QProcess` and would then never notice that their process exited. `MitkPythonWorker` therefore builds with `BOOST_PROCESS_V2_DISABLE_SIGNALSET`, which no Boost release from 1.89 to 1.92 compiles on its own; `CMakeExternals/Boost/patches/process_disable_signalset.cmake` fixes that after the sources are fetched. A Boost that MITK does not provision (`MITK_USE_SYSTEM_Boost` or `Boost_ROOT`) needs the same fix and a compiled `boost_process` library.

macOS reports `_POSIX_SHARED_MEMORY_OBJECTS` as -1, although it supports POSIX shared memory. Boost.Interprocess would then emulate shared memory with files that Python cannot open, so `MitkPythonWorker` defines `BOOST_INTERPROCESS_POSIX_SHARED_MEMORY_OBJECTS`.

### Python tests on macOS

On macOS, the test driver for the `MitkPython` module attempts to load the Python library before the `MitkPreloadPython` autoload-module has a chance to load it as intended.
This premature loading fails because, in Standalone Python Builds, library paths on macOS are prefixed with `/install/lib/`.
To work around this, we use macOS’s `DYLD_INSERT_LIBRARIES` feature to manually preload the Python library by setting the `ENVIRONMENT` test property for all Python tests.
As a result, the tests run correctly via CTest, but still abort when executed directly.

### Converting Python into a framework for packaging on macOS

To sign an application bundle on macOS with `codesign`, the bundle must follow certain rules regarding the location and format of its binaries.
Therefore, we convert the `python` directory from `MITK-build` into `Python.framework` for packaging.
This conversion is handled in the `MITK-build/FixMacOSInstaller.cmake` script, which CPack executes as a post-build step.

The conversion moves `bin/` and `lib/` into `Versions/A/`, two directories deeper, after `macdeployqt` and the install rules have already written references relative to `@loader_path`.
`FixMacOSInstaller.cmake` therefore recomputes every such reference that leaves the moved directories, including the RPATH entries of the `mitk` module, and re-signs the binaries it changed: the bundle signature does not reach into `site-packages`.
A plain `cmake --install` keeps the original layout, and `mitk::PythonHelper::GetHomePath()` accepts both.

### Using the Python of an installed MITK

The `mitk` package of an installed MITK is used in two ways, and a change to packaging has to keep both working on all three platforms:

- **Embedded**: an MITK executable hosts the interpreter through `mitk::PythonContext`. `MitkPreloadPython` has loaded the Python library already, and MITK's own libraries are loaded, so `import mitk` finds everything in the process.
- **External**: the interpreter shipped with MITK runs a script that imports `mitk`. Nothing of MITK is loaded yet, so the extension module has to find MITK's libraries on its own, and through them the auto-load modules, which resolve their dependencies relative to themselves.

How the extension module finds the libraries in the external case:

- **Linux**: its install RPATH reaches `bin/` (`$ORIGIN/../../../../../bin`), set in `mitkInstallRules.cmake`.
- **macOS**: its install RPATH reaches `Contents/MacOS` and `Contents/Frameworks`. `macdeployqt` writes all references of the bundle relative to `@loader_path` instead of `@executable_path`, so they do not depend on which executable hosts the process.
- **Windows**: Python resolves the DLLs of an extension module only from directories registered with `os.add_dll_directory()`, not from `PATH`. `mitk/__init__.py` registers `bin/` when it finds MITK's DLLs there and also prepends it to `PATH`, through which CppMicroServices loads the auto-load modules.

The wheel solves the same problem with its own repair tools and keeps its own RPATH; none of this applies to it.

The Python library ships only inside the Python installation, and an MITK process loads a single copy of it. In MITK's executables, `MitkPreloadPython` loads it before `MitkPython` is loaded. A process that links `MitkPython` itself loads it at startup through the install RPATH of `MitkPython`, which reaches the library directory of the Python installation on Linux and macOS. On Windows, such a process has to load `MitkCore` first and delay-load `MitkPython`.

\ref PackagingPage describes how to verify these scenarios on a package.

### What importing mitk leaves in the environment {#PythonInMITKImportEnvironmentSection}

`import mitk` configures native libraries through environment variables, and every process started afterwards inherits the environment.
A variable that is right for the importing process can be wrong for an MITK executable started from it, e.g. a Workbench launched by a script that has imported `mitk` before.
A change to `mitk/__init__.py` or to the variables below has to consider both the process itself and the processes it starts.

- **`US_AUTOLOAD_PATHS`** (wheel only): the package directory, below which the wheel keeps its auto-load modules. CppMicroServices reads the variable once, when its library is loaded, so it is only needed during the import. `mitk/__init__.py` restores its previous state afterwards. An MITK executable that inherits it loads the auto-load modules of the wheel in addition to its own, and with them a second set of MITK's libraries: on macOS it aborts before `main()`, on Windows it ends up with the IO modules loaded twice.
- **`PYMITK`**: tells `MitkPreloadPython` to do nothing, as the process is hosted by Python. Its only reader is the activator of that module, which runs once, when the module is loaded together with **MitkCore**. An MITK executable that inherits the variable skips the preload as well.
  - The wheel sets it in `mitk/__init__.py` and restores its previous state after the import. It contains no `MitkPreloadPython`, so nothing reads the variable there.
  - The extension module sets it in all layouts (`Module.cpp`), but only when it is initialized. Its dependencies are loaded by then, **MitkCore** and `MitkPreloadPython` included. In the interpreter shipped with MITK, `MitkPreloadPython` therefore runs as in an MITK executable, and the variable only reaches the processes started afterwards.
- **`PATH`** (Windows only): the wheel prepends its library directory, an installed MITK its `bin/` directory (see above). Both entries stay. They do not affect an MITK executable that finds its libraries before `PATH` is searched: an installation has them next to the executable, and the scripts of a build tree prepend its own directories.

Code that starts an MITK executable from Python should not pass `US_AUTOLOAD_PATHS` and `PYMITK` on to it: wheels built before the variables were restored, and the interpreter shipped with MITK, leave them set.
`Wrapping/Python/wheel/test_wheel.py` checks that the wheel restores both variables and that a process started after the import can still import it.
