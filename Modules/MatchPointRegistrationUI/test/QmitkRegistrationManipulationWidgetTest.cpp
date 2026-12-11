/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkRegistrationManipulationWidget.h>

#include "QmitkTestQApplication.h"

#include <mitkException.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLocale>
#include <QSlider>

class QmitkRegistrationManipulationWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkRegistrationManipulationWidgetTestSuite);
  MITK_TEST(NullPrecedingRegistration_Initialize_ThrowsAndKeepsTheTransform);
  MITK_TEST(SpinBoxValues_SlidersRoundToNearest);
  MITK_TEST(DraggedRotationSlider_StaysWhereItWasDropped);
  MITK_TEST(TypedText_AppliesOnEnter);
  MITK_TEST(TypedText_AppliesBeforeTheCenterOfRotationChanges);
  CPPUNIT_TEST_SUITE_END();

  using MAPRegistrationType = QmitkRegistrationManipulationWidget::MAPRegistrationType;

  /** A translation of 10 mm along x, as for a moving and a target image 10 mm apart. */
  static void InitializeWithTranslation(QmitkRegistrationManipulationWidget& widget)
  {
    mitk::Point3D movingReference;
    movingReference.Fill(0.0);
    auto targetReference = movingReference;
    targetReference[0] = 10.0;
    widget.Initialize(movingReference, targetReference);
  }

  template <typename TControl>
  static TControl* Control(const QmitkRegistrationManipulationWidget& widget, const QString& name)
  {
    auto* control = widget.findChild<TControl*>(name);
    CPPUNIT_ASSERT_MESSAGE("Control found: " + name.toStdString(), nullptr != control);
    return control;
  }

  static void SendKey(QWidget* widget, int key, const QString& text = QString())
  {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
    QApplication::sendEvent(widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QApplication::sendEvent(widget, &release);
  }

public:
  void setUp() override
  {
    EnsureQApplication();
  }

  void NullPrecedingRegistration_Initialize_ThrowsAndKeepsTheTransform()
  {
    QmitkRegistrationManipulationWidget widget;
    InitializeWithTranslation(widget);

    CPPUNIT_ASSERT_THROW(widget.Initialize(static_cast<MAPRegistrationType*>(nullptr)), mitk::Exception);

    const auto generated = widget.GenerateRegistration();
    const auto* registration = dynamic_cast<const MAPRegistrationType*>(generated.GetPointer());
    CPPUNIT_ASSERT(nullptr != registration);

    MAPRegistrationType::MovingPointType origin;
    origin.Fill(0.0);
    MAPRegistrationType::TargetPointType mapped;
    CPPUNIT_ASSERT(registration->mapPoint(origin, mapped));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The widget keeps the translation it was initialized with", 10.0, mapped[0], 1e-6);
  }

  void SpinBoxValues_SlidersRoundToNearest()
  {
    QmitkRegistrationManipulationWidget widget;
    InitializeWithTranslation(widget);

    Control<QDoubleSpinBox>(widget, "sbRotX")->setValue(15.0);
    Control<QDoubleSpinBox>(widget, "sbRotY")->setValue(-30.0);
    Control<QDoubleSpinBox>(widget, "sbRotZ")->setValue(30.0);
    Control<QDoubleSpinBox>(widget, "sbTransX")->setValue(12.6);

    CPPUNIT_ASSERT_EQUAL(15, Control<QSlider>(widget, "slideRotX")->value());
    CPPUNIT_ASSERT_EQUAL(-30, Control<QSlider>(widget, "slideRotY")->value());
    CPPUNIT_ASSERT_EQUAL(30, Control<QSlider>(widget, "slideRotZ")->value());
    CPPUNIT_ASSERT_EQUAL(13, Control<QSlider>(widget, "slideTransX")->value());
  }

  void DraggedRotationSlider_StaysWhereItWasDropped()
  {
    QmitkRegistrationManipulationWidget widget;
    InitializeWithTranslation(widget);

    auto* slider = Control<QSlider>(widget, "slideRotX");
    slider->setValue(15);

    CPPUNIT_ASSERT_EQUAL(15, slider->value());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(15.0, Control<QDoubleSpinBox>(widget, "sbRotX")->value(), 1e-9);
  }

  void TypedText_AppliesOnEnter()
  {
    QmitkRegistrationManipulationWidget widget;
    InitializeWithTranslation(widget);

    auto* spinBox = Control<QDoubleSpinBox>(widget, "sbTransX");
    // "." is the decimal separator whatever the system locale is.
    spinBox->setLocale(QLocale::c());
    spinBox->selectAll();

    int changes = 0;
    QObject::connect(&widget, &QmitkRegistrationManipulationWidget::RegistrationChanged,
                     [&changes](map::core::RegistrationBase*) { ++changes; });

    for (const QChar c : QStringLiteral("12.34"))
      SendKey(spinBox, c.unicode(), QString(c));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Typing does not apply the value yet", 0, changes);

    SendKey(spinBox, Qt::Key_Return);

    CPPUNIT_ASSERT_DOUBLES_EQUAL(12.34, spinBox->value(), 1e-9);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Enter applies the value once", 1, changes);
  }

  void TypedText_AppliesBeforeTheCenterOfRotationChanges()
  {
    QmitkRegistrationManipulationWidget widget;
    InitializeWithTranslation(widget);
    // With a rotation, moving the center changes the translation shown for the same mapping.
    Control<QDoubleSpinBox>(widget, "sbRotZ")->setValue(90.0);

    auto* spinBox = Control<QDoubleSpinBox>(widget, "sbTransX");
    // "." is the decimal separator whatever the system locale is.
    spinBox->setLocale(QLocale::c());
    spinBox->selectAll();

    int changes = 0;
    QObject::connect(&widget, &QmitkRegistrationManipulationWidget::RegistrationChanged,
                     [&changes](map::core::RegistrationBase*) { ++changes; });

    for (const QChar c : QStringLiteral("12.34"))
      SendKey(spinBox, c.unicode(), QString(c));

    mitk::Point3D center;
    center.Fill(0.0);
    center[0] = 50.0;
    widget.SetCenterOfRotation(center);

    const auto generated = widget.GenerateRegistration();
    const auto* registration = dynamic_cast<const MAPRegistrationType*>(generated.GetPointer());
    CPPUNIT_ASSERT(nullptr != registration);

    MAPRegistrationType::MovingPointType origin;
    origin.Fill(0.0);
    MAPRegistrationType::TargetPointType mapped;
    CPPUNIT_ASSERT(registration->mapPoint(origin, mapped));
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The typed translation applies to the center it was typed for",
                                         12.34, mapped[0], 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, mapped[1], 1e-6);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The typed value is applied once", 1, changes);
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkRegistrationManipulationWidget)
