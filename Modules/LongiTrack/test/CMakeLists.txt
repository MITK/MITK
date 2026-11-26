MITK_CREATE_MODULE_TESTS()

# The worker-backed backend runs against a stand-in for the client, and the
# real client against the fake-compute backend, both read from the source
# tree.
if(TARGET ${TESTDRIVER})
  target_compile_definitions(${TESTDRIVER} PRIVATE
    MITK_LONGITRACK_FAKE_CLIENT="${CMAKE_CURRENT_SOURCE_DIR}/longitrack_fake_client.py"
    MITK_LONGITRACK_FAKE_BACKEND="${CMAKE_CURRENT_SOURCE_DIR}/longitrack_fake_backend.py")
endif()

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

mitkAddCustomModuleTest(QmitkLongiTrackCellNoticesTest QmitkLongiTrackCellNoticesTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkLongiTrackDecisionPlatesTest QmitkLongiTrackDecisionPlatesTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkLongiTrackGlyphsTest QmitkLongiTrackGlyphsTest
  -platform minimal
)

# The DICOM SEG export needs DICOM timepoints. dcmqi's checked-in ct-3slice
# series serves, as for Multilabel's DICOM SEG tests; a build without the
# dcmqi source tree skips the test. The directory reaches the test through a
# compile definition, because a CppUnit fixture cannot read the driver's argv.
set(_longiTrackCt3SliceDir "${MITK_EXTERNAL_PROJECT_PREFIX}/src/DCMQI/data/segmentations/ct-3slice")

if(EXISTS "${_longiTrackCt3SliceDir}/01.dcm")
  mitkAddCustomModuleTest(mitkLongiTrackDICOMSegTest mitkLongiTrackDICOMSegTest)

  if(TARGET ${TESTDRIVER})
    file(TO_CMAKE_PATH "${_longiTrackCt3SliceDir}" _longiTrackCt3SliceBakedDir)
    target_compile_definitions(${TESTDRIVER} PRIVATE
      MITK_LONGITRACK_DCMQI_CT3SLICE_DIR="${_longiTrackCt3SliceBakedDir}")
  endif()
endif()
