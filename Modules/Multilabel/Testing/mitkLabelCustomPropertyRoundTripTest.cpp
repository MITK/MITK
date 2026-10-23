/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkIOUtil.h>
#include <mitkLabelSetImage.h>
#include <mitkProperties.h>
#include <mitkSmartPointerProperty.h>
#include <mitkStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

#include <filesystem>

/** Custom properties set on a label must come back from a native NRRD
 *  round trip with their value and their property type, because callers
 *  read them back with typed accessors. */
class mitkLabelCustomPropertyRoundTripTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLabelCustomPropertyRoundTripTestSuite);
  MITK_TEST(StringBoolIntAndPointPropertiesKeepTypeAndValue);
  MITK_TEST(NumericLookingStringStaysString);
  MITK_TEST(UnsupportedPropertyTypeFailsTheSave);
  CPPUNIT_TEST_SUITE_END();

  std::string m_TempPath;

  mitk::MultiLabelSegmentation::Pointer BuildSeg(mitk::Label* label) const
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 4u, 4u, 3u };
    image->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dim);

    auto seg = mitk::MultiLabelSegmentation::New();
    seg->Initialize(image);
    seg->AddLabel(label, 0, false, false);
    return seg;
  }

  mitk::Label::ConstPointer SaveAndReloadSingleLabel(const mitk::MultiLabelSegmentation* seg, const std::string& name) const
  {
    const auto path = (std::filesystem::path(m_TempPath) / (name + ".nrrd")).string();
    mitk::IOUtil::Save(seg, path);

    const auto loaded = mitk::IOUtil::Load(path);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), loaded.size());
    const auto* loadedSeg = dynamic_cast<const mitk::MultiLabelSegmentation*>(loaded[0].GetPointer());
    CPPUNIT_ASSERT(nullptr != loadedSeg);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), loadedSeg->GetAllLabelValues().size());
    return loadedSeg->GetLabel(loadedSeg->GetAllLabelValues().front());
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-LabelCustomPropertyRoundTripTest-XXXXXX");
  }

  void tearDown() override
  {
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath);
  }

  void StringBoolIntAndPointPropertiesKeepTypeAndValue()
  {
    mitk::Point3D point;
    point[0] = 12.345678901234567;
    point[1] = -98.765432109876543;
    point[2] = 0.000123456789012345;

    auto label = mitk::Label::New(1, "Lesion 1");
    label->SetProperty("org.mitk.test.state", mitk::StringProperty::New("Accepted"));
    label->SetProperty("org.mitk.test.stale", mitk::BoolProperty::New(true));
    label->SetProperty("org.mitk.test.notStale", mitk::BoolProperty::New(false));
    label->SetProperty("org.mitk.test.count", mitk::IntProperty::New(123456));
    label->SetProperty("org.mitk.test.unsignedCount", mitk::UIntProperty::New(4000000000u));
    label->SetProperty("org.mitk.test.point", mitk::Point3dProperty::New(point));
    label->SetProperty("org.mitk.test.x", mitk::DoubleProperty::New(point[0]));

    const auto loaded = this->SaveAndReloadSingleLabel(this->BuildSeg(label), "typed");

    const auto* state = dynamic_cast<const mitk::StringProperty*>(loaded->GetConstProperty("org.mitk.test.state").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("string property comes back as StringProperty", nullptr != state);
    CPPUNIT_ASSERT_EQUAL(std::string("Accepted"), std::string(state->GetValue()));

    const auto* stale = dynamic_cast<const mitk::BoolProperty*>(loaded->GetConstProperty("org.mitk.test.stale").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("bool property comes back as BoolProperty", nullptr != stale);
    CPPUNIT_ASSERT(stale->GetValue());

    const auto* notStale = dynamic_cast<const mitk::BoolProperty*>(loaded->GetConstProperty("org.mitk.test.notStale").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("false bool property comes back as BoolProperty", nullptr != notStale);
    CPPUNIT_ASSERT(!notStale->GetValue());

    const auto* count = dynamic_cast<const mitk::IntProperty*>(loaded->GetConstProperty("org.mitk.test.count").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("int property comes back as IntProperty", nullptr != count);
    CPPUNIT_ASSERT_EQUAL(123456, count->GetValue());

    const auto* unsignedCount = dynamic_cast<const mitk::UIntProperty*>(loaded->GetConstProperty("org.mitk.test.unsignedCount").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("unsigned int property comes back as UIntProperty", nullptr != unsignedCount);
    CPPUNIT_ASSERT_EQUAL(4000000000u, unsignedCount->GetValue());

    const auto* loadedPoint = dynamic_cast<const mitk::Point3dProperty*>(loaded->GetConstProperty("org.mitk.test.point").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("point property comes back as Point3dProperty", nullptr != loadedPoint);
    for (unsigned int i = 0; i < 3; ++i)
      CPPUNIT_ASSERT_EQUAL_MESSAGE("point coordinates round-trip bit-exactly", point[i], loadedPoint->GetValue()[i]);

    const auto* x = dynamic_cast<const mitk::DoubleProperty*>(loaded->GetConstProperty("org.mitk.test.x").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("double property comes back as DoubleProperty", nullptr != x);
    CPPUNIT_ASSERT_EQUAL(point[0], x->GetValue());
  }

  void NumericLookingStringStaysString()
  {
    auto label = mitk::Label::New(1, "Lesion 1");
    label->SetProperty("org.mitk.test.hash", mitk::StringProperty::New("0123456789"));
    label->SetProperty("org.mitk.test.empty", mitk::StringProperty::New(""));

    const auto loaded = this->SaveAndReloadSingleLabel(this->BuildSeg(label), "strings");

    const auto* hash = dynamic_cast<const mitk::StringProperty*>(loaded->GetConstProperty("org.mitk.test.hash").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("digit-only string comes back as StringProperty", nullptr != hash);
    CPPUNIT_ASSERT_EQUAL(std::string("0123456789"), std::string(hash->GetValue()));

    const auto* empty = dynamic_cast<const mitk::StringProperty*>(loaded->GetConstProperty("org.mitk.test.empty").GetPointer());
    CPPUNIT_ASSERT_MESSAGE("empty string comes back as StringProperty", nullptr != empty);
    CPPUNIT_ASSERT_EQUAL(std::string(), std::string(empty->GetValue()));
  }

  void UnsupportedPropertyTypeFailsTheSave()
  {
    auto label = mitk::Label::New(1, "Lesion 1");
    label->SetProperty("org.mitk.test.pointer", mitk::SmartPointerProperty::New(mitk::Image::New()));

    const auto path = (std::filesystem::path(m_TempPath) / "unsupported.nrrd").string();
    CPPUNIT_ASSERT_THROW_MESSAGE("a label property without JSON support makes the whole save throw",
      mitk::IOUtil::Save(this->BuildSeg(label), path), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLabelCustomPropertyRoundTrip)
