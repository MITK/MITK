# CppMicroServices resource and module init helpers
include(usFunctionCheckCompilerFlags)
include(usFunctionCheckResourceLinking)
include(usFunctionGenerateModuleInit)
include(usFunctionAddResources)
include(usFunctionEmbedResources)
include(usFunctionGetResourceSource)

usFunctionCheckResourceLinking()

# A module loads every library that it finds in its auto-load directory,
# whether the current configuration builds that library or not. The library
# of an auto-load module that was switched off or removed since the last
# configuration would still be loaded, against binaries it does not match
# anymore. The cache remembers the auto-load libraries of this build tree, so
# that exactly its own leftovers are removed.
function(_mitk_remove_stale_autoload_libraries)
  get_property(_libraries GLOBAL PROPERTY MITK_AUTOLOAD_LIBRARIES)

  foreach(_library IN LISTS MITK_AUTOLOAD_LIBRARIES_OF_LAST_CONFIGURATION)
    if(NOT _library IN_LIST _libraries)
      # Covers the configuration subdirectories of multi-config generators
      # and the files that accompany a library, like program databases and
      # versioned names.
      file(GLOB_RECURSE _files "${_library}.*")
      if(_files)
        message(STATUS "Removing auto-load module that is not part of the build anymore: ${_files}")
        file(REMOVE ${_files})
      endif()
    endif()
  endforeach()

  set(MITK_AUTOLOAD_LIBRARIES_OF_LAST_CONFIGURATION "${_libraries}" CACHE INTERNAL
      "Auto-load libraries of this build tree, each as its path without the extension")
endfunction()

function(_mitk_schedule_removal_of_stale_autoload_libraries)
  get_property(_is_scheduled GLOBAL PROPERTY MITK_AUTOLOAD_LIBRARIES_CHECK_IS_SCHEDULED)
  if(_is_scheduled)
    return()
  endif()
  set_property(GLOBAL PROPERTY MITK_AUTOLOAD_LIBRARIES_CHECK_IS_SCHEDULED TRUE)

  # Modules register their auto-load libraries while they are configured, so
  # the comparison has to wait for the very end.
  cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}"
    CALL _mitk_remove_stale_autoload_libraries)
endfunction()

##################################################################
#
# mitk_create_module
#
#! Creates a module for the automatic module dependency system within MITK.
#!
#! Example:
#!
#! \code
#! mitk_create_module(
#!     DEPENDS PUBLIC MitkCore
#!     PACKAGE_DEPENDS
#!       PRIVATE Qt6|Xml+Network
#!       PUBLIC  ITK|Watersheds
#! \endcode
#!
#! The <moduleName> parameter specifies the name of the module which is used
#! to create a logical target name. The parameter is optional in case the
#! MITK_MODULE_NAME_DEFAULTS_TO_DIRECTORY_NAME variable evaluates to TRUE. The
#! module name will then be derived from the directory name in which this
#! function is called.
#!
#! If set, the following variables will be used to validate the module name:
#!
#!   MITK_MODULE_NAME_REGEX_MATCH The module name must match this regular expression.
#!   MITK_MODULE_NAME_REGEX_NOT_MATCH The module name must not match this regular expression.
#!
#! If the MITK_MODULE_NAME_PREFIX variable is set, the module name will be prefixed
#! with its contents.
#!
#! A modules source files are specified in a separate CMake file usually
#! called files.cmake, located in the module root directory. The
#! mitk_create_module() macro evaluates the following CMake variables
#! from the files.cmake file:
#!
#! - CPP_FILES A list of .cpp files
#! - H_FILES A list of .h files without a corresponding .cpp file
#! - RESOURCE_FILES A list of files (resources) which are embedded into the module
#! - UI_FILES A list of .ui Qt UI files
#! - QRC_FILES A list of .qrc Qt resource files
#!
#! List of variables available after the function is called:
#! - MODULE_NAME
#! - MODULE_TARGET
#! - MODULE_IS_ENABLED
#!
#! \sa mitk_create_executable
#!
#! Parameters (all optional):
#!
#! \param <moduleName> The module name (also used as target name)
#! \param FILES_CMAKE File name of a CMake file setting source list variables
#!        (defaults to files.cmake)
#! \param VERSION Module version number, e.g. "1.2.0"
#! \param AUTOLOAD_WITH A module target name identifying the module which will
#!        trigger the automatic loading of this module
#! \param DESCRIPTION A description for this module
#!
#! Multi-value Parameters (all optional):
#!

