mitk_create_module(GuiTestingAutoload
  DEPENDS MitkGuiTesting
  AUTOLOAD_WITH MitkQtWidgets #[[ Like the REST server: in applications with
                                  a GUI, not in command-line apps. ]]
)
