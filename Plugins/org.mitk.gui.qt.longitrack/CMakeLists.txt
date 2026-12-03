project(org_mitk_gui_qt_longitrack)

mitk_create_plugin(
  EXPORT_DIRECTIVE LONGITRACK_EXPORT
  EXPORTED_INCLUDE_SUFFIXES src
  MODULE_DEPENDS MitkLongiTrack MitkPythonInstallerUI MitkQtWidgets MitkQtWidgetsExt
)
