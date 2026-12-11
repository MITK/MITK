#[[ When increasing the minimum required version, check if Boost_ADDITIONAL_VERSIONS
    in CMake/PackageDepends/MITK_Boost_Config.cmake can be removed. See the first
    long comment in CMakeExternals/Boost.cmake for details. ]]

# These variables are used by Doxygen for the build instructions.
set(MITK_CMAKE_MINIMUM_REQUIRED_VERSION_WINDOWS 3.31)
set(MITK_CMAKE_MINIMUM_REQUIRED_VERSION_OTHER 3.28)

if(WIN32)
  set(MITK_CMAKE_MINIMUM_REQUIRED_VERSION ${MITK_CMAKE_MINIMUM_REQUIRED_VERSION_WINDOWS})
else()
  set(MITK_CMAKE_MINIMUM_REQUIRED_VERSION ${MITK_CMAKE_MINIMUM_REQUIRED_VERSION_OTHER})
endif()

# Newer CMake versions are expected to work but are not regularly tested.
set(MITK_CMAKE_MAXIMUM_TESTED_VERSION 4.3)

cmake_minimum_required(VERSION ${MITK_CMAKE_MINIMUM_REQUIRED_VERSION}...${MITK_CMAKE_MAXIMUM_TESTED_VERSION})

#-----------------------------------------------------------------------------
# Policies
#-----------------------------------------------------------------------------

#[[ T28060

    https://cmake.org/cmake/help/latest/policy/CMP0091.html
    https://cmake.org/cmake/help/latest/variable/CMAKE_MSVC_RUNTIME_LIBRARY.html

    CMP0091 is set to NEW by our minimum required CMake version. The value
    below equals the NEW default and is set explicitly only to document and
    pin our choice of the dynamic MSVC runtime library. External projects
    decide on their own, except for projects whose minimum required CMake
    version predates CMP0091 (see CMakeExternals/lz4.cmake and ACVD.cmake).
 ]]
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

#-----------------------------------------------------------------------------
# Superbuild Option - Enabled by default
#-----------------------------------------------------------------------------

option(MITK_USE_SUPERBUILD "Build MITK and the projects it depends on via SuperBuild.cmake." ON)

# project() creates the macOS deployment target cache entry itself (CMake 3
# fills it with the running macOS, CMake 4 leaves it empty), so whether one
# was specified is only known before.
if(DEFINED CACHE{CMAKE_OSX_DEPLOYMENT_TARGET} OR NOT "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
  set(_mitk_osx_deployment_target_specified TRUE)
else()
  set(_mitk_osx_deployment_target_specified FALSE)
endif()

if(MITK_USE_SUPERBUILD)
  project(MITK-superbuild)
  set(MITK_SOURCE_DIR ${PROJECT_SOURCE_DIR})
  set(MITK_BINARY_DIR ${PROJECT_BINARY_DIR})
else()
  project(MITK VERSION 2026.12.99)
  include_directories(SYSTEM ${MITK_SUPERBUILD_BINARY_DIR})
endif()

#-----------------------------------------------------------------------------
# MITK Extension Feature
#-----------------------------------------------------------------------------

set(MITK_EXTENSION_DIRS "" CACHE PATH "")

# MITK_EXTENSION_DIRS may be provided with native backslashes (for example
# "D:\MyExtension" on Windows). Normalize them to forward slashes; otherwise the
# raw value is written verbatim into the generated MITK-Configure initial cache
# file, where CMake rejects a backslash as an invalid escape sequence.
# The PATH type only improves the CMake GUI (directory picker); the value is
# still a string, so a semicolon-separated list of directories keeps working.
string(REPLACE "\\" "/" _mitk_extension_dirs "${MITK_EXTENSION_DIRS}")
set(MITK_EXTENSION_DIRS "${_mitk_extension_dirs}" CACHE PATH "" FORCE)
unset(_mitk_extension_dirs)

unset(MITK_ABSOLUTE_EXTENSION_DIRS)

foreach(MITK_EXTENSION_DIR ${MITK_EXTENSION_DIRS})
  get_filename_component(MITK_ABSOLUTE_EXTENSION_DIR "${MITK_EXTENSION_DIR}" ABSOLUTE)
  list(APPEND MITK_ABSOLUTE_EXTENSION_DIRS "${MITK_ABSOLUTE_EXTENSION_DIR}")
endforeach()

set(MITK_DIR_PLUS_EXTENSION_DIRS "${MITK_SOURCE_DIR}" ${MITK_ABSOLUTE_EXTENSION_DIRS})

#-----------------------------------------------------------------------------
# Update CMake module path
#-----------------------------------------------------------------------------

set(MITK_CMAKE_DIR ${MITK_SOURCE_DIR}/CMake)

set(CMAKE_MODULE_PATH ${MITK_CMAKE_DIR})

foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  set(MITK_CMAKE_EXTENSION_DIR "${MITK_EXTENSION_DIR}/CMake")
  if(EXISTS "${MITK_CMAKE_EXTENSION_DIR}")
    list(APPEND CMAKE_MODULE_PATH "${MITK_CMAKE_EXTENSION_DIR}")
  endif()
endforeach()

#-----------------------------------------------------------------------------
# CMake function(s) and macro(s)
#-----------------------------------------------------------------------------

# Standard CMake macros
include(FeatureSummary)
include(FindPackageHandleStandardArgs)

# MITK macros
include(mitkFunctionCheckCompilerFlags)
include(mitkMacroEmptyExternalProject)
include(mitkFunctionEnableBuildConfiguration)
include(mitkFunctionWhitelists)
include(mitkFunctionAddExternalProject)
include(mitkFunctionAddLibrarySearchPaths)
include(mitkFunctionRequireBoostLibraries)

# CRT deprecation warnings are suppressed via the MitkCompilerFlags target below.

#-----------------------------------------------------------------------------
# Set a default build type if none was specified
#-----------------------------------------------------------------------------

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  message(STATUS "Setting build type to 'Release' as none was specified.")
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)

  # Set the possible values of build type for cmake-gui
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY
               STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

set(MITK_CXX_STANDARD 20)

set(CMAKE_CXX_EXTENSIONS 0)
set(CMAKE_CXX_STANDARD ${MITK_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED 1)

# Without /Zc:__cplusplus, MSVC reports __cplusplus as 199711L regardless of
# the actual standard. This breaks third-party libraries (e.g. DCMTK) that
# check __cplusplus to detect C++11/14/17 support. Must be global because
# external projects built by the SuperBuild also need it.
if(MSVC)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /Zc:__cplusplus")
endif()

# This is necessary to avoid problems with compile feature checks.
# CMAKE_CXX_STANDARD seems to only set the -std=c++<std> flag for targets.
# However, compile flag checks also need to be done with -std=c++<std>.
# The MITK_CXX<std>_FLAG variable is also used for external projects
# build during the MITK super-build.
mitkFunctionCheckCompilerFlags("-std=c++${MITK_CXX_STANDARD}" MITK_CXX${MITK_CXX_STANDARD}_FLAG)

#-----------------------------------------------------------------------------
# Warn if source or build path is too long
#-----------------------------------------------------------------------------

if(WIN32)
  set(_src_dir_length_max 50)
  set(_bin_dir_length_max 50)
  if(MITK_USE_SUPERBUILD)
    set(_src_dir_length_max 34) # _src_dir_length_max - strlen(ep/src/ITK-build)
    set(_bin_dir_length_max 40) # _bin_dir_length_max - strlen(MITK-build)
  endif()

  string(LENGTH "${MITK_SOURCE_DIR}" _src_n)
  string(LENGTH "${MITK_BINARY_DIR}" _bin_n)

  # The warnings should be converted to errors
  if(_src_n GREATER _src_dir_length_max)
    message(WARNING "MITK source code directory path length is too long (${_src_n} > ${_src_dir_length_max})."
                    "Please move the MITK source code directory to a directory with a shorter path." )
  endif()
  if(_bin_n GREATER _bin_dir_length_max)
    message(WARNING "MITK build directory path length is too long (${_bin_n} > ${_bin_dir_length_max})."
                    "Please move the MITK build directory to a directory with a shorter path." )
  endif()
endif()

#-----------------------------------------------------------------------------
# Switch on parallel builds in Visual Studio
#-----------------------------------------------------------------------------

# Since Visual Studio 2019 v16.9 a new Multi-ToolTask scheduler is available,
# which schedules and limits tasks both within (was /MP) and across targets (-m).
# Make sure to add the -m option in build scripts when using MSBuild or CMake
# to build everything:
#
#   msbuild -m
#
#   resp.
#
#   cmake --build <path> -- -m

if(MSVC_VERSION VERSION_GREATER_EQUAL 1928)
  if(NOT CMAKE_VS_GLOBALS MATCHES "(^|;)UseMultiToolTask=")
    list(APPEND CMAKE_VS_GLOBALS UseMultiToolTask=true)
  endif()

  if(NOT CMAKE_VS_GLOBALS MATCHES "(^|;)EnforceProcessCountAcrossBuilds=")
    list(APPEND CMAKE_VS_GLOBALS EnforceProcessCountAcrossBuilds=true)
  endif()
endif()

#-----------------------------------------------------------------------------
# Explicitly set CMAKE_OSX_ARCHITECTURES if not set
#-----------------------------------------------------------------------------

if(APPLE)
  if(NOT CMAKE_OSX_ARCHITECTURES)
    include(CheckCXXSymbolExists)

    check_cxx_symbol_exists(__aarch64__ "" IS_ARM64)
    check_cxx_symbol_exists(__x86_64__ "" IS_X86_64)

    if(IS_ARM64)
      set(osx_arch "arm64")
    elseif(IS_X86_64)
      set(osx_arch "x86_64")
    else()
      message(FATAL_ERROR "Unknown architecture (expected arm64 or x86_64)!")
    endif()

    set(CMAKE_OSX_ARCHITECTURES "${osx_arch}" CACHE STRING "Build architecture for macOS" FORCE)
  endif()

  if(NOT MITK_CODESIGN_IDENTITY)
    set(MITK_CODESIGN_IDENTITY "-" CACHE STRING "Codesign identity for signing app bundles on macOS" FORCE)
  endif()
endif()

#-----------------------------------------------------------------------------
# Additional MITK Options (also shown during superbuild)
#-----------------------------------------------------------------------------

# -----------------------------------------
# General build options
option(BUILD_SHARED_LIBS "Build MITK with shared libraries" ON)
option(WITH_COVERAGE "Enable/Disable coverage" OFF)
option(BUILD_TESTING "Test the project" ON)
option(MITK_XVFB_TESTING "Execute test drivers through xvfb-run" OFF)
option(MITK_PCH "Enable precompiled headers" ON)

# Emit debug symbols for MITK's own code in Release builds (PDBs on MSVC,
# minimal DWARF on Linux, dSYM bundles on macOS) so release crash dumps are
# decodable, with no
# execution-speed cost (optimization and inlining are preserved; the MSVC
# binary ends up marginally larger).
# Declared here, before the superbuild include, so it can be forwarded to
# the inner build via mitk_cmake_boolean_args in SuperBuild.cmake.
option(MITK_RELEASE_DEBUG_SYMBOLS "Emit debug symbols for MITK code in Release builds" ON)

option(MITK_BUILD_ALL_APPS "Build all MITK applications" OFF)
option(MITK_BUILD_EXAMPLES "Build the MITK Examples" OFF)

mark_as_advanced(
  MITK_XVFB_TESTING
  MITK_BUILD_ALL_APPS
  MITK_PCH
)

#-----------------------------------------------------------------------------
# Set UI testing flags
#-----------------------------------------------------------------------------
if(MITK_XVFB_TESTING)
  # Without -noreset, Xvfb resets when its last client disconnects and drops
  # connections that arrive in the meantime. A test that closes its render
  # windows between two test cases and opens new ones right away then loses
  # its display. --server-args replaces the default server arguments of
  # xvfb-run, so the screen is given as well.
  set(MITK_XVFB_TESTING_COMMAND "xvfb-run" "--auto-servernum" "--server-args=-screen 0 1280x1024x24 -noreset" CACHE STRING "Command and options to test through Xvfb")
  mark_as_advanced(MITK_XVFB_TESTING_COMMAND)
endif(MITK_XVFB_TESTING)

# -----------------------------------------
# Other options
set(MITK_CUSTOM_REVISION_DESC "" CACHE STRING "Override MITK revision description")
mark_as_advanced(MITK_CUSTOM_REVISION_DESC)

set_property(GLOBAL PROPERTY MITK_EXTERNAL_PROJECTS "")

include(CMakeExternals/ExternalProjectList.cmake)

foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  set(MITK_CMAKE_EXTERNALS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/CMakeExternals")
  if(EXISTS "${MITK_CMAKE_EXTERNALS_EXTENSION_DIR}/ExternalProjectList.cmake")
    include("${MITK_CMAKE_EXTERNALS_EXTENSION_DIR}/ExternalProjectList.cmake")
  endif()
endforeach()

# -----------------------------------------
# Other MITK_USE_* options not related to
# external projects build via the
# MITK superbuild

option(MITK_USE_BLUEBERRY "Build the BlueBerry platform" ON)
option(MITK_USE_OpenMP "Use OpenMP" ON)

#-----------------------------------------------------------------------------
# Build configurations
#-----------------------------------------------------------------------------

set(_buildConfigs "Custom")

file(GLOB _buildConfigFiles CMake/BuildConfigurations/*.cmake)

foreach(_buildConfigFile ${_buildConfigFiles})
  get_filename_component(_buildConfigFile ${_buildConfigFile} NAME_WE)
  list(APPEND _buildConfigs ${_buildConfigFile})
endforeach()

foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  file(GLOB _extBuildConfigFiles "${MITK_EXTENSION_DIR}/CMake/BuildConfigurations/*.cmake")

  foreach(_extBuildConfigFile ${_extBuildConfigFiles})
    get_filename_component(_extBuildConfigFile "${_extBuildConfigFile}" NAME_WE)
    list(APPEND _buildConfigs "${_extBuildConfigFile}")
  endforeach()

  list(REMOVE_DUPLICATES _buildConfigs)
endforeach()

set(MITK_BUILD_CONFIGURATION "WorkbenchRelease" CACHE STRING "Use pre-defined MITK configurations")
set_property(CACHE MITK_BUILD_CONFIGURATION PROPERTY STRINGS ${_buildConfigs})

mitkFunctionEnableBuildConfiguration()

mitkFunctionCreateWhitelistPaths(MITK)
mitkFunctionFindWhitelists(MITK)

# -----------------------------------------
# Qt version related variables

option(MITK_USE_Qt6 "Use Qt 6 library" ON)

if(MITK_USE_Qt6)
  set(MITK_QT6_MINIMUM_VERSION 6.10)
  set(MITK_QT6_COMPONENTS
    Concurrent
    Core
    Core5Compat
    Gui
    Help
    LinguistTools
    Network
    OpenGL
    OpenGLWidgets
    PrintSupport
    Qml
    Sql
    StateMachine
    Svg
    ToolsTools
    UiTools
    Widgets
    Xml
  )
  if(APPLE)
    list(APPEND MITK_QT6_COMPONENTS DBus)
  endif()

  # Hint at default install locations of Qt
  if(NOT Qt6_DIR)
    if(MSVC)
      set(_dir_candidates "C:/Qt")

      if(CMAKE_GENERATOR MATCHES "^Visual Studio [0-9]+ ([0-9]+)")
        set(_compilers "msvc${CMAKE_MATCH_1}")
      elseif(CMAKE_GENERATOR MATCHES "Ninja")
        include(mitkFunctionGetMSVCVersion)
        mitkFunctionGetMSVCVersion()
        if(VISUAL_STUDIO_PRODUCT_NAME MATCHES "^Visual Studio ([0-9]+)")
          set(_compilers "msvc${CMAKE_MATCH_1}")
        endif()
      endif()

      if(_compilers MATCHES "[0-9]+")
        if(CMAKE_MATCH_0 EQUAL 2026)
          list(APPEND _compilers "msvc2022" "msvc2019") # Binary compatible
        elseif(CMAKE_MATCH_0 EQUAL 2022)
          list(APPEND _compilers "msvc2019") # Binary compatible
        endif()
      endif()
    else()
      set(_dir_candidates ~/Qt)

      if(APPLE)
        set(_compilers clang)
      else()
        list(APPEND _dir_candidates /opt/Qt)
        set(_compilers gcc)
      endif()
    endif()

    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
      foreach(_compiler ${_compilers})
        list(APPEND _compilers64 "${_compiler}_64")
      endforeach()
      set(_compilers ${_compilers64})
    endif()

    if(APPLE)
      list(APPEND _compilers macos)
    endif()

    foreach(_dir_candidate ${_dir_candidates})
      get_filename_component(_dir_candidate ${_dir_candidate} REALPATH)
      foreach(_compiler ${_compilers})
        set(_glob_expression "${_dir_candidate}/6.*/${_compiler}")
        file(GLOB _hints ${_glob_expression})
        list(SORT _hints)
        list(APPEND MITK_QT6_HINTS ${_hints})
      endforeach()
    endforeach()
  endif()

  find_package(Qt6 ${MITK_QT6_MINIMUM_VERSION} COMPONENTS ${MITK_QT6_COMPONENTS} REQUIRED HINTS ${MITK_QT6_HINTS})

  get_target_property(QT_QMAKE_EXECUTABLE Qt6::qmake LOCATION)
  get_target_property(QT_HELPGENERATOR_EXECUTABLE Qt6::qhelpgenerator LOCATION)

  if(LINUX)
    execute_process(COMMAND "${QT_QMAKE_EXECUTABLE}" -query QT_INSTALL_LIBEXECS
      OUTPUT_VARIABLE QT_INSTALL_LIBEXECS OUTPUT_STRIP_TRAILING_WHITESPACE)
    execute_process(COMMAND "${QT_QMAKE_EXECUTABLE}" -query QT_INSTALL_DATA
      OUTPUT_VARIABLE QT_INSTALL_DATA OUTPUT_STRIP_TRAILING_WHITESPACE)
    execute_process(COMMAND "${QT_QMAKE_EXECUTABLE}" -query QT_INSTALL_TRANSLATIONS
      OUTPUT_VARIABLE QT_INSTALL_TRANSLATIONS OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
endif()

if(Qt6_DIR)
  list(APPEND CMAKE_PREFIX_PATH "${Qt6_DIR}/../../..")
  list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
endif()

if(APPLE)
  include(mitkFunctionCheckMacOSDeploymentTarget)
  mitkFunctionCheckMacOSDeploymentTarget(SPECIFIED ${_mitk_osx_deployment_target_specified})
endif()

# -----------------------------------------
# Custom dependency logic

option(MITK_USE_SYSTEM_Boost "Use the system Boost" OFF)

set(MITK_REQUIRED_OPENSSL_VERSION 3.5) # Match Python's OpenSSL version on Windows

if(WIN32)
  find_package(OpenSSL ${MITK_REQUIRED_OPENSSL_VERSION} EXACT)
else()
  find_package(OpenSSL 3)
endif()

# MITK's own header-only Boost usage. The dependency closure of these libraries
# (and of the compiled ones below) is resolved and provisioned automatically.
set(_mitk_minimum_boost_libraries "lexical_cast;preprocessor;uuid")
set(MITK_USE_Boost_HEADER_LIBRARIES "${_mitk_minimum_boost_libraries}" CACHE STRING "Semicolon-separated Boost libraries used header-only (dependency closure resolved automatically)")

# MITK cannot build without its minimum header set. Restore any of these
# libraries that were individually removed from the cache value, while keeping
# any extra libraries the user added.
set(_boost_header_libraries ${MITK_USE_Boost_HEADER_LIBRARIES})
set(_restored_boost_libraries FALSE)
foreach(_lib IN LISTS _mitk_minimum_boost_libraries)
  if(NOT _lib IN_LIST _boost_header_libraries)
    list(APPEND _boost_header_libraries ${_lib})
    set(_restored_boost_libraries TRUE)
  endif()
endforeach()
if(_restored_boost_libraries)
  set(MITK_USE_Boost_HEADER_LIBRARIES "${_boost_header_libraries}" CACHE STRING "Semicolon-separated Boost libraries used header-only (dependency closure resolved automatically)" FORCE)
endif()

# Boost libraries that are compiled and linked (none by default; e.g. process).
set(MITK_USE_Boost_COMPILED_LIBRARIES "" CACHE STRING "Semicolon-separated Boost libraries to compile and link (dependency closure resolved automatically)")

# Boost libraries required by optional features.
if(MITK_USE_Python3)
  # MitkPythonWorker: worker processes and the shared memory they map.
  mitkFunctionRequireBoostLibraries(HEADER MITK_USE_Python3 interprocess)
  mitkFunctionRequireBoostLibraries(COMPILED MITK_USE_Python3 process)
endif()

if(MITK_USE_httplib AND NOT OpenSSL_FOUND)
  set(openssl_message "Could not find OpenSSL.\n")
  if(UNIX)
    if(APPLE)
      set(openssl_message "\
${openssl_message}Please install it with MacPorts or Homebrew, for example.
")
    else()
      set(openssl_message "\
${openssl_message}Please install its development package (for example libssl-dev \
on Ubuntu).
")
    endif()
  else()
    set(openssl_message "\
${openssl_message}Please install OpenSSL v${MITK_REQUIRED_OPENSSL_VERSION} (exact \
version required). We recommend builds from Shining Light Productions:
  https://slproweb.com/products/Win32OpenSSL.html
You will likely want to download the installer named something like:
  Win64 OpenSSL v${MITK_REQUIRED_OPENSSL_VERSION}.x (not the \"Light\" variant)
If you previously installed another version to the same location, make sure \
to uninstall it first.
")
  endif()
  set(openssl_message "\
${openssl_message}If OpenSSL still cannot be found, you can help CMake locate \
it by setting the OPENSSL_ROOT_DIR variable to the root directory of an OpenSSL \
installation. Make sure to clear any cached variables of partially detected \
OpenSSL versions beforehand, or they may be mixed up.
")
  message(FATAL_ERROR ${openssl_message})
endif()

if(MITK_USE_Python3)
  # Debug builds with Python are troublesome: only offer release build types.
  if(CMAKE_CONFIGURATION_TYPES)
    set(config_types ${CMAKE_CONFIGURATION_TYPES})
    list(FIND config_types "Debug" debug_index)
    if(NOT debug_index EQUAL -1)
      list(REMOVE_AT config_types ${debug_index})
      set(CMAKE_CONFIGURATION_TYPES "${config_types}" CACHE STRING "" FORCE)
      message(NOTICE "Removed \"Debug\" from CMAKE_CONFIGURATION_TYPES. Debug builds with Python are not supported.")
    endif()
  else()
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Release" "MinSizeRel" "RelWithDebInfo")
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
      message(WARNING "Debug builds with Python are not supported.")
    endif()
  endif()

  if(APPLE AND MITK_USE_OpenMP)
    message(WARNING "OpenMP is not supported on macOS when MITK_USE_Python3 is enabled.")
    set(MITK_USE_OpenMP OFF CACHE BOOL "" FORCE)
  endif()
else()
  # MITK_USE_Python3 is OFF - ensure Debug configuration is available
  if(CMAKE_CONFIGURATION_TYPES)
    set(config_types ${CMAKE_CONFIGURATION_TYPES})
    list(FIND config_types "Debug" debug_index)
    if(debug_index EQUAL -1)
      # Debug is not present, add it back
      list(INSERT config_types 0 "Debug")
      set(CMAKE_CONFIGURATION_TYPES "${config_types}" CACHE STRING "" FORCE)
      message(NOTICE "Added \"Debug\" back to CMAKE_CONFIGURATION_TYPES since Python3 is disabled.")
    endif()
  else()
    # For single-config generators, restore the full list of build types
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
  endif()
endif()

if(BUILD_TESTING AND NOT MITK_USE_CppUnit)
  message("> Forcing MITK_USE_CppUnit to ON because BUILD_TESTING=ON")
  set(MITK_USE_CppUnit ON CACHE BOOL "Use CppUnit for unit tests" FORCE)
endif()

if(MITK_USE_BLUEBERRY)
  option(MITK_BUILD_ALL_PLUGINS "Build all MITK plugins" OFF)
  mark_as_advanced(MITK_BUILD_ALL_PLUGINS)

  if(NOT MITK_USE_CTK)
    message("> Forcing MITK_USE_CTK to ON because of MITK_USE_BLUEBERRY")
    set(MITK_USE_CTK ON CACHE BOOL "Use CTK in MITK" FORCE)
  endif()
endif()

#-----------------------------------------------------------------------------
# Pixel type multiplexing
#-----------------------------------------------------------------------------

# Customize the default pixel types for multiplex macros

set(MITK_ACCESSBYITK_INTEGRAL_PIXEL_TYPES
    "int, unsigned int, short, unsigned short, char, unsigned char"
    CACHE STRING "List of integral pixel types used in AccessByItk and InstantiateAccessFunction macros")

set(MITK_ACCESSBYITK_FLOATING_PIXEL_TYPES
    "double, float"
    CACHE STRING "List of floating pixel types used in AccessByItk and InstantiateAccessFunction macros")

set(MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES
    "itk::RGBPixel<unsigned char>, itk::RGBAPixel<unsigned char>"
    CACHE STRING "List of composite pixel types used in AccessByItk and InstantiateAccessFunction macros")

set(MITK_ACCESSBYITK_DIMENSIONS
    "2,3"
    CACHE STRING "List of dimensions used in AccessByItk and InstantiateAccessFunction macros")

mark_as_advanced(MITK_ACCESSBYITK_INTEGRAL_PIXEL_TYPES
                 MITK_ACCESSBYITK_FLOATING_PIXEL_TYPES
                 MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES
                 MITK_ACCESSBYITK_DIMENSIONS
                )

# consistency checks

if(NOT MITK_ACCESSBYITK_INTEGRAL_PIXEL_TYPES)
  set(MITK_ACCESSBYITK_INTEGRAL_PIXEL_TYPES
      "int, unsigned int, short, unsigned short, char, unsigned char"
      CACHE STRING "List of integral pixel types used in AccessByItk and InstantiateAccessFunction macros" FORCE)
endif()

if(NOT MITK_ACCESSBYITK_FLOATING_PIXEL_TYPES)
  set(MITK_ACCESSBYITK_FLOATING_PIXEL_TYPES
      "double, float"
      CACHE STRING "List of floating pixel types used in AccessByItk and InstantiateAccessFunction macros" FORCE)
endif()

if(NOT MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES)
  set(MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES
    "itk::RGBPixel<unsigned char>, itk::RGBAPixel<unsigned char>"
    CACHE STRING "List of composite pixel types used in AccessByItk and InstantiateAccessFunction macros" FORCE)
endif()

if(NOT MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES)
  string(REPLACE "," ";" _integral_types ${MITK_ACCESSBYITK_INTEGRAL_PIXEL_TYPES})
  string(REPLACE "," ";" _floating_types ${MITK_ACCESSBYITK_FLOATING_PIXEL_TYPES})
  foreach(_scalar_type ${_integral_types} ${_floating_types})
    set(MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES
        "${MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES}itk::VariableLengthVector<${_scalar_type}>,")
  endforeach()
  string(LENGTH "${MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES}" _length)
  math(EXPR _length "${_length} - 1")
  string(SUBSTRING "${MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES}" 0 ${_length} MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES)
  set(MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES ${MITK_ACCESSBYITK_VECTOR_PIXEL_TYPES}
      CACHE STRING "List of vector pixel types used in AccessByItk and InstantiateAccessFunction macros for itk::VectorImage types" FORCE)
endif()

if(NOT MITK_ACCESSBYITK_DIMENSIONS)
  set(MITK_ACCESSBYITK_DIMENSIONS
      "2,3"
      CACHE STRING "List of dimensions used in AccessByItk and InstantiateAccessFunction macros")
endif()

find_package(Git REQUIRED)

#-----------------------------------------------------------------------------
# Superbuild script
#-----------------------------------------------------------------------------

if(MITK_USE_SUPERBUILD)
  include("${CMAKE_CURRENT_SOURCE_DIR}/SuperBuild.cmake")

  # Print configuration summary
  message("\n\n")
  feature_summary(
    DESCRIPTION "------- FEATURE SUMMARY FOR ${PROJECT_NAME} -------"
    WHAT ALL)
  return()
endif()

#*****************************************************************************
#****************************  END OF SUPERBUILD  ****************************
#*****************************************************************************

#-----------------------------------------------------------------------------
# Organize MITK targets in folders
#-----------------------------------------------------------------------------

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(MITK_ROOT_FOLDER "MITK" CACHE STRING "")
mark_as_advanced(MITK_ROOT_FOLDER)

# Collect the helper targets that CMake generates for AUTOMOC/AUTOUIC/AUTORCC
# (<target>_autogen, <target>_autogen_timestamp_deps, RCC) into one folder
# instead of scattering them next to the real targets. Global property, so it
# is a single folder for the whole solution.
set_property(GLOBAL PROPERTY AUTOGEN_TARGETS_FOLDER "${MITK_ROOT_FOLDER}/Autogen")

#-----------------------------------------------------------------------------
# CMake function(s) and macro(s)
#-----------------------------------------------------------------------------

include(WriteBasicConfigVersionFile)
include(CheckCXXSourceCompiles)
include(GenerateExportHeader)

include(mitkFunctionAddManifest)
include(mitkFunctionAddCustomModuleTest)
include(mitkFunctionCheckModuleDependencies)
include(mitkFunctionCompileSnippets)
include(mitkFunctionConfigureVisualStudioUserProjectFile)
include(mitkFunctionCreateBlueBerryApplication)
include(mitkFunctionCreateCommandLineApp)
include(mitkFunctionCreateModule)
include(mitkFunctionCreatePlugin)
include(mitkFunctionCreateProvisioningFile)
include(mitkFunctionGetLibrarySearchPaths)
include(mitkFunctionGetVersion)
include(mitkFunctionGetVersionDescription)
include(mitkFunctionInstallCTKPlugin)
include(mitkFunctionInstallThirdPartyCTKPlugins)
include(mitkFunctionOrganizeSources)
include(mitkFunctionUseModules)
if( ${MITK_USE_MatchPoint} )
  include(mitkFunctionCreateMatchPointDeployedAlgorithm)
endif()
include(mitkMacroConfigureItkPixelTypes)
include(mitkMacroCreateExecutable)
include(mitkMacroCreateModuleTests)
include(mitkMacroGenerateToolsLibrary)
include(mitkMacroGetLinuxDistribution)
include(mitkMacroGetPMDPlatformString)
include(mitkFunctionDeployQt)
include(mitkMacroMultiplexPicType)

#-----------------------------------------------------------------------------
# Global CMake variables
#-----------------------------------------------------------------------------

if(NOT DEFINED CMAKE_DEBUG_POSTFIX)
  # We can't do this yet because the CTK Plugin Framework
  # cannot cope with a postfix yet.
  #set(CMAKE_DEBUG_POSTFIX d)
endif()

# MITK does not use C++20 named modules or "import std;". At C++20 the compiler
# toolchain scans every source for module dependencies by default, a per-target
# cost that buys nothing here. Disabling it cut a full clean build by about 14%
# in our measurements (Visual Studio 2026 / MSVC). Applies to the MITK build,
# not the SuperBuild. Re-enable if MITK ever adopts C++20 modules.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

#-----------------------------------------------------------------------------
# Output directories.
#-----------------------------------------------------------------------------

set(_default_LIBRARY_output_dir lib)
set(_default_RUNTIME_output_dir bin)
set(_default_ARCHIVE_output_dir lib)

foreach(type LIBRARY RUNTIME ARCHIVE)
  # Make sure the directory exists
  if(MITK_CMAKE_${type}_OUTPUT_DIRECTORY
     AND NOT EXISTS ${MITK_CMAKE_${type}_OUTPUT_DIRECTORY})
    message("Creating directory MITK_CMAKE_${type}_OUTPUT_DIRECTORY: ${MITK_CMAKE_${type}_OUTPUT_DIRECTORY}")
    file(MAKE_DIRECTORY "${MITK_CMAKE_${type}_OUTPUT_DIRECTORY}")
  endif()

  if(MITK_CMAKE_${type}_OUTPUT_DIRECTORY)
    set(CMAKE_${type}_OUTPUT_DIRECTORY ${MITK_CMAKE_${type}_OUTPUT_DIRECTORY})
  else()
    set(CMAKE_${type}_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/${_default_${type}_output_dir})
    set(MITK_CMAKE_${type}_OUTPUT_DIRECTORY ${CMAKE_${type}_OUTPUT_DIRECTORY})
  endif()

  set(CMAKE_${type}_OUTPUT_DIRECTORY ${CMAKE_${type}_OUTPUT_DIRECTORY} CACHE INTERNAL "Output directory for ${type} files.")
  mark_as_advanced(CMAKE_${type}_OUTPUT_DIRECTORY)
endforeach()

#-----------------------------------------------------------------------------
# Set MITK specific options and variables (NOT available during superbuild)
#-----------------------------------------------------------------------------

if(OpenSSL_FOUND AND WIN32)
  #[[ On Windows, CMake is able to locate the link libraries for OpenSSL but it
      does not look for the corresponding DLLs that we need to copy to our
      binary directories and include in packaging.

      Setting these paths manually is cumbersome so we try to use a simple
      heuristic to automatically set them:

        - Based on the link libraries (usually located in a lib folder),
          try to find the closest bin directory.
        - Use the base file names of the link libraries to find corresponding
          DLLs like "<base name>*.dll", that usually are named like
          "<base name>-3-x64.dll" or similar.
   ]]
  include(mitkFunctionFindClosestBinDirectory)

  set(openssl_ssl_dll "")
  set(openssl_crypto_dll "")

  if(OPENSSL_SSL_LIBRARY)
    set(openssl_ssl_lib "")

    list(LENGTH OPENSSL_SSL_LIBRARY num_items)
    if(num_items GREATER 1)
      list(FIND OPENSSL_SSL_LIBRARY "optimized" optimized)
      if(NOT optimized EQUAL -1)
        math(EXPR optimized "${optimized}+1")
        if(optimized LESS num_items)
          list(GET OPENSSL_SSL_LIBRARY ${optimized} openssl_ssl_lib)
        endif()
      endif()
    else()
      set(openssl_ssl_lib "${OPENSSL_SSL_LIBRARY}")
    endif()

    if(EXISTS "${openssl_ssl_lib}")
      mitkFindClosestBinDirectory("${openssl_ssl_lib}" openssl_bin_dir)

      if(openssl_bin_dir AND EXISTS "${openssl_bin_dir}")
        get_filename_component(openssl_ssl_basename "${openssl_ssl_lib}" NAME_WE)
        file(GLOB openssl_ssl_dll "${openssl_bin_dir}/${openssl_ssl_basename}*.dll")
        list(LENGTH openssl_ssl_dll num_findings)
        if(num_findings GREATER 1)
          set(openssl_ssl_dll "")
        endif()

        set(openssl_crypto_lib "")

        list(LENGTH OPENSSL_CRYPTO_LIBRARY num_items)
        if(num_items GREATER 1)
          list(FIND OPENSSL_CRYPTO_LIBRARY "optimized" optimized)
          if(NOT optimized EQUAL -1)
            math(EXPR optimized "${optimized}+1")
            if(optimized LESS num_items)
              list(GET OPENSSL_CRYPTO_LIBRARY ${optimized} openssl_crypto_lib)
            endif()
          endif()
        else()
          set(openssl_crypto_lib "${OPENSSL_CRYPTO_LIBRARY}")
        endif()

        get_filename_component(openssl_crypto_basename "${openssl_crypto_lib}" NAME_WE)
        file(GLOB openssl_crypto_dll "${openssl_bin_dir}/${openssl_crypto_basename}*.dll")
        list(LENGTH openssl_crypto_dll num_findings)
        if(num_findings GREATER 1)
          set(openssl_crypto_dll "")
        endif()
      endif()
    endif()
  endif()

  set(MITK_OPENSSL_SSL_DLL "${openssl_ssl_dll}" CACHE FILEPATH "")

  if(DEFINED CACHE{MITK_OPENSSL_SSL_DLL} AND NOT MITK_OPENSSL_SSL_DLL AND openssl_ssl_dll)
    set(MITK_OPENSSL_SSL_DLL "${openssl_ssl_dll}" CACHE FILEPATH "" FORCE)
  endif()

  set(MITK_OPENSSL_CRYPTO_DLL "${openssl_crypto_dll}" CACHE FILEPATH "")

  if(DEFINED CACHE{MITK_OPENSSL_CRYPTO_DLL} AND NOT MITK_OPENSSL_CRYPTO_DLL AND openssl_crypto_dll)
    set(MITK_OPENSSL_CRYPTO_DLL "${openssl_crypto_dll}" CACHE FILEPATH "" FORCE)
  endif()

  if(MITK_OPENSSL_SSL_DLL AND EXISTS "${MITK_OPENSSL_SSL_DLL}" AND MITK_OPENSSL_CRYPTO_DLL AND EXISTS "${MITK_OPENSSL_CRYPTO_DLL}")
    foreach(config_type ${CMAKE_CONFIGURATION_TYPES})
      execute_process(COMMAND "${CMAKE_COMMAND}" -E make_directory "${MITK_BINARY_DIR}/bin/${config_type}")
      configure_file("${MITK_OPENSSL_SSL_DLL}" "${MITK_BINARY_DIR}/bin/${config_type}/" COPYONLY)
      configure_file("${MITK_OPENSSL_CRYPTO_DLL}" "${MITK_BINARY_DIR}/bin/${config_type}/" COPYONLY)
    endforeach()

    install(FILES
      "${MITK_OPENSSL_SSL_DLL}"
      "${MITK_OPENSSL_CRYPTO_DLL}"
      DESTINATION bin
    )
  endif()
endif()

# Look for optional Doxygen package
find_package(Doxygen)

option(BLUEBERRY_DEBUG_SMARTPOINTER "Enable code for debugging smart pointers" OFF)
mark_as_advanced(BLUEBERRY_DEBUG_SMARTPOINTER)

# Ask the user to show the console window for applications
option(MITK_SHOW_CONSOLE_WINDOW "Use this to enable or disable the console window when starting MITK GUI Applications" ON)
mark_as_advanced(MITK_SHOW_CONSOLE_WINDOW)

if(NOT UNIX)
  set(MITK_WIN32_FORCE_STATIC "STATIC" CACHE INTERNAL "Use this variable to always build static libraries on non-unix platforms")
endif()

if(MITK_BUILD_ALL_PLUGINS)
  set(MITK_BUILD_ALL_PLUGINS_OPTION "FORCE_BUILD_ALL")
endif()

# Configure pixel types used for ITK image access multiplexing
mitkMacroConfigureItkPixelTypes()

# Configure module naming conventions
set(MITK_MODULE_NAME_REGEX_MATCH "^[A-Z].*$")
set(MITK_MODULE_NAME_REGEX_NOT_MATCH "^[Mm][Ii][Tt][Kk].*$")
set(MITK_DEFAULT_MODULE_NAME_PREFIX "Mitk")
set(MITK_MODULE_NAME_PREFIX ${MITK_DEFAULT_MODULE_NAME_PREFIX})
set(MITK_MODULE_NAME_DEFAULTS_TO_DIRECTORY_NAME 1)

#-----------------------------------------------------------------------------
# Get MITK version info
#-----------------------------------------------------------------------------

mitkFunctionGetVersion(${MITK_SOURCE_DIR} MITK)
mitkFunctionGetVersionDescription(${MITK_SOURCE_DIR} MITK)

# MITK_VERSION
set(MITK_VERSION_STRING "${MITK_VERSION_MAJOR}.${MITK_VERSION_MINOR}.${MITK_VERSION_PATCH}")
if(MITK_VERSION_PATCH STREQUAL "99")
  set(MITK_VERSION_STRING "${MITK_VERSION_STRING}-${MITK_REVISION_SHORTID}")
endif()

#-----------------------------------------------------------------------------
# Installation preparation
#
# These should be set before any MITK install macros are used
#-----------------------------------------------------------------------------

# on macOS all BlueBerry plugins get copied into every
# application bundle (.app directory) specified here
if(MITK_USE_BLUEBERRY AND APPLE)

  foreach(MITK_EXTENSION_DIR ${MITK_DIR_PLUS_EXTENSION_DIRS})
    set(MITK_APPLICATIONS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Applications")
    if(EXISTS "${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
      set(MITK_APPS "")
      include("${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
      foreach(mitk_app ${MITK_APPS})
        # extract option_name
        string(REPLACE "^^" "\\;" target_info ${mitk_app})
        set(target_info_list ${target_info})
        list(GET target_info_list 1 option_name)
        list(GET target_info_list 0 app_name)
        # check if the application is enabled
        if(${option_name} OR MITK_BUILD_ALL_APPS)
          set(MACOSX_BUNDLE_NAMES ${MACOSX_BUNDLE_NAMES} Mitk${app_name})
        endif()
      endforeach()
    endif()
  endforeach()

endif()

# Compute install destinations and runtime dependency set names.
#
# On macOS with bundles, each app gets its own install directories and its own
# RUNTIME_DEPENDENCY_SET so that dependency resolution is fully independent per
# bundle. On Windows/Linux, there is a single flat "bin/" layout shared by all
# executables, with a single dependency set.
#
# The lists MITK_INSTALL_BINDIR, MITK_INSTALL_FRAMEWORKSDIR, and
# MITK_RUNTIME_DEPENDENCY_SETS are parallel lists (same length, matching
# indices). Install sites loop over them with foreach(... IN ZIP_LISTS ...) or
# paired index access.

if(APPLE AND MACOSX_BUNDLE_NAMES)
  set(_bindirs "")
  set(_fwdirs "")
  set(_depsets "")
  foreach(_bundle ${MACOSX_BUNDLE_NAMES})
    list(APPEND _bindirs "${_bundle}.app/Contents/MacOS")
    list(APPEND _fwdirs "${_bundle}.app/Contents/Frameworks")
    list(APPEND _depsets "mitk_deps_${_bundle}")
  endforeach()
  set(MITK_INSTALL_BINDIR "${_bindirs}" CACHE INTERNAL "")
  set(MITK_INSTALL_FRAMEWORKSDIR "${_fwdirs}" CACHE INTERNAL "")
  set(MITK_RUNTIME_DEPENDENCY_SETS "${_depsets}" CACHE INTERNAL "")
else()
  set(MITK_INSTALL_BINDIR "bin" CACHE INTERNAL "")
  set(MITK_INSTALL_FRAMEWORKSDIR "bin" CACHE INTERNAL "")
  set(MITK_RUNTIME_DEPENDENCY_SETS "mitk_deps" CACHE INTERNAL "")
endif()

#-----------------------------------------------------------------------------
# Crash-handler executable
#
# The out-of-process Crashpad handler is spawned, not linked, and the facility
# resolves it next to the running executable (see Modules/CrashHandling). Which
# directory that is differs per platform, so the handler is placed by three
# rules that have to agree on the name and on the file: the CrashHandling
# module (which also hands the name to the facility as a compile definition),
# mitkFunctionCreateBlueBerryApplication for macOS application bundles, and the
# install rules. Both are defined here so they cannot drift apart.
#-----------------------------------------------------------------------------

if(MITK_USE_sentry)
  set(MITK_CRASH_HANDLER_NAME "MitkCrashHandler${CMAKE_EXECUTABLE_SUFFIX}")
  if(MITK_EXTERNAL_PROJECT_PREFIX)
    set(MITK_CRASH_HANDLER_EXECUTABLE
        "${MITK_EXTERNAL_PROJECT_PREFIX}/bin/crashpad_handler${CMAKE_EXECUTABLE_SUFFIX}")
  endif()
endif()

#-----------------------------------------------------------------------------
# Set coverage Flags
#-----------------------------------------------------------------------------

if(WITH_COVERAGE)
  if("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU")
    set(coverage_flags "-g -fprofile-arcs -ftest-coverage -O0 -DNDEBUG")
    set(COVERAGE_CXX_FLAGS ${coverage_flags})
    set(COVERAGE_C_FLAGS ${coverage_flags})
  endif()
endif()

#-----------------------------------------------------------------------------
# MITK C/CXX Flags
#-----------------------------------------------------------------------------

set(MITK_C_FLAGS "${COVERAGE_C_FLAGS}")
set(MITK_C_FLAGS_DEBUG )
set(MITK_C_FLAGS_RELEASE )
set(MITK_CXX_FLAGS "${COVERAGE_CXX_FLAGS}")
set(MITK_CXX_FLAGS_DEBUG )
set(MITK_CXX_FLAGS_RELEASE )

set(MITK_EXE_LINKER_FLAGS )
set(MITK_SHARED_LINKER_FLAGS )

if(WIN32)
  # C4251: 'identifier' : class 'type' needs to have dll-interface to be used by
  # clients of class 'type2'. Structural on Windows: MITK_EXPORT classes contain
  # STL members by design, and the STL has no stable ABI across MSVC builds.
  # This is not a defect to fix per-class; keep the suppression.
  mitkFunctionCheckCompilerFlags("/wd4251" MITK_CXX_FLAGS)
endif()

if(NOT MSVC_VERSION)
  foreach(_flag
    -Wall
    -Wextra
    -Wpointer-arith
    -Winvalid-pch
    -Wcast-align
    -Wwrite-strings
    -Woverloaded-virtual
    -Wstrict-null-sentinel
    #-Wold-style-cast
    #-Wsign-promo
    -fdiagnostics-show-option
    )
    mitkFunctionCheckCAndCXXCompilerFlags(${_flag} MITK_C_FLAGS MITK_CXX_FLAGS)
  endforeach()
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT APPLE)
  mitkFunctionCheckCompilerFlags("-Wl,--no-undefined" MITK_SHARED_LINKER_FLAGS)
  mitkFunctionCheckCompilerFlags("-Wl,--as-needed" MITK_SHARED_LINKER_FLAGS)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  mitkFunctionCheckCAndCXXCompilerFlags("-fstack-protector-all" MITK_C_FLAGS MITK_CXX_FLAGS)

  # Respect a fortify level chosen by the packager (e.g. -D_FORTIFY_SOURCE=3):
  # redefining it is a warning and thus fatal under -Werror.
  if(NOT "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}" MATCHES "_FORTIFY_SOURCE")
    set(MITK_CXX_FLAGS_RELEASE "-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=2 ${MITK_CXX_FLAGS_RELEASE}")
  endif()
endif()

set(MITK_MODULE_LINKER_FLAGS ${MITK_SHARED_LINKER_FLAGS})
set(MITK_EXE_LINKER_FLAGS ${MITK_SHARED_LINKER_FLAGS})

#-----------------------------------------------------------------------------
# MITK Packages
#-----------------------------------------------------------------------------

set(MITK_MODULES_PACKAGE_DEPENDS_DIR ${MITK_SOURCE_DIR}/CMake/PackageDepends)
set(MODULES_PACKAGE_DEPENDS_DIRS ${MITK_MODULES_PACKAGE_DEPENDS_DIR})

foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  set(MITK_PACKAGE_DEPENDS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/CMake/PackageDepends")
  if(EXISTS "${MITK_PACKAGE_DEPENDS_EXTENSION_DIR}")
    list(APPEND MODULES_PACKAGE_DEPENDS_DIRS "${MITK_PACKAGE_DEPENDS_EXTENSION_DIR}")
  endif()
endforeach()

if(NOT MITK_USE_SYSTEM_Boost)
  set(Boost_NO_SYSTEM_PATHS 1)
endif()

set(Boost_USE_MULTITHREADED 1)
set(Boost_USE_STATIC_LIBS 0)
set(Boost_USE_STATIC_RUNTIME 0)
set(Boost_ADDITIONAL_VERSIONS 1.91 1.91.0)

# We need this later for a DCMTK workaround
set(_dcmtk_dir_orig ${DCMTK_DIR})

# Isolate configure-time Python probes (e.g. FindPython3's NumPy
# component) from user site-packages, so numpy resolves against MITK's
# standalone Python instead of a shadowing user-site install.
set(ENV{PYTHONNOUSERSITE} 1)

# FindPython3 caches the artifacts it discovered. The superbuild stages every
# CPython version to the same location, so those entries survive a switch of
# MITK_Python3_VERSION and end up inconsistent: the interpreter is re-probed,
# but a cached path to the previous version's runtime library is not, which
# makes the Development component fail to be found. Discard what FindPython3
# owns whenever the version changes and let it search again.
#
# Matched by prefix rather than by name: which entries the module caches is an
# implementation detail that differs between CMake versions and platforms,
# while namespacing them after the package is not. Entries naming an
# interpreter or a root directory are kept, because they are the input to the
# new search rather than a result of the old one.
if(MITK_USE_Python3 AND DEFINED MITK_Python3_VERSION AND
   NOT MITK_Python3_VERSION STREQUAL MITK_Python3_CACHED_VERSION)
  get_cmake_property(_cache_variables CACHE_VARIABLES)

  foreach(_cache_variable IN LISTS _cache_variables)
    if(_cache_variable MATCHES "^_?Python3?_" AND
       NOT _cache_variable MATCHES "_(EXECUTABLE|ROOT_DIR)$")
      unset(${_cache_variable} CACHE)
    endif()
  endforeach()

  # pybind11's FindPythonLibsNew caches the module suffix under its own prefix.
  foreach(_cache_variable PYTHON_IS_DEBUG PYTHON_MODULE_DEBUG_POSTFIX PYTHON_MODULE_EXTENSION)
    unset(${_cache_variable} CACHE)
  endforeach()

  if(MITK_Python3_CACHED_VERSION)
    message(STATUS "Embedded CPython changed from ${MITK_Python3_CACHED_VERSION} to "
      "${MITK_Python3_VERSION}, discarded cached Python3 artifacts")
  endif()

  set(MITK_Python3_CACHED_VERSION "${MITK_Python3_VERSION}" CACHE INTERNAL
    "CPython version the cached Python3 artifacts in this build tree belong to")
endif()

# This property is populated at the top half of this file
get_property(MITK_EXTERNAL_PROJECTS GLOBAL PROPERTY MITK_EXTERNAL_PROJECTS)
foreach(ep ${MITK_EXTERNAL_PROJECTS})
  get_property(_package GLOBAL PROPERTY MITK_${ep}_PACKAGE)
  get_property(_components GLOBAL PROPERTY MITK_${ep}_COMPONENTS)
  if(MITK_USE_${ep} AND _package)
    if(_components)
      find_package(${_package} COMPONENTS ${_components} QUIET CONFIG)
      if(NOT ${_package}_DIR)
        find_package(${_package} COMPONENTS ${_components} REQUIRED MODULE)
      endif()
    else()
      # Prefer config mode first because it finds external
      # <proj>Config.cmake files pointed at by <proj>_DIR variables.
      # Otherwise, existing Find<proj>.cmake files could fail.

      if(DEFINED ${_package}_DIR)
        #we store the information because it will be overwritten by find_package
        #and would get lost for all EPs that use on Find<proj>.cmake instead of config
        #files.
        set(_temp_EP_${_package}_dir ${${_package}_DIR})
      endif()

      find_package(${_package} QUIET CONFIG)
      string(TOUPPER "${_package}" _package_uc)
      if(NOT (${_package}_FOUND OR ${_package_uc}_FOUND))
        if(DEFINED _temp_EP_${_package}_dir)
            set(${_package}_DIR ${_temp_EP_${_package}_dir} CACHE PATH "externally set dir of the package ${_package}" FORCE)
        endif()

        find_package(${_package} REQUIRED)
      endif()
    endif()
  endif()
endforeach()

# Ensure that the MITK CMake module path comes first
set(CMAKE_MODULE_PATH
  ${MITK_CMAKE_DIR}
  ${CMAKE_MODULE_PATH}
  )

if(MITK_USE_DCMTK)
  if(${_dcmtk_dir_orig} MATCHES "${MITK_EXTERNAL_PROJECT_PREFIX}.*")
    # Help our FindDCMTK.cmake script find our super-build DCMTK
    set(DCMTK_DIR ${MITK_EXTERNAL_PROJECT_PREFIX})
  else()
    # Use the original value
    set(DCMTK_DIR ${_dcmtk_dir_orig})
  endif()
endif()

if(MITK_USE_DCMQI)
  # Due to the preferred CONFIG mode in find_package calls above,
  # the DCMQIConfig.cmake file is read, which does not provide useful
  # package information. We explicitly need MODULE mode to find DCMQI.
    # Help our FindDCMQI.cmake script find our super-build DCMQI
  set(DCMQI_DIR ${MITK_EXTERNAL_PROJECT_PREFIX})
  find_package(DCMQI REQUIRED)
endif()

if(MITK_USE_OpenMP)
  find_package(OpenMP REQUIRED COMPONENTS CXX)
endif()

# Qt support
if(MITK_USE_Qt6)
  if(MITK_USE_BLUEBERRY)
    option(BLUEBERRY_USE_QT_HELP "Enable support for integrating plugin documentation into Qt Help" ${DOXYGEN_FOUND})
    mark_as_advanced(BLUEBERRY_USE_QT_HELP)

    # Sanity checks for in-application BlueBerry plug-in help generation
    if(BLUEBERRY_USE_QT_HELP)
      set(_force_blueberry_use_qt_help_to_off 0)
      if(NOT DOXYGEN_FOUND)
        message("> Forcing BLUEBERRY_USE_QT_HELP to OFF because Doxygen was not found.")
        set(_force_blueberry_use_qt_help_to_off 1)
      endif()
      if(DOXYGEN_FOUND AND DOXYGEN_VERSION VERSION_LESS 1.8.7)
        message("> Forcing BLUEBERRY_USE_QT_HELP to OFF because Doxygen version 1.8.7 or newer not found.")
        set(_force_blueberry_use_qt_help_to_off 1)
      endif()

      if(NOT QT_HELPGENERATOR_EXECUTABLE)
        message("> Forcing BLUEBERRY_USE_QT_HELP to OFF because QT_HELPGENERATOR_EXECUTABLE is empty.")
        set(_force_blueberry_use_qt_help_to_off 1)
      endif()

      if(NOT MITK_USE_Qt6)
        message("> Forcing BLUEBERRY_USE_QT_HELP to OFF because MITK_USE_Qt6 is OFF.")
        set(_force_blueberry_use_qt_help_to_off 1)
      endif()

      if(_force_blueberry_use_qt_help_to_off)
        set(BLUEBERRY_USE_QT_HELP OFF CACHE BOOL "Enable support for integrating plugin documentation into Qt Help" FORCE)
      endif()
    endif()

    if(BLUEBERRY_QT_HELP_REQUIRED AND NOT BLUEBERRY_USE_QT_HELP)
      message(FATAL_ERROR "BLUEBERRY_USE_QT_HELP is required to be set to ON")
    endif()
  endif()

endif()

#-----------------------------------------------------------------------------
# Testing
#-----------------------------------------------------------------------------

if(BUILD_TESTING)
  enable_testing()

  # Configuration for the CMake-generated test driver
  set(CMAKE_TESTDRIVER_EXTRA_INCLUDES "#include <stdexcept>")
  set(CMAKE_TESTDRIVER_BEFORE_TESTMAIN "
    try
      {")
  set(CMAKE_TESTDRIVER_AFTER_TESTMAIN "
      }
      catch (const std::exception& e)
      {
        fprintf(stderr, \"%s\\n\", e.what());
        return EXIT_FAILURE;
      }
      catch (...)
      {
        printf(\"Exception caught in the test driver\\n\");
        return EXIT_FAILURE;
      }")

  set(MITK_TEST_OUTPUT_DIR "${MITK_BINARY_DIR}/test_output")
  if(NOT EXISTS ${MITK_TEST_OUTPUT_DIR})
    file(MAKE_DIRECTORY ${MITK_TEST_OUTPUT_DIR})
  endif()
endif()

configure_file(mitkTestingConfig.h.in ${MITK_BINARY_DIR}/mitkTestingConfig.h)

#-----------------------------------------------------------------------------
# MITK_SUPERBUILD_BINARY_DIR
#-----------------------------------------------------------------------------

# If MITK_SUPERBUILD_BINARY_DIR isn't defined, it means MITK is *NOT* build using Superbuild.
# In that specific case, MITK_SUPERBUILD_BINARY_DIR should default to MITK_BINARY_DIR
if(NOT DEFINED MITK_SUPERBUILD_BINARY_DIR)
  set(MITK_SUPERBUILD_BINARY_DIR ${MITK_BINARY_DIR})
endif()

#-----------------------------------------------------------------------------
# INTERFACE target carrying all MITK-specific compile flags
#-----------------------------------------------------------------------------

add_library(MitkCompilerFlags INTERFACE)

# Release debug symbols for MITK code only (see MITK_RELEASE_DEBUG_SYMBOLS).
# The flags ride MitkCompilerFlags, which only MITK modules/plugins/apps link,
# so third-party and bundled code stay symbol-free. Optimization and inlining
# are preserved, so there is no execution-speed cost:
#  - MSVC: /Z7 embeds CodeView in each .obj (no shared compiler PDB, so it is
#    parallel-build safe, unlike /Zi) and is codegen-identical to no debug
#    info; the linker still emits the per-DLL .pdb we archive. /O2 /Ob2 are
#    untouched (full inlining, unlike RelWithDebInfo's /Ob1).
#  - GCC/Clang: -g1 emits line tables, function descriptions and inline
#    entries, which is all a crash dump needs, at a quarter of the size of
#    full -g; it is codegen-neutral and needs no link-side flag. GCC 14 and
#    newer drop the inline entries of some vectorized loops at -g1, so such
#    a frame shows the caller's name with the callee's file and line.
#    Split
#    DWARF is deliberately not used: binutils 2.46 dropped dwp, llvm-dwp
#    does not cope with GCC's output in practice, and dump_syms ignores
#    .dwo and .dwp files altogether.
#  - macOS: -g is codegen-neutral; the linker leaves the DWARF in the
#    object files and dsymutil produces the .dSYM at archive time.
# The MSVC binary ends up marginally larger (~0.5%): /DEBUG makes /OPT:ICF
# fold slightly fewer identical functions to keep them individually
# debuggable. This is a code-size, not a runtime-speed, difference.
# Applied to both C++ and C so MITK's occasional C sources are covered too.
if(MITK_RELEASE_DEBUG_SYMBOLS)
  if(MSVC)
    set(_mitk_debug_symbol_flag "/Z7")
  elseif(APPLE)
    set(_mitk_debug_symbol_flag "-g")
  else()
    set(_mitk_debug_symbol_flag "-g1")
  endif()
  string(APPEND MITK_CXX_FLAGS_RELEASE " ${_mitk_debug_symbol_flag}")
  string(APPEND MITK_C_FLAGS_RELEASE " ${_mitk_debug_symbol_flag}")

  # A flag the compiler accepts but that generates nothing would only show
  # when a crash dump cannot be decoded, so assert the outcome on the Core
  # library. ELF only: the PDB and dSYM files are separate artifacts.
  if(BUILD_TESTING AND LINUX AND CMAKE_OBJDUMP AND CMAKE_BUILD_TYPE STREQUAL "Release")
    add_test(NAME mitkReleaseDebugSymbolsTest
      COMMAND "${CMAKE_COMMAND}"
        "-DMITK_DEBUG_SYMBOLS_BINARY=$<TARGET_FILE:MitkCore>"
        "-DMITK_DEBUG_SYMBOLS_OBJDUMP=${CMAKE_OBJDUMP}"
        -P "${MITK_SOURCE_DIR}/CMake/mitkTestReleaseDebugSymbols.cmake")
  endif()
endif()

# C++ and C flags (populated by mitkFunctionCheckCompilerFlags probes above)
foreach(_var MITK_CXX_FLAGS MITK_C_FLAGS MITK_CXX_FLAGS_RELEASE MITK_C_FLAGS_RELEASE)
  string(STRIP "${${_var}}" ${_var})
  # Collapse repeated spaces so the " "->";" split below emits no empty elements.
  string(REGEX REPLACE " +" " " ${_var} "${${_var}}")
endforeach()

if(MITK_CXX_FLAGS)
  string(REPLACE " " ";" _mitk_cxx_flags "${MITK_CXX_FLAGS}")
  target_compile_options(MitkCompilerFlags INTERFACE
    $<$<COMPILE_LANGUAGE:CXX>:${_mitk_cxx_flags}>)
endif()

if(MITK_C_FLAGS)
  string(REPLACE " " ";" _mitk_c_flags "${MITK_C_FLAGS}")
  target_compile_options(MitkCompilerFlags INTERFACE
    $<$<COMPILE_LANGUAGE:C>:${_mitk_c_flags}>)
endif()

if(MITK_CXX_FLAGS_RELEASE)
  string(REPLACE " " ";" _mitk_cxx_flags_release "${MITK_CXX_FLAGS_RELEASE}")
  target_compile_options(MitkCompilerFlags INTERFACE
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:${_mitk_cxx_flags_release}>)
endif()

if(MITK_C_FLAGS_RELEASE)
  string(REPLACE " " ";" _mitk_c_flags_release "${MITK_C_FLAGS_RELEASE}")
  target_compile_options(MitkCompilerFlags INTERFACE
    $<$<AND:$<COMPILE_LANGUAGE:C>,$<CONFIG:Release>>:${_mitk_c_flags_release}>)
endif()

# Platform compile definitions
if(WIN32)
  target_compile_definitions(MitkCompilerFlags INTERFACE
    WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

if(APPLE)
  target_compile_definitions(MitkCompilerFlags INTERFACE
    GL_SILENCE_DEPRECATION)
endif()

if(MSVC)
  # TODO: removing these would force a tree-wide migration to the
  # _s variants (fopen_s, strcpy_s, ...) and iterator-debug-aware
  # STL algorithms. Out of scope for warning cleanup; revisit as a
  # dedicated hardening pass.
  target_compile_definitions(MitkCompilerFlags INTERFACE
    _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS _SCL_SECURE_NO_WARNINGS)
endif()

# MSVC link flags for Release debug symbols. Kept on MitkCompilerFlags (MITK
# targets only) rather than the global CMAKE_*_LINKER_FLAGS_RELEASE, so the
# bundled and third-party inner-build targets are unaffected. /DEBUG:FULL
# produces a self-contained, archivable/shippable PDB (unlike /DEBUG:FASTLINK,
# which references the build's .obj files). /DEBUG silently flips the linker's
# /OPT defaults to /OPT:NOREF,NOICF, which would disable dead-code elimination
# and COMDAT folding and bloat the binary versus a plain Release; /OPT:REF
# /OPT:ICF restore them. Codegen is unchanged, though /DEBUG keeps ICF
# slightly more conservative, leaving the binary marginally larger.
# /PDBALTPATH records only the PDB's file name in the binary instead of its
# absolute path on the build host; debuggers match the PDB by its GUID. The
# linker's own %_PDB% placeholder does not survive the escaping of the Visual
# Studio generators, so the name comes from the consuming target instead.
if(MITK_RELEASE_DEBUG_SYMBOLS AND MSVC)
  target_link_options(MitkCompilerFlags INTERFACE
    $<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF;/PDBALTPATH:$<TARGET_PDB_FILE_NAME:$<TARGET_PROPERTY:NAME>>>)
endif()

# Linker flags remain global
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${MITK_EXE_LINKER_FLAGS}")
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} ${MITK_SHARED_LINKER_FLAGS}")
set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} ${MITK_MODULE_LINKER_FLAGS}")

#-----------------------------------------------------------------------------
# RPATH settings for installed targets
#-----------------------------------------------------------------------------

if(LINUX)
  set(CMAKE_INSTALL_RPATH "$ORIGIN;$ORIGIN/plugins")
elseif(APPLE)
  set(CMAKE_INSTALL_RPATH "@loader_path;@loader_path/plugins;@loader_path/../Frameworks")
  set(CMAKE_MACOSX_RPATH TRUE)
endif()

#-----------------------------------------------------------------------------
# Add subdirectories
#-----------------------------------------------------------------------------

add_subdirectory(Utilities)

add_subdirectory(Modules)

include("${CMAKE_CURRENT_SOURCE_DIR}/Modules/ModuleList.cmake")
mitkFunctionWhitelistModules(MITK MITK_MODULES)

set(MITK_ROOT_FOLDER_BACKUP "${MITK_ROOT_FOLDER}")
foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  get_filename_component(MITK_ROOT_FOLDER "${MITK_EXTENSION_DIR}" NAME)
  set(MITK_MODULES_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Modules")
  if(EXISTS "${MITK_MODULES_EXTENSION_DIR}/ModuleList.cmake")
    set(MITK_MODULES "")
    include("${MITK_MODULES_EXTENSION_DIR}/ModuleList.cmake")
    foreach(mitk_module ${MITK_MODULES})
      add_subdirectory("${MITK_MODULES_EXTENSION_DIR}/${mitk_module}" "Modules/${mitk_module}")
    endforeach()
  endif()
  set(MITK_MODULE_NAME_PREFIX ${MITK_DEFAULT_MODULE_NAME_PREFIX})
endforeach()
set(MITK_ROOT_FOLDER "${MITK_ROOT_FOLDER_BACKUP}")

add_subdirectory(Wrapping)

set(MITK_DOXYGEN_OUTPUT_DIR "${PROJECT_BINARY_DIR}/Documentation/Doxygen" CACHE PATH
  "Output directory for doxygen generated documentation.")

if(MITK_USE_BLUEBERRY)
  include("${CMAKE_CURRENT_SOURCE_DIR}/Plugins/PluginList.cmake")
  mitkFunctionWhitelistPlugins(MITK MITK_PLUGINS)

  set(mitk_plugins_fullpath "")
  foreach(mitk_plugin ${MITK_PLUGINS})
    list(APPEND mitk_plugins_fullpath Plugins/${mitk_plugin})
  endforeach()

  set(MITK_PLUGIN_REGEX_LIST "")
  foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
    set(MITK_PLUGINS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Plugins")
    if(EXISTS "${MITK_PLUGINS_EXTENSION_DIR}/PluginList.cmake")
      set(MITK_PLUGINS "")
      include("${MITK_PLUGINS_EXTENSION_DIR}/PluginList.cmake")
      foreach(mitk_plugin ${MITK_PLUGINS})
        list(APPEND mitk_plugins_fullpath "${MITK_PLUGINS_EXTENSION_DIR}/${mitk_plugin}")
      endforeach()
    endif()
  endforeach()

  if(EXISTS ${MITK_PRIVATE_MODULES}/PluginList.cmake)
    include(${MITK_PRIVATE_MODULES}/PluginList.cmake)

    foreach(mitk_plugin ${MITK_PRIVATE_PLUGINS})
      list(APPEND mitk_plugins_fullpath ${MITK_PRIVATE_MODULES}/${mitk_plugin})
    endforeach()
  endif()

  if(MITK_BUILD_EXAMPLES)
    include("${CMAKE_CURRENT_SOURCE_DIR}/Examples/Plugins/PluginList.cmake")
    set(mitk_example_plugins_fullpath )
    foreach(mitk_example_plugin ${MITK_EXAMPLE_PLUGINS})
      list(APPEND mitk_example_plugins_fullpath Examples/Plugins/${mitk_example_plugin})
      list(APPEND mitk_plugins_fullpath Examples/Plugins/${mitk_example_plugin})
    endforeach()
  endif()

  # Specify which plug-ins belong to this project
  macro(GetMyTargetLibraries all_target_libraries varname)
    set(re_ctkplugin_mitk "^org_mitk_[a-zA-Z0-9_]+$")
    set(re_ctkplugin_bb "^org_blueberry_[a-zA-Z0-9_]+$")
    set(_tmp_list)
    list(APPEND _tmp_list ${all_target_libraries})
    ctkMacroListFilter(_tmp_list re_ctkplugin_mitk re_ctkplugin_bb MITK_PLUGIN_REGEX_LIST OUTPUT_VARIABLE ${varname})
  endmacro()

  # Get infos about application directories and build options
  set(mitk_apps_fullpath "")
  foreach(MITK_EXTENSION_DIR ${MITK_DIR_PLUS_EXTENSION_DIRS})
    set(MITK_APPLICATIONS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Applications")
    if(EXISTS "${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
      set(MITK_APPS "")
      include("${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
      foreach(mitk_app ${MITK_APPS})
        # extract option_name
        string(REPLACE "^^" "\\;" target_info ${mitk_app})
        set(target_info_list ${target_info})
        list(GET target_info_list 0 directory_name)
        list(GET target_info_list 1 option_name)
        if(${option_name})
          list(APPEND mitk_apps_fullpath "${MITK_APPLICATIONS_EXTENSION_DIR}/${directory_name}^^${option_name}")
        endif()
      endforeach()
    endif()
  endforeach()

  if (mitk_plugins_fullpath)
    ctkMacroSetupPlugins(${mitk_plugins_fullpath}
                         BUILD_OPTION_PREFIX MITK_BUILD_
                         APPS ${mitk_apps_fullpath}
                         BUILD_ALL ${MITK_BUILD_ALL_PLUGINS}
                         COMPACT_OPTIONS)
  endif()

  set(MITK_PLUGIN_USE_FILE "${MITK_BINARY_DIR}/MitkPluginUseFile.cmake")
  if(${PROJECT_NAME}_PLUGIN_LIBRARIES)
    ctkFunctionGeneratePluginUseFile(${MITK_PLUGIN_USE_FILE})
  else()
    file(REMOVE ${MITK_PLUGIN_USE_FILE})
    set(MITK_PLUGIN_USE_FILE )
  endif()
endif()

#-----------------------------------------------------------------------------
# Documentation
#-----------------------------------------------------------------------------

set(MITK_DOXYGEN_ADDITIONAL_INPUT_DIRS)
set(MITK_DOXYGEN_ADDITIONAL_IMAGE_PATHS)
set(MITK_DOXYGEN_ADDITIONAL_EXAMPLE_PATHS)

foreach(MITK_EXTENSION_DIR ${MITK_DIR_PLUS_EXTENSION_DIRS})
  set(MITK_DOXYGEN_ADDITIONAL_INPUT_DIRS "${MITK_DOXYGEN_ADDITIONAL_INPUT_DIRS} \"${MITK_EXTENSION_DIR}\"")
  set(MITK_DOXYGEN_ADDITIONAL_IMAGE_PATHS "${MITK_DOXYGEN_ADDITIONAL_IMAGE_PATHS} \"${MITK_EXTENSION_DIR}\"")
  # MITK_DOXYGEN_ADDITIONAL_EXAMPLE_PATHS should be modified by MITK extensions as needed
endforeach()

if(DOXYGEN_FOUND)
  foreach(MITK_EXTENSION_DIR ${MITK_DIR_PLUS_EXTENSION_DIRS})
    set(MITK_DOCUMENTATION_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Documentation")
    file(GLOB MITK_DOCUMENTATION_EXTENSION_FILES CONFIGURE_DEPENDS "${MITK_DOCUMENTATION_EXTENSION_DIR}/*.cmake")
    foreach(doc_file ${MITK_DOCUMENTATION_EXTENSION_FILES})
      include("${doc_file}")
    endforeach()
  endforeach()

  # Transform list of example paths into space-separated string of quoted paths
  unset(example_paths)
  foreach(example_path ${MITK_DOXYGEN_ADDITIONAL_EXAMPLE_PATHS})
    set(example_paths "${example_paths} \"${example_path}\"")
  endforeach()
  set(MITK_DOXYGEN_ADDITIONAL_EXAMPLE_PATHS "${example_paths}")

  add_subdirectory(Documentation)
endif()

#-----------------------------------------------------------------------------
# Installation
#-----------------------------------------------------------------------------


# set MITK cpack variables
# These are the default variables, which can be overwritten ( see below )
include(mitkSetupCPack)

set(use_default_config ON)

set(ALL_MITK_APPS "")
set(activated_apps_no 0)

foreach(MITK_EXTENSION_DIR ${MITK_DIR_PLUS_EXTENSION_DIRS})
  set(MITK_APPLICATIONS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Applications")
  if(EXISTS "${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
    set(MITK_APPS "")
    include("${MITK_APPLICATIONS_EXTENSION_DIR}/AppList.cmake")
    foreach(mitk_app ${MITK_APPS})
      string(REPLACE "^^" "\\;" target_info ${mitk_app})
      set(target_info_list ${target_info})
      list(GET target_info_list 0 directory_name)
      list(GET target_info_list 1 option_name)
      list(GET target_info_list 2 executable_name)
      list(APPEND ALL_MITK_APPS "${MITK_EXTENSION_DIR}/Applications/${directory_name}^^${option_name}^^${executable_name}")
      if(${option_name} OR MITK_BUILD_ALL_APPS)
        math(EXPR activated_apps_no "${activated_apps_no} + 1")
      endif()
    endforeach()
  endif()
endforeach()

list(LENGTH ALL_MITK_APPS app_count)

if(app_count EQUAL 1 AND (activated_apps_no EQUAL 1 OR MITK_BUILD_ALL_APPS))
  # Corner case if there is only one app in total
  set(use_project_cpack ON)
elseif(activated_apps_no EQUAL 1 AND NOT MITK_BUILD_ALL_APPS)
  # Only one app is enabled (no "build all" flag set)
  set(use_project_cpack ON)
else()
  # Less or more then one app is enabled
  set(use_project_cpack OFF)
endif()

foreach(mitk_app ${ALL_MITK_APPS})
  # extract target_dir and option_name
  string(REPLACE "^^" "\\;" target_info ${mitk_app})
  set(target_info_list ${target_info})
  list(GET target_info_list 0 target_dir)
  list(GET target_info_list 1 option_name)
  list(GET target_info_list 2 executable_name)
  # check if the application is enabled
  if(${option_name} OR MITK_BUILD_ALL_APPS)
    # check whether application specific configuration files will be used
    if(use_project_cpack)
      # use files if they exist
      if(EXISTS "${target_dir}/CPackOptions.cmake")
        include("${target_dir}/CPackOptions.cmake")
      endif()

      if(EXISTS "${target_dir}/CPackConfig.cmake.in")
        set(CPACK_PROJECT_CONFIG_FILE "${target_dir}/CPackConfig.cmake")
        configure_file(${target_dir}/CPackConfig.cmake.in
                       ${CPACK_PROJECT_CONFIG_FILE} @ONLY)
        set(use_default_config OFF)
      endif()
    endif()
  # add link to the list
  list(APPEND CPACK_CREATE_DESKTOP_LINKS "${executable_name}")
  endif()
endforeach()

# if no application specific configuration file was used, use default
if(use_default_config)
  configure_file("${MITK_SOURCE_DIR}/MITKCPackOptions.cmake.in"
                 "${MITK_BINARY_DIR}/MITKCPackOptions.cmake" @ONLY)
  set(CPACK_PROJECT_CONFIG_FILE "${MITK_BINARY_DIR}/MITKCPackOptions.cmake")
endif()

if(APPLE)
  configure_file("${MITK_SOURCE_DIR}/CMake/FixMacOSInstaller.cmake.in"
                 "${MITK_BINARY_DIR}/FixMacOSInstaller.cmake" @ONLY)
  list(APPEND CPACK_PRE_BUILD_SCRIPTS "${MITK_BINARY_DIR}/FixMacOSInstaller.cmake")
endif()

# include CPack model once all variables are set
include(CPack)

#-----------------------------------------------------------------------------
# Last configuration steps
#-----------------------------------------------------------------------------

# ---------------- Export targets -----------------

set(MITK_EXPORTS_FILE "${MITK_BINARY_DIR}/MitkExports.cmake")
file(REMOVE ${MITK_EXPORTS_FILE})

set(targets_to_export)
get_property(module_targets GLOBAL PROPERTY MITK_MODULE_TARGETS)
if(module_targets)
  list(APPEND targets_to_export ${module_targets})
endif()

if(MITK_USE_BLUEBERRY)
  if(MITK_PLUGIN_LIBRARIES)
    list(APPEND targets_to_export ${MITK_PLUGIN_LIBRARIES})
  endif()
endif()

export(TARGETS ${targets_to_export} APPEND
       FILE ${MITK_EXPORTS_FILE})

set(MITK_EXPORTED_TARGET_PROPERTIES )
foreach(target_to_export ${targets_to_export})
  get_target_property(autoload_targets ${target_to_export} MITK_AUTOLOAD_TARGETS)
  if(autoload_targets)
    set(MITK_EXPORTED_TARGET_PROPERTIES "${MITK_EXPORTED_TARGET_PROPERTIES}
set_target_properties(${target_to_export} PROPERTIES MITK_AUTOLOAD_TARGETS \"${autoload_targets}\")")
  endif()
  get_target_property(autoload_dir ${target_to_export} MITK_AUTOLOAD_DIRECTORY)
  if(autoload_dir)
    set(MITK_EXPORTED_TARGET_PROPERTIES "${MITK_EXPORTED_TARGET_PROPERTIES}
set_target_properties(${target_to_export} PROPERTIES MITK_AUTOLOAD_DIRECTORY \"${autoload_dir}\")")
  endif()

endforeach()

# ---------------- External projects -----------------

get_property(MITK_ADDITIONAL_LIBRARY_SEARCH_PATHS_CONFIG GLOBAL PROPERTY MITK_ADDITIONAL_LIBRARY_SEARCH_PATHS)

set(MITK_CONFIG_EXTERNAL_PROJECTS )
#string(REPLACE "^^" ";" _mitk_external_projects ${MITK_EXTERNAL_PROJECTS})

foreach(ep ${MITK_EXTERNAL_PROJECTS})
  get_property(_components GLOBAL PROPERTY MITK_${ep}_COMPONENTS)
  set(MITK_CONFIG_EXTERNAL_PROJECTS "${MITK_CONFIG_EXTERNAL_PROJECTS}
set(MITK_USE_${ep} ${MITK_USE_${ep}})
set(MITK_${ep}_DIR \"${${ep}_DIR}\")
set(MITK_${ep}_COMPONENTS ${_components})
")
endforeach()

foreach(ep ${MITK_EXTERNAL_PROJECTS})
  get_property(_package GLOBAL PROPERTY MITK_${ep}_PACKAGE)
  get_property(_components GLOBAL PROPERTY MITK_${ep}_COMPONENTS)
  if(_components)
      set(_components_arg COMPONENTS \${_components})
  else()
    set(_components_arg)
  endif()

  if(_package)
    set(MITK_CONFIG_EXTERNAL_PROJECTS "${MITK_CONFIG_EXTERNAL_PROJECTS}
if(MITK_USE_${ep})
  set(${ep}_DIR \${MITK_${ep}_DIR})
  if(MITK_${ep}_COMPONENTS)
    mitkMacroFindDependency(${_package} COMPONENTS \${MITK_${ep}_COMPONENTS})
  else()
    mitkMacroFindDependency(${_package})
  endif()
endif()")
  endif()
endforeach()


# ---------------- Tools -----------------

configure_file(${MITK_SOURCE_DIR}/CMake/ToolExtensionITKFactory.cpp.in
               ${MITK_BINARY_DIR}/ToolExtensionITKFactory.cpp.in COPYONLY)
configure_file(${MITK_SOURCE_DIR}/CMake/ToolExtensionITKFactoryLoader.cpp.in
               ${MITK_BINARY_DIR}/ToolExtensionITKFactoryLoader.cpp.in COPYONLY)
configure_file(${MITK_SOURCE_DIR}/CMake/ToolGUIExtensionITKFactory.cpp.in
               ${MITK_BINARY_DIR}/ToolGUIExtensionITKFactory.cpp.in COPYONLY)

# ---------------- Configure files -----------------

configure_file(mitkVersion.h.in ${MITK_BINARY_DIR}/mitkVersion.h)
configure_file(mitkConfig.h.in ${MITK_BINARY_DIR}/mitkConfig.h)

set(IPFUNC_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/Utilities/ipFunc)
set(UTILITIES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/Utilities)

configure_file(mitkConfig.h.in ${MITK_BINARY_DIR}/mitkConfig.h)
configure_file(MITKConfig.cmake.in ${MITK_BINARY_DIR}/MITKConfig.cmake @ONLY)

if(APPLE AND MITK_USE_Python3)
  configure_file(
    "${MITK_SOURCE_DIR}/CMake/PythonInfo.plist.in"
    "${MITK_BINARY_DIR}/python/Info.plist" @ONLY
  )
endif()

write_basic_config_version_file(${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}ConfigVersion.cmake
  VERSION ${MITK_VERSION_STRING} COMPATIBILITY AnyNewerVersion)

#-----------------------------------------------------------------------------
# MITK Applications
#-----------------------------------------------------------------------------

# This must come after MITKConfig.h was generated, since applications
# might do a find_package(MITK REQUIRED).
add_subdirectory(Applications)

if(MSVC AND TARGET MitkWorkbench)
  set_directory_properties(PROPERTIES VS_STARTUP_PROJECT MitkWorkbench)
endif()

foreach(MITK_EXTENSION_DIR ${MITK_ABSOLUTE_EXTENSION_DIRS})
  set(MITK_APPLICATIONS_EXTENSION_DIR "${MITK_EXTENSION_DIR}/Applications")
  if(EXISTS "${MITK_APPLICATIONS_EXTENSION_DIR}/CMakeLists.txt")
    add_subdirectory("${MITK_APPLICATIONS_EXTENSION_DIR}" "Applications")
  endif()
endforeach()

#-----------------------------------------------------------------------------
# MITK Examples
#-----------------------------------------------------------------------------

if(MITK_BUILD_EXAMPLES)
  # This must come after MITKConfig.h was generated, since applications
  # might do a find_package(MITK REQUIRED).
  add_subdirectory(Examples)
endif()

# Final installation rules: resolve runtime dependencies and deploy Qt.
# Must come after all targets have been created (Modules, Plugins, Applications, Examples).
include(mitkInstallRules)

#-----------------------------------------------------------------------------
# Print configuration summary
#-----------------------------------------------------------------------------

message("\n\n")
feature_summary(
  DESCRIPTION "------- FEATURE SUMMARY FOR ${PROJECT_NAME} -------"
  WHAT ALL
)
