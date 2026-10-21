project(org_mitk_matchpoint_core_helper)

set(MODULE_DEPENDS
  MitkQtWidgets
  MitkQtWidgetsExt
  MitkMatchPointRegistration
  MitkMatchPointRegistrationUI
)

if(TARGET MitkRESTAPI)
  list(APPEND MODULE_DEPENDS MitkRESTAPI)
  set(MITK_HAS_RESTAPI 1)
else()
  set(MITK_HAS_RESTAPI 0)
endif()

configure_file(
  mitkMatchPointCoreHelperPluginConfig.h.in
  mitkMatchPointCoreHelperPluginConfig.h
)

mitk_create_plugin(
  EXPORT_DIRECTIVE MITK_MATCHPOINT_CORE_HELPER_EXPORT
  EXPORTED_INCLUDE_SUFFIXES src
  MODULE_DEPENDS ${MODULE_DEPENDS}
  PACKAGE_DEPENDS Qt6|UiTools nlohmann_json
)
