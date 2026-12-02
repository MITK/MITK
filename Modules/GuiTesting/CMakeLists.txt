option(MITK_GUI_TESTING "Build the GUI testing module. Its REST routes operate every control of the application like a user, file dialogs included, and so bypass the file access restrictions of the REST API. Not for releases." OFF)

if(MITK_GUI_TESTING)
  # Release tests with installers built for GUI testing check the crash
  # reporting, which needs a way to crash on purpose.
  if(MITK_USE_BLUEBERRY AND NOT MITK_BUILD_org.mitk.gui.qt.crashtest)
    set(MITK_BUILD_org.mitk.gui.qt.crashtest ON CACHE BOOL "Build the org.mitk.gui.qt.crashtest Plugin." FORCE)
    set(MITK_GUI_TESTING_BUILDS_CRASHTEST ON CACHE INTERNAL "")
  endif()

  # Qt warns that private headers tie the module to the very Qt build it was
  # compiled with. That holds for a module that is built along with the
  # application under test anyway.
  set(QT_NO_PRIVATE_MODULE_WARNING ON)

  mitk_create_module(
    DEPENDS
      PUBLIC MitkRESTAPI MitkQtWidgets
    PACKAGE_DEPENDS
      PUBLIC Qt6|Widgets nlohmann_json
      PRIVATE Qt6|Test+GuiPrivate #[[ Input is handed to Qt where the window
                                     system hands it over. Qt offers that to
                                     tests only. ]]
  )

  add_subdirectory(autoload/GuiTestingAutoload)

  if(TARGET ${MODULE_TARGET})
    if(BUILD_TESTING)
      add_subdirectory(test)
    endif()
  endif()
elseif(MITK_GUI_TESTING_BUILDS_CRASHTEST)
  # Builds without GUI testing are not to crash on purpose.
  set(MITK_BUILD_org.mitk.gui.qt.crashtest OFF CACHE BOOL "Build the org.mitk.gui.qt.crashtest Plugin." FORCE)
  unset(MITK_GUI_TESTING_BUILDS_CRASHTEST CACHE)
endif()
