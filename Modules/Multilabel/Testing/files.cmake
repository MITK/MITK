set(MODULE_TESTS
    mitkDICOMSegPerFrameSliceKeyingTest.cpp
    mitkDICOMSegmentationIOWriterTest.cpp
    mitkDICOMSegmentationPropertyHelperTest.cpp
    mitkLabelCustomPropertyRoundTripTest.cpp
    mitkLabelTest.cpp
    mitkLabelSetImageTest.cpp
    mitkLabelSetImageVtkMapper2DTimeStepTest.cpp
    mitkLabelSuggestionHelperTest.cpp
    mitkLegacyLabelSetImageIOTest.cpp
    mitkMultiLabelIOHelperTest.cpp
    mitkMultiLabelPredicateHelperTest.cpp
    mitkMultiLabelSegmentationIOTest.cpp
    mitkMultiLabelSegmentationStackReaderTest.cpp
    mitkMultiLabelSegmentationStackWriterTest.cpp
    mitkMultiLabelSurfaceExtractionSchedulerTest.cpp
    mitkMultiLabelSurfaceNetsExtractorTest.cpp
    mitkSegSourceImageRelationRoundTripTest.cpp
    mitkSegSourceImageRelationRuleTest.cpp
    mitkTransferLabelTest.cpp
)

set(MODULE_RENDERING_TESTS
    mitkLabelSetImageVtkMapper2DTest.cpp
    mitkMultiLabelSegmentationVtkMapper3DTest.cpp
)

set(MODULE_CUSTOM_TESTS
    mitkDICOMSegmentationIORegressionTest.cpp
    mitkDICOMSegmentationIONonZOrderedTest.cpp
    mitkDICOMSegmentationIOLabelmapRegressionTest.cpp
    mitkDICOMSegmentationLegacyMigrationTest.cpp
    mitkDICOMSegSourceReferenceTest.cpp
)

