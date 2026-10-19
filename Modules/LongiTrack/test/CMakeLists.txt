MITK_CREATE_MODULE_TESTS()

# The tracking editor's declared layout is read from the plugin's source
# tree, so it is checked against the generated one even when the plugin is
# not built.
mitkAddCustomModuleTest(mitkLongiTrackDisplayTest mitkLongiTrackDisplayTest
  -platform minimal
  ${MITK_SOURCE_DIR}/Plugins/org.mitk.gui.qt.longitrack/resources
)

mitkAddCustomModuleTest(mitkLongiTrackPointSetInteractionTest mitkLongiTrackPointSetInteractionTest
  -platform minimal
)
