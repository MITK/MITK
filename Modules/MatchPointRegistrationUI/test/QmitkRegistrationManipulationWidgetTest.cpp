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

class QmitkRegistrationManipulationWidgetTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkRegistrationManipulationWidgetTestSuite);
  MITK_TEST(NullPrecedingRegistration_Initialize_ThrowsAndKeepsTheTransform);
  CPPUNIT_TEST_SUITE_END();

  using MAPRegistrationType = QmitkRegistrationManipulationWidget::MAPRegistrationType;

public:
  void setUp() override
  {
    EnsureQApplication();
  }

  void NullPrecedingRegistration_Initialize_ThrowsAndKeepsTheTransform()
  {
    QmitkRegistrationManipulationWidget widget;

    mitk::Point3D movingReference;
    movingReference.Fill(0.0);
    auto targetReference = movingReference;
    targetReference[0] = 10.0;
    widget.Initialize(movingReference, targetReference);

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
};

MITK_TEST_SUITE_REGISTRATION(QmitkRegistrationManipulationWidget)