#! \param INCLUDE_DIRS Include directories for this module:
#!        \verbatim
#! [[PUBLIC|PRIVATE|INTERFACE] <dir1>...]...
#! \endverbatim
#!        The default scope for include directories is PUBLIC.
#! \param DEPENDS List of module dependencies:
#!        \verbatim
#! [[PUBLIC|PRIVATE|INTERFACE] <module1>...]...
#! \endverbatim
#!        The default scope for module dependencies is PUBLIC.
#! \param PACKAGE_DEPENDS List of public packages dependencies (e.g. Qt, VTK, etc.).
#!        Package dependencies have the following syntax:
#!        \verbatim
#! [PUBLIC|PRIVATE|INTERFACE] PACKAGE[|COMPONENT1[+COMPONENT2]...]
#! \endverbatim
#!        The default scope for package dependencies is PRIVATE.
#! \param ADDITIONAL_LIBS List of additional private libraries linked to this module.
#!        The folder containing the library will be added to the global list of library search paths.
#! \param CPP_FILES List of source files for this module. If the list is non-empty,
#!        the module does not need to provide a files.cmake file or FILES_CMAKE argument.
#! \param H_FILES List of public header files for this module. It is recommended to use
#!        a files.cmake file instead.
#!
#! Options (optional)
#!
#! \param FORCE_STATIC Force building this module as a static library
#! \param GCC_DEFAULT_VISIBILITY Do not use gcc visibility flags - all
#!        symbols will be exported
#! \param NO_INIT Do not create CppMicroServices initialization code
#! \param NO_FEATURE_INFO Do not create a feature info by calling add_feature_info()
#! \param WARNINGS_NO_ERRORS Do not treat compiler warnings as errors
#
##################################################################
function(mitk_create_module)

  set(_macro_params
      VERSION                # module version number, e.g. "1.2.0"
      AUTOLOAD_WITH          # a module target name identifying the module which will trigger the
                             # automatic loading of this module
      FILES_CMAKE            # file name of a CMake file setting source list variables
                             # (defaults to files.cmake)
      DESCRIPTION            # a description for this module
     )

  set(_macro_multiparams
      INCLUDE_DIRS           # include directories: [PUBLIC|PRIVATE|INTERFACE] <list>
      PCH                    # list of header files for precompiled header
      DEPENDS                # list of modules this module depends on: [PUBLIC|PRIVATE|INTERFACE] <list>
      PACKAGE_DEPENDS        # list of "packages this module depends on (e.g. Qt, VTK, etc.): [PUBLIC|PRIVATE|INTERFACE] <package-list>
      TARGET_DEPENDS         # list of CMake targets this module should depend on: [PUBLIC|PRIVATE|INTERFACE] <list>
      ADDITIONAL_LIBS        # list of addidtional private libraries linked to this module.
      CPP_FILES              # list of cpp files
      H_FILES                # list of header files: [PUBLIC|PRIVATE] <list>
      AUTOMOC_FORCE_INCLUDES # headers to force-include in moc output via -b (for Q_DECLARE_METATYPE ordering)
     )

  set(_macro_options
      FORCE_STATIC           # force building this module as a static library
      GCC_DEFAULT_VISIBILITY # do not use gcc visibility flags - all symbols will be exported
      NO_DEFAULT_INCLUDE_DIRS # do not add default include directories like "include" or "."
      NO_INIT                # do not create CppMicroServices initialization code
      NO_FEATURE_INFO        # do not create a feature info by calling add_feature_info()
      WARNINGS_NO_ERRORS     # do not treat compiler warnings as errors
      EXECUTABLE             # create an executable; do not use directly, use mitk_create_executable() instead
      AUTOMOC                # enable Qt AUTOMOC/AUTOUIC/AUTORCC even without UI or QRC files
      C_MODULE               # compile all source files as C sources
      CXX_MODULE             # compile all source files as C++ sources
     )

  cmake_parse_arguments(MODULE "${_macro_options}" "${_macro_params}" "${_macro_multiparams}" ${ARGN})

  # Not only for auto-load modules: the last one of them may just have been
  # switched off.
  _mitk_schedule_removal_of_stale_autoload_libraries()

  set(MODULE_NAME ${MODULE_UNPARSED_ARGUMENTS})

  # -----------------------------------------------------------------
  # Sanity checks

  if(NOT MODULE_NAME)
    if(MITK_MODULE_NAME_DEFAULTS_TO_DIRECTORY_NAME)
      get_filename_component(MODULE_NAME ${CMAKE_CURRENT_SOURCE_DIR} NAME)
    else()
      message(SEND_ERROR "The module name must not be empty")
    endif()
  endif()

  set(_module_type module)
  set(_Module_type Module)
  if(MODULE_EXECUTABLE)
    set(_module_type executable)
    set(_Module_type Executable)
  endif()

  if(MITK_MODULE_NAME_REGEX_MATCH)
    if(NOT ${MODULE_NAME} MATCHES ${MITK_MODULE_NAME_REGEX_MATCH})
      message(SEND_ERROR "The ${_module_type} name \"${MODULE_NAME}\" does not match the regular expression \"${MITK_MODULE_NAME_REGEX_MATCH}\".")
    endif()
  endif()
  if(MITK_MODULE_NAME_REGEX_NOT_MATCH)
    if(${MODULE_NAME} MATCHES ${MITK_MODULE_NAME_REGEX_NOT_MATCH})
      message(SEND_ERROR "The ${_module_type} name \"${MODULE_NAME}\" must not match the regular expression \"${MITK_MODULE_NAME_REGEX_NOT_MATCH}\".")
    endif()
  endif()

  if(MITK_MODULE_NAME_PREFIX AND NOT MODULE_NAME MATCHES "^${MITK_MODULE_NAME_PREFIX}.*$")
    set(MODULE_NAME "${MITK_MODULE_NAME_PREFIX}${MODULE_NAME}")
  endif()

  if(NOT MODULE_FILES_CMAKE)
    set(MODULE_FILES_CMAKE files.cmake)
  endif()
  if(NOT IS_ABSOLUTE ${MODULE_FILES_CMAKE})
    set(MODULE_FILES_CMAKE ${CMAKE_CURRENT_SOURCE_DIR}/${MODULE_FILES_CMAKE})
  endif()

  # -----------------------------------------------------------------
  # Check if module should be build

  set(MODULE_TARGET ${MODULE_NAME})

  # assume worst case
  set(MODULE_IS_ENABLED 0)
  # first we check if we have an explicit module build list
  if(MITK_MODULES_TO_BUILD)
    list(FIND MITK_MODULES_TO_BUILD ${MODULE_NAME} _MOD_INDEX)
    if(_MOD_INDEX EQUAL -1)
      set(MODULE_IS_EXCLUDED 1)
    endif()
  endif()

  if(NOT MODULE_IS_EXCLUDED)
    # first of all we check for the dependencies
    _mitk_parse_package_args(${MODULE_PACKAGE_DEPENDS})
    mitk_check_module_dependencies(MODULES ${MODULE_DEPENDS}
                                   PACKAGES ${PACKAGE_NAMES}
                                   MISSING_DEPENDENCIES_VAR _MISSING_DEP
                                   PACKAGE_DEPENDENCIES_VAR PACKAGE_NAMES)

    if(_MISSING_DEP)
      if(MODULE_NO_FEATURE_INFO)
        message("${_Module_type} ${MODULE_NAME} won't be built, missing dependency: ${_MISSING_DEP}")
      endif()
      set(MODULE_IS_ENABLED 0)
    else()
      foreach(dep ${MODULE_DEPENDS})
          if(TARGET ${dep})
            get_target_property(AUTLOAD_DEP ${dep} MITK_AUTOLOAD_DIRECTORY)
            if (AUTLOAD_DEP)
              message(SEND_ERROR "Module \"${MODULE_NAME}\" has an invalid dependency on autoload module \"${dep}\". Check MITK_CREATE_MODULE usage for \"${MODULE_NAME}\".")
            endif()
          endif()
      endforeach(dep)

      set(MODULE_IS_ENABLED 1)
      # now check for every package if it is enabled. This overlaps a bit with
      # MITK_CHECK_MODULE ...
      foreach(_package ${PACKAGE_NAMES})
        if((DEFINED MITK_USE_${_package}) AND NOT (MITK_USE_${_package}))
          message("${_Module_type} ${MODULE_NAME} won't be built. Turn on MITK_USE_${_package} if you want to use it.")
          set(MODULE_IS_ENABLED 0)
          break()
        endif()
      endforeach()
    endif()
  endif()

  # -----------------------------------------------------------------
  # Start creating the module

  if(MODULE_IS_ENABLED)

    # clear variables defined in files.cmake
    set(RESOURCE_FILES )
    set(CPP_FILES )
    set(H_FILES )
    set(UI_FILES )
    set(QRC_FILES )

    # check and set-up auto-loading
    if(MODULE_AUTOLOAD_WITH)
      if(NOT TARGET "${MODULE_AUTOLOAD_WITH}")
        message(SEND_ERROR "The module target \"${MODULE_AUTOLOAD_WITH}\" specified as the auto-loading module for \"${MODULE_NAME}\" does not exist")
      endif()
    endif()
    set(_module_autoload_meta_target "${CMAKE_PROJECT_NAME}-autoload")
    # create a meta-target if it does not already exist
    if(NOT TARGET ${_module_autoload_meta_target})
      add_custom_target(${_module_autoload_meta_target})
      set_property(TARGET ${_module_autoload_meta_target} PROPERTY FOLDER "${MITK_ROOT_FOLDER}/Modules/Autoload")
    endif()

    if(MITK_GENERATE_MODULE_DOT)
      message("MODULEDOTNAME ${MODULE_NAME}")
      foreach(dep ${MODULE_DEPENDS})
        message("MODULEDOT \"${MODULE_NAME}\" -> \"${dep}\" ; ")
      endforeach(dep)
    endif(MITK_GENERATE_MODULE_DOT)

    if (EXISTS ${MODULE_FILES_CMAKE})
      include(${MODULE_FILES_CMAKE})
    endif()

    if(MODULE_CPP_FILES)
      list(APPEND CPP_FILES ${MODULE_CPP_FILES})
    endif()

    macro(_prepend_if_exists _list _prefix)
      set(_tmp)
      foreach(_f IN LISTS ${_list})
        if(_f MATCHES "^${_prefix}/")
          list(APPEND _tmp "${_f}")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_prefix}/${_f}")
          list(APPEND _tmp "${_prefix}/${_f}")
        else()
          list(APPEND _tmp "${_f}")
        endif()
      endforeach()
      set(${_list} "${_tmp}")
    endmacro()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/include")
      _prepend_if_exists(H_FILES "include")
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src")
      _prepend_if_exists(CPP_FILES "src")
      _prepend_if_exists(UI_FILES  "src")
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resource")
      _prepend_if_exists(QRC_FILES "resource")
    endif()

    if(CPP_FILES OR RESOURCE_FILES OR UI_FILES OR QRC_FILES)
      set(MODULE_HEADERS_ONLY 0)
      if(MODULE_C_MODULE)
        set_source_files_properties(${CPP_FILES} PROPERTIES LANGUAGE C)
      elseif(MODULE_CXX_MODULE)
        set_source_files_properties(${CPP_FILES} PROPERTIES LANGUAGE CXX)
      endif()
    else()
      set(MODULE_HEADERS_ONLY 1)
      if(MODULE_AUTOLOAD_WITH)
        message(SEND_ERROR "A headers only module cannot be auto-loaded")
      endif()
    endif()

    set(module_c_flags )
    set(module_c_flags_debug )
    set(module_c_flags_release )
    set(module_cxx_flags )
    set(module_cxx_flags_debug )
    set(module_cxx_flags_release )

    if(MODULE_GCC_DEFAULT_VISIBILITY OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      # We only support hidden visibility for gcc for now. Clang still has troubles with
      # correctly marking template declarations and explicit template instantiations as exported.
      set(CMAKE_CXX_VISIBILITY_PRESET default)
      set(CMAKE_VISIBILITY_INLINES_HIDDEN 0)
    else()
      set(CMAKE_CXX_VISIBILITY_PRESET hidden)
      set(CMAKE_VISIBILITY_INLINES_HIDDEN 1)
    endif()

    if(NOT MODULE_WARNINGS_NO_ERRORS)
      if(MSVC_VERSION)
        mitkFunctionCheckCAndCXXCompilerFlags("/WX" module_c_flags module_cxx_flags)
	# this would turn on unused parameter warnings, but unfortunately MSVC cannot
	# distinguish yet between internal and external headers so this would be triggered
	# a lot by external code. There is support for it on the way so this line could be
	# reactivated after https://gitlab.kitware.com/cmake/cmake/issues/17904 has been fixed.
        # mitkFunctionCheckCAndCXXCompilerFlags("/w34100" module_c_flags module_cxx_flags)
      else()
        mitkFunctionCheckCAndCXXCompilerFlags(-Werror module_c_flags module_cxx_flags)

        # We use -Wno-error=* instead of -Wno-* so the compiler rejects unknown
        # flag names: older Clang and all GCC versions silently accept unknown
        # -Wno-* flags, which makes typos invisible until an actual warning of
        # that name would have fired. -Wno-error=* is properly rejected and
        # demotes the warning from error without hiding it.

        mitkFunctionCheckCAndCXXCompilerFlags("-Wno-error=unknown-warning" module_c_flags module_cxx_flags)
      endif()
    endif()

    if(MODULE_FORCE_STATIC)
      set(_STATIC STATIC)
    else()
      set(_STATIC )
    endif(MODULE_FORCE_STATIC)

    if(NOT MODULE_HEADERS_ONLY)
      if(NOT MODULE_NO_INIT)
        usFunctionGenerateModuleInit(CPP_FILES)
      endif()

      set(binary_res_files )
      set(source_res_files )
      if(RESOURCE_FILES)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resource")
          set(res_dir resource)
        else()
          message(SEND_ERROR "Resources specified but ${CMAKE_CURRENT_SOURCE_DIR}/resource directory not found.")
        endif()
        foreach(res_file ${RESOURCE_FILES})
          if(EXISTS ${CMAKE_CURRENT_BINARY_DIR}/${res_dir}/${res_file})
            list(APPEND binary_res_files "${res_file}")
          else()
            list(APPEND source_res_files "${res_file}")
          endif()
        endforeach()

        # Add a source level dependencies on resource files
        usFunctionGetResourceSource(TARGET ${MODULE_TARGET} OUT CPP_FILES)
      endif()
    endif()

    mitkFunctionOrganizeSources(
      SOURCE ${CPP_FILES}
      HEADER ${H_FILES}
      UI ${UI_FILES}
      QRC ${QRC_FILES}
      )

    set(coverage_sources
        ${CPP_FILES} ${H_FILES} ${GLOBBED__H_FILES} ${CORRESPONDING__H_FILES}
        ${CORRESPONDING__TPP_FILES} ${TOOL_CPPS} ${TOOL_GUI_CPPS})

    # ---------------------------------------------------------------
    # Create the actual module target

    if(MODULE_HEADERS_ONLY)
      add_library(${MODULE_TARGET} INTERFACE)
      # INTERFACE_LIBRARY targets may only have whitelisted properties. The property "FOLDER" is not allowed.
      # set_property(TARGET ${MODULE_TARGET} PROPERTY FOLDER "${MITK_ROOT_FOLDER}/Modules")
    else()
      if(MODULE_EXECUTABLE)
        if(MITK_SHOW_CONSOLE_WINDOW OR CMDAPP_NAME) # CMDAPP_NAME is set by mitkFunctionCreateCommandLineApp()
          set(_SHOW_CONSOLE_OPTION "")
        else()
          set(_SHOW_CONSOLE_OPTION WIN32)
        endif()
        add_executable(${MODULE_TARGET} ${_SHOW_CONSOLE_OPTION}
                       ${MODULE_CPP_FILES} ${coverage_sources} ${CPP_FILES_GENERATED}
                       ${UI_FILES} ${QRC_FILES} ${WINDOWS_ICON_RESOURCE_FILE})
        if(WIN32)
          mitk_add_manifest(${MODULE_TARGET})
        endif()
        set_property(TARGET ${MODULE_TARGET} PROPERTY FOLDER "${MITK_ROOT_FOLDER}/Modules/Executables")
        set(_us_module_name main)
      else()
        add_library(${MODULE_TARGET} ${_STATIC}
                    ${coverage_sources} ${CPP_FILES_GENERATED}
                    ${UI_FILES} ${QRC_FILES})
        set_property(TARGET ${MODULE_TARGET} PROPERTY FOLDER "${MITK_ROOT_FOLDER}/Modules")
        set(_us_module_name ${MODULE_TARGET})
      endif()

      if(TARGET MitkCompilerFlags)
        target_link_libraries(${MODULE_TARGET} PRIVATE MitkCompilerFlags)
      endif()


      # Apply properties to the module target.
      target_compile_definitions(${MODULE_TARGET} PRIVATE US_MODULE_NAME=${_us_module_name})
      if(MODULE_C_MODULE)
        if(module_c_flags)
          string(REPLACE " " ";" module_c_flags "${module_c_flags}")
          target_compile_options(${MODULE_TARGET} PRIVATE ${module_c_flags})
        endif()
        if(module_c_flags_debug)
          string(REPLACE " " ";" module_c_flags_debug "${module_c_flags_debug}")
          target_compile_options(${MODULE_TARGET} PRIVATE $<$<CONFIG:Debug>:${module_c_flags_debug}>)
        endif()
        if(module_c_flags_release)
          string(REPLACE " " ";" module_c_flags_release "${module_c_flags_release}")
          target_compile_options(${MODULE_TARGET} PRIVATE $<$<CONFIG:Release>:${module_c_flags_release}>)
        endif()
      else()
        if(module_cxx_flags)
          string(REPLACE " " ";" module_cxx_flags "${module_cxx_flags}")
          target_compile_options(${MODULE_TARGET} PRIVATE ${module_cxx_flags})
        endif()
        if(module_cxx_flags_debug)
          string(REPLACE " " ";" module_cxx_flags_debug "${module_cxx_flags_debug}")
          target_compile_options(${MODULE_TARGET} PRIVATE $<$<CONFIG:Debug>:${module_cxx_flags_debug}>)
        endif()
        if(module_cxx_flags_release)
          string(REPLACE " " ";" module_cxx_flags_release "${module_cxx_flags_release}")
          target_compile_options(${MODULE_TARGET} PRIVATE $<$<CONFIG:Release>:${module_cxx_flags_release}>)
        endif()
      endif()

      set_property(TARGET ${MODULE_TARGET} PROPERTY US_MODULE_NAME ${_us_module_name})

      # Add additional library search directories to a global property which
      # can be evaluated by other CMake macros, e.g. our install scripts.
      if(MODULE_ADDITIONAL_LIBS)
        target_link_libraries(${MODULE_TARGET} PRIVATE ${MODULE_ADDITIONAL_LIBS})
        get_property(_mitk_additional_library_search_paths GLOBAL PROPERTY MITK_ADDITIONAL_LIBRARY_SEARCH_PATHS)
        foreach(_lib_filepath ${MODULE_ADDITIONAL_LIBS})
          get_filename_component(_search_path "${_lib_filepath}" PATH)
          if(_search_path)
            list(APPEND _mitk_additional_library_search_paths "${_search_path}")
          endif()
        endforeach()
        if(_mitk_additional_library_search_paths)
          list(REMOVE_DUPLICATES _mitk_additional_library_search_paths)
          set_property(GLOBAL PROPERTY MITK_ADDITIONAL_LIBRARY_SEARCH_PATHS ${_mitk_additional_library_search_paths})
        endif()
      endif()

      # add the target name to a global property which is used in the top-level
      # CMakeLists.txt file to export the target
      set_property(GLOBAL APPEND PROPERTY MITK_MODULE_TARGETS ${MODULE_TARGET})
      if(MODULE_AUTOLOAD_WITH)
        # for auto-loaded modules, adapt the output directory
        add_dependencies(${_module_autoload_meta_target} ${MODULE_TARGET})
        if(WIN32)
          set(_module_output_prop RUNTIME_OUTPUT_DIRECTORY)
        else()
          set(_module_output_prop LIBRARY_OUTPUT_DIRECTORY)
        endif()
        set(_module_output_dir ${CMAKE_${_module_output_prop}}/${MODULE_AUTOLOAD_WITH})
        get_target_property(_module_is_imported ${MODULE_AUTOLOAD_WITH} IMPORTED)
        if(NOT _module_is_imported)
          # if the auto-loading module is not imported, get its location
          # and put the auto-load module relative to it.
          get_target_property(_module_output_dir ${MODULE_AUTOLOAD_WITH} ${_module_output_prop})
          set_target_properties(${MODULE_TARGET} PROPERTIES
                                ${_module_output_prop} ${_module_output_dir}/${MODULE_AUTOLOAD_WITH})
        else()
          set_target_properties(${MODULE_TARGET} PROPERTIES
                                ${_module_output_prop} ${CMAKE_${_module_output_prop}}/${MODULE_AUTOLOAD_WITH})
        endif()
        set_target_properties(${MODULE_TARGET} PROPERTIES
                              MITK_AUTOLOAD_DIRECTORY ${MODULE_AUTOLOAD_WITH})

        get_target_property(_module_output_dir ${MODULE_TARGET} ${_module_output_prop})
        get_target_property(_module_output_name ${MODULE_TARGET} OUTPUT_NAME)
        if(NOT _module_output_name)
          set(_module_output_name ${MODULE_TARGET})
        endif()
        set_property(GLOBAL APPEND PROPERTY MITK_AUTOLOAD_LIBRARIES
          "${_module_output_dir}/${CMAKE_SHARED_LIBRARY_PREFIX}${_module_output_name}")

        # add the auto-load module name as a property
        set_property(TARGET ${MODULE_AUTOLOAD_WITH} APPEND PROPERTY MITK_AUTOLOAD_TARGETS ${MODULE_TARGET})
      endif()

      if(binary_res_files)
        usFunctionAddResources(TARGET ${MODULE_TARGET}
                               WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${res_dir}
                               FILES ${binary_res_files})
      endif()
      if(source_res_files)
        usFunctionAddResources(TARGET ${MODULE_TARGET}
                               WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/${res_dir}
                               FILES ${source_res_files})
      endif()
      if(binary_res_files OR source_res_files)
        usFunctionEmbedResources(TARGET ${MODULE_TARGET})
      endif()

      # Install shared library modules into the package and register them
      # with the runtime dependency set(s) for transitive dependency resolution.
      # Executables are handled by mitk_create_executable() / BB app function.
      # MITK_INSTALL_BINDIR and MITK_RUNTIME_DEPENDENCY_SETS are parallel
      # lists (one entry per bundle on macOS, single entry on Windows/Linux).
      if(NOT MODULE_EXECUTABLE AND NOT MODULE_FORCE_STATIC)
        foreach(_bindir _depset IN ZIP_LISTS MITK_INSTALL_BINDIR MITK_RUNTIME_DEPENDENCY_SETS)
          if(MODULE_AUTOLOAD_WITH)
            install(TARGETS ${MODULE_TARGET}
              RUNTIME_DEPENDENCY_SET ${_depset}
              RUNTIME DESTINATION ${_bindir}/${MODULE_AUTOLOAD_WITH}
              LIBRARY DESTINATION ${_bindir}/${MODULE_AUTOLOAD_WITH})
          else()
            install(TARGETS ${MODULE_TARGET}
              RUNTIME_DEPENDENCY_SET ${_depset}
              RUNTIME DESTINATION ${_bindir}
              LIBRARY DESTINATION ${_bindir})
          endif()
        endforeach()

        if(MODULE_AUTOLOAD_WITH)
          if(LINUX)
            set_target_properties(${MODULE_TARGET} PROPERTIES INSTALL_RPATH "$ORIGIN/..")
          elseif(APPLE)
            set_target_properties(${MODULE_TARGET} PROPERTIES INSTALL_RPATH "@loader_path/..")
          endif()
        endif()
      endif()

      # create export macros
      if (NOT MODULE_EXECUTABLE)
        generate_export_header(${MODULE_NAME}
          EXPORT_FILE_NAME ${MODULE_NAME}Exports.h
        )
      endif()

      target_include_directories(${MODULE_TARGET} PUBLIC ${CMAKE_CURRENT_BINARY_DIR})

    endif()

    # ---------------------------------------------------------------
    # Properties for both header-only and compiled modules

    if(MODULE_HEADERS_ONLY)
      set(_module_property_type INTERFACE)
    else()
      set(_module_property_type PUBLIC)
    endif()

    if(MITK_PCH AND MODULE_PCH)
      list(TRANSFORM MODULE_PCH PREPEND "<")
      list(TRANSFORM MODULE_PCH APPEND ">")
      target_precompile_headers(${MODULE_TARGET} PRIVATE ${MODULE_PCH})
    endif()

    if(MODULE_TARGET_DEPENDS)
      target_link_libraries(${MODULE_TARGET} ${MODULE_TARGET_DEPENDS})
    endif()

    set(DEPENDS "${MODULE_DEPENDS}")
    if(NOT MODULE_NO_INIT AND NOT MODULE_HEADERS_ONLY)
      # Add a CppMicroServices dependency implicitly, since it is
      # needed for the generated "module initialization" code.
      set(DEPENDS "MitkCppMicroServices;${DEPENDS}")
    endif()
    if(DEPENDS OR MODULE_PACKAGE_DEPENDS)
      mitk_use_modules(TARGET ${MODULE_TARGET}
                       MODULES ${DEPENDS}
                       PACKAGES ${MODULE_PACKAGE_DEPENDS}
                      )
    endif()

    if(MITK_USE_Qt6 AND (MODULE_AUTOMOC OR UI_FILES OR QRC_FILES))
      set_target_properties(${MODULE_TARGET} PROPERTIES
        AUTOMOC ON
        AUTOUIC ON
        AUTORCC ON
        AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/src")

      if(MODULE_AUTOMOC_FORCE_INCLUDES)
        set(_automoc_options "")
        foreach(_header ${MODULE_AUTOMOC_FORCE_INCLUDES})
          list(APPEND _automoc_options "-b" "${_header}")
        endforeach()
        set_target_properties(${MODULE_TARGET} PROPERTIES
          AUTOMOC_MOC_OPTIONS "${_automoc_options}")
      endif()
    endif()

    # add include directories
    if(NOT MODULE_NO_DEFAULT_INCLUDE_DIRS)
      if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_include_directories(${MODULE_TARGET} ${_module_property_type} include)
      else()
        target_include_directories(${MODULE_TARGET} ${_module_property_type} .)
      endif()
      if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_include_directories(${MODULE_TARGET} PRIVATE src)
      endif()
    endif()
    target_include_directories(${MODULE_TARGET} ${_module_property_type} ${MODULE_INCLUDE_DIRS})

  endif()

  # -----------------------------------------------------------------
  # Record missing dependency information

  if(_MISSING_DEP)
    if(MODULE_DESCRIPTION)
      set(MODULE_DESCRIPTION "${MODULE_DESCRIPTION} (missing dependencies: ${_MISSING_DEP})")
    else()
      set(MODULE_DESCRIPTION "(missing dependencies: ${_MISSING_DEP})")
    endif()
  endif()
  if(NOT MODULE_NO_FEATURE_INFO)
    add_feature_info(${MODULE_NAME} MODULE_IS_ENABLED "${MODULE_DESCRIPTION}")
  endif()

  set(MODULE_NAME ${MODULE_NAME} PARENT_SCOPE)
  set(MODULE_TARGET ${MODULE_TARGET} PARENT_SCOPE)
  set(MODULE_IS_ENABLED ${MODULE_IS_ENABLED} PARENT_SCOPE)

endfunction()
