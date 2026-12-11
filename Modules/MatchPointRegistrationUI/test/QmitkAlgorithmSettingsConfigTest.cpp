/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkAlgorithmSettingsConfig.h>
#include <QmitkMapPropertyDelegate.h>

#include "QmitkTestQApplication.h"

#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMultiModalRigidDefaultRegistrationAlgorithm.h>
#include <mitkProperties.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mapDiscreteElements.h>

#include <QAbstractItemDelegate>
#include <QLineEdit>
#include <QLocale>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyleOptionViewItem>
#include <QTableView>

#include <memory>
#include <string>
#include <vector>

namespace
{
  using RigidAlgorithmType =
    mitk::MultiModalRigidDefaultRegistrationAlgorithm<::map::core::discrete::Elements<3>::InternalImageType>;

  namespace ParameterHelper = mitk::MAPAlgorithmParameterHelper;

  double GetDoubleParameter(const RigidAlgorithmType& algorithm, const std::string& name)
  {
    const auto value = ParameterHelper::GetParameterValue(algorithm, *ParameterHelper::GetParameterInfo(algorithm, name));
    const auto* doubleValue = dynamic_cast<const mitk::DoubleProperty*>(value.GetPointer());
    CPPUNIT_ASSERT_MESSAGE(name + " is a double parameter", nullptr != doubleValue);
    return doubleValue->GetValue();
  }

  void SetDoubleParameter(RigidAlgorithmType& algorithm, const std::string& name, double value)
  {
    ParameterHelper::SetParameterValue(algorithm, *ParameterHelper::GetParameterInfo(algorithm, name),
                                       *mitk::DoubleProperty::New(value));
  }
}

class QmitkAlgorithmSettingsConfigTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkAlgorithmSettingsConfigTestSuite);
  MITK_TEST(DoubleParameter_ConfirmedUnchanged_KeepsItsValue);
  MITK_TEST(ArrayParameter_ShowsItsValuesReadOnly);
  MITK_TEST(DoubleParameter_TypedText_IsTakenAsTyped);
  MITK_TEST(DoubleParameter_UnparsableText_KeepsTheValue);
  MITK_TEST(FloatValue_OpensShortestAndRoundTrips);
  MITK_TEST(IntValue_GetsTheDefaultEditor);
  CPPUNIT_TEST_SUITE_END();

  RigidAlgorithmType::Pointer m_Algorithm;
  std::unique_ptr<QmitkAlgorithmSettingsConfig> m_Widget;
  QTableView* m_View = nullptr;

  /** The value cell of the parameter row, in the model of the view. */
  QModelIndex GetValueIndex(const std::string& name) const
  {
    const auto* model = m_View->model();

    for (int row = 0; row < model->rowCount(); ++row)
    {
      if (model->index(row, 0).data(Qt::DisplayRole).toString().toStdString() == name)
        return model->index(row, 1);
    }

    CPPUNIT_FAIL("The table has a row for " + name);
    return QModelIndex();
  }

  /** Opens the editor of the cell, as the view does, and confirms it. */
  void ConfirmEditor(const std::string& name, const QString* typedText = nullptr) const
  {
    const auto index = this->GetValueIndex(name);
    auto* delegate = m_View->itemDelegateForIndex(index);

    // Parented to the viewport, as the view parents its editors, so that it has the locale of the view.
    std::unique_ptr<QWidget> editor(delegate->createEditor(m_View->viewport(), QStyleOptionViewItem(), index));
    CPPUNIT_ASSERT(nullptr != editor);
    delegate->setEditorData(editor.get(), index);

    if (nullptr != typedText)
    {
      auto* lineEdit = qobject_cast<QLineEdit*>(editor.get());
      CPPUNIT_ASSERT_MESSAGE("A floating-point value is edited as text", nullptr != lineEdit);
      lineEdit->setText(*typedText);
    }

    delegate->setModelData(editor.get(), m_View->model(), index);
  }

  static std::vector<QLocale> GetLocales()
  {
    return { QLocale::c(), QLocale(QLocale::German, QLocale::Germany) };
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    m_Algorithm = RigidAlgorithmType::New();
    m_Widget = std::make_unique<QmitkAlgorithmSettingsConfig>();
    m_Widget->setAlgorithm(m_Algorithm);

    m_View = m_Widget->findChild<QTableView*>("m_AlgoPropertiesView");
    CPPUNIT_ASSERT(nullptr != m_View);
  }

  void tearDown() override
  {
    m_View = nullptr;
    m_Widget.reset();
    m_Algorithm = nullptr;
  }

  void DoubleParameter_ConfirmedUnchanged_KeepsItsValue()
  {
    for (const auto& locale : this->GetLocales())
    {
      SetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance", 1e-4);
      m_View->setLocale(locale);

      this->ConfirmEditor("GradientMagnitudeTolerance");

      CPPUNIT_ASSERT_EQUAL_MESSAGE("Unchanged in locale " + locale.name().toStdString(), 1e-4,
                                   GetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance"));
    }
  }

  void ArrayParameter_ShowsItsValuesReadOnly()
  {
    const auto index = this->GetValueIndex("Scales");
    const auto text = index.data(Qt::DisplayRole).toString();
    const auto parts = text.split(' ', Qt::SkipEmptyParts);
    const std::vector<double> expected = { 1.0, 1.0, 1.0, 1.0 / 1000, 1.0 / 1000, 1.0 / 1000 };

    CPPUNIT_ASSERT_EQUAL_MESSAGE("One part per value in \"" + text.toStdString() + "\"", expected.size(),
                                 static_cast<std::size_t>(parts.size()));

    for (std::size_t i = 0; i < expected.size(); ++i)
    {
      bool ok = false;
      const auto value = QLocale().toDouble(parts[static_cast<qsizetype>(i)], &ok);
      CPPUNIT_ASSERT_MESSAGE("Part " + std::to_string(i) + " of \"" + text.toStdString() + "\" is a number", ok);
      CPPUNIT_ASSERT_EQUAL(expected[i], value);
    }

    CPPUNIT_ASSERT_MESSAGE("Array values are not edited in the table", !(index.flags() & Qt::ItemIsEditable));
  }

  void DoubleParameter_TypedText_IsTakenAsTyped()
  {
    for (const auto& locale : this->GetLocales())
    {
      m_View->setLocale(locale);
      const auto localeName = " in locale " + locale.name().toStdString();

      const QString scientific("1e-5");
      this->ConfirmEditor("GradientMagnitudeTolerance", &scientific);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("1e-5" + localeName, 1e-5, GetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance"));

      const QString decimal = QString("0") + locale.decimalPoint() + QString("12345");
      this->ConfirmEditor("GradientMagnitudeTolerance", &decimal);
      CPPUNIT_ASSERT_EQUAL_MESSAGE(decimal.toStdString() + localeName, 0.12345,
                                   GetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance"));
    }
  }

  void DoubleParameter_UnparsableText_KeepsTheValue()
  {
    SetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance", 1e-4);
    m_View->setLocale(QLocale(QLocale::German, QLocale::Germany));

    const QString pointText("0.5");
    this->ConfirmEditor("GradientMagnitudeTolerance", &pointText);

    CPPUNIT_ASSERT_EQUAL(1e-4, GetDoubleParameter(*m_Algorithm, "GradientMagnitudeTolerance"));
  }

  void FloatValue_OpensShortestAndRoundTrips()
  {
    QStandardItemModel model(1, 1);
    model.setData(model.index(0, 0), QVariant(0.1f), Qt::EditRole);
    const auto index = model.index(0, 0);

    QWidget parent;
    parent.setLocale(QLocale::c());
    QmitkMapPropertyDelegate delegate;

    std::unique_ptr<QWidget> editor(delegate.createEditor(&parent, QStyleOptionViewItem(), index));
    auto* lineEdit = qobject_cast<QLineEdit*>(editor.get());
    CPPUNIT_ASSERT(nullptr != lineEdit);

    delegate.setEditorData(lineEdit, index);
    CPPUNIT_ASSERT_EQUAL(std::string("0.1"), lineEdit->text().toStdString());
    CPPUNIT_ASSERT_EQUAL(std::string("0.1"), delegate.displayText(index.data(Qt::DisplayRole), QLocale::c()).toStdString());

    delegate.setModelData(lineEdit, &model, index);
    const auto value = model.data(index, Qt::EditRole);
    CPPUNIT_ASSERT_MESSAGE("A float stays a float", QMetaType::Float == value.typeId());
    CPPUNIT_ASSERT_EQUAL(0.1f, value.toFloat());
  }

  void IntValue_GetsTheDefaultEditor()
  {
    QStandardItemModel model(1, 1);
    model.setData(model.index(0, 0), QVariant(7), Qt::EditRole);

    QWidget parent;
    QmitkMapPropertyDelegate delegate;
    std::unique_ptr<QWidget> editor(delegate.createEditor(&parent, QStyleOptionViewItem(), model.index(0, 0)));

    CPPUNIT_ASSERT(nullptr != qobject_cast<QSpinBox*>(editor.get()));
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkAlgorithmSettingsConfig)
