/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <QmitkLineEditLevelWindowWidget.h>

#include <mitkImage.h>
#include <mitkLevelWindowProperty.h>
#include <mitkRenderingModeProperty.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>

#include <memory>

/**
 * The fields show the level window rounded (integers for integer images,
 * five significant digits otherwise), the tool tips the exact values.
 * Leaving a field must not write that rounded text back unless the user
 * typed it.
 */
class QmitkLineEditLevelWindowWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkLineEditLevelWindowWidgetTestSuite);

  MITK_TEST(FocusOut_AfterProgrammaticUpdate_KeepsLevelWindow);
  MITK_TEST(Return_AfterTyping_AppliesWindow);
  MITK_TEST(FocusOut_AfterTyping_AppliesLevel);
  MITK_TEST(Update_ShowsLeadingDigitsOfUnfocusedFields);
  MITK_TEST(Update_RoundsIntegerValues);
  MITK_TEST(Update_ShowsFiveSignificantDigitsOfFloatingValues);
  MITK_TEST(Update_ShowsExactValuesInToolTips);

  CPPUNIT_TEST_SUITE_END();

  mitk::StandaloneDataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_Node;
  std::unique_ptr<QmitkLineEditLevelWindowWidget> m_Widget;

  QLineEdit* Field(const QString& accessibleName) const
  {
    for (auto* field : m_Widget->findChildren<QLineEdit*>())
    {
      if (field->accessibleName() == accessibleName)
        return field;
    }

    CPPUNIT_FAIL("Field not found: " + accessibleName.toStdString());
    return nullptr;
  }

  mitk::LevelWindow CurrentLevelWindow() const
  {
    mitk::LevelWindow levelWindow;
    CPPUNIT_ASSERT(m_Node->GetLevelWindow(levelWindow));
    return levelWindow;
  }

  QLineEdit* LevelField() const { return this->Field("Level window center"); }
  QLineEdit* WindowField() const { return this->Field("Level window span"); }

  static void SendFocusOut(QLineEdit* field)
  {
    QFocusEvent focusOut(QEvent::FocusOut, Qt::MouseFocusReason);
    QApplication::sendEvent(field, &focusOut);
  }

  static void SendKey(QLineEdit* field, int key, const QString& text = QString())
  {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
    QApplication::sendEvent(field, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QApplication::sendEvent(field, &release);
  }

  static void Type(QLineEdit* field, const QString& text)
  {
    field->selectAll();
    for (const QChar c : text)
      SendKey(field, c.unicode(), QString(c));
  }

public:

  void setUp() override
  {
    EnsureQApplication();

    auto image = mitk::Image::New();
    const unsigned int dimensions[] = { 2, 2, 2 };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dimensions);

    mitk::LevelWindow levelWindow;
    levelWindow.SetRangeMinMax(-1024, 3071);
    levelWindow.SetLevelWindow(1000.25, 3265.5);

    auto node = mitk::DataNode::New();
    node->SetData(image);
    node->SetBoolProperty("binary", false);
    node->SetVisibility(true);
    node->SetProperty("Image Rendering.Mode",
      mitk::RenderingModeProperty::New(mitk::RenderingModeProperty::LOOKUPTABLE_LEVELWINDOW_COLOR));
    node->SetProperty("levelwindow", mitk::LevelWindowProperty::New(levelWindow));

    m_DataStorage = mitk::StandaloneDataStorage::New();
    m_Widget = std::make_unique<QmitkLineEditLevelWindowWidget>();
    m_Widget->SetDataStorage(m_DataStorage);
    m_DataStorage->Add(node);
    m_Node = node;

    CPPUNIT_ASSERT_EQUAL(std::string("3266"), this->WindowField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("1000"), this->LevelField()->text().toStdString());
  }

  void tearDown() override
  {
    m_Widget.reset();
    m_Node = nullptr;
    m_DataStorage = nullptr;
  }

  void FocusOut_AfterProgrammaticUpdate_KeepsLevelWindow()
  {
    SendFocusOut(this->WindowField());
    SendFocusOut(this->LevelField());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(3265.5, this->CurrentLevelWindow().GetWindow(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1000.25, this->CurrentLevelWindow().GetLevel(), 1e-9);
  }

  void Return_AfterTyping_AppliesWindow()
  {
    Type(this->WindowField(), "200");
    SendKey(this->WindowField(), Qt::Key_Return);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(200.0, this->CurrentLevelWindow().GetWindow(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1000.25, this->CurrentLevelWindow().GetLevel(), 1e-9);
  }

  void FocusOut_AfterTyping_AppliesLevel()
  {
    Type(this->LevelField(), "500");
    SendFocusOut(this->LevelField());

    CPPUNIT_ASSERT_DOUBLES_EQUAL(500.0, this->CurrentLevelWindow().GetLevel(), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3265.5, this->CurrentLevelWindow().GetWindow(), 1e-9);
  }

  void Update_ShowsLeadingDigitsOfUnfocusedFields()
  {
    m_Widget->activateWindow();
    this->WindowField()->setFocus();
    CPPUNIT_ASSERT(this->WindowField()->hasFocus());

    mitk::LevelWindow levelWindow;
    levelWindow.SetFloatingValues(true);
    levelWindow.SetRangeMinMax(-1e6, 4e6);
    levelWindow.SetLevelWindow(1.61e5, 1.72e6);
    m_Node->SetLevelWindow(levelWindow);

    CPPUNIT_ASSERT_EQUAL(std::string("161000"), this->LevelField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("1720000"), this->WindowField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(0, this->LevelField()->cursorPosition());
    CPPUNIT_ASSERT_EQUAL(7, this->WindowField()->cursorPosition());
  }

  void Update_RoundsIntegerValues()
  {
    // A window beyond the int range is possible for unsigned int images.
    mitk::LevelWindow levelWindow;
    levelWindow.SetRangeMinMax(-1e10, 1e10);
    levelWindow.SetLevelWindow(-0.4, 3e9);
    m_Node->SetLevelWindow(levelWindow);

    CPPUNIT_ASSERT_EQUAL(std::string("0"), this->LevelField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("3000000000"), this->WindowField()->text().toStdString());
    CPPUNIT_ASSERT(this->WindowField()->toolTip().endsWith("\nExact value: 3000000000"));
  }

  void Update_ShowsFiveSignificantDigitsOfFloatingValues()
  {
    mitk::LevelWindow levelWindow;
    levelWindow.SetFloatingValues(true);
    levelWindow.SetRangeMinMax(-5000, 5000);
    levelWindow.SetLevelWindow(-1234.5625, 1000);
    m_Node->SetLevelWindow(levelWindow);

    CPPUNIT_ASSERT_EQUAL(std::string("-1234.6"), this->LevelField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("1000"), this->WindowField()->text().toStdString());

    levelWindow.SetRangeMinMax(-1, 1);
    levelWindow.SetLevelWindow(1.2345e-5, 2e-5);
    m_Node->SetLevelWindow(levelWindow);

    CPPUNIT_ASSERT_EQUAL(std::string("0.000012345"), this->LevelField()->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("0.00002"), this->WindowField()->text().toStdString());
  }

  void Update_ShowsExactValuesInToolTips()
  {
    CPPUNIT_ASSERT(this->LevelField()->toolTip().endsWith("\nExact value: 1000.25"));
    CPPUNIT_ASSERT(this->WindowField()->toolTip().endsWith("\nExact value: 3265.5"));

    mitk::LevelWindow levelWindow;
    levelWindow.SetFloatingValues(true);
    levelWindow.SetRangeMinMax(-5000, 5000);
    levelWindow.SetLevelWindow(-1234.5625, 1000);
    m_Node->SetLevelWindow(levelWindow);

    CPPUNIT_ASSERT(this->LevelField()->toolTip().endsWith("\nExact value: -1234.5625"));
    CPPUNIT_ASSERT(this->WindowField()->toolTip().endsWith("\nExact value: 1000"));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkLineEditLevelWindowWidget)
