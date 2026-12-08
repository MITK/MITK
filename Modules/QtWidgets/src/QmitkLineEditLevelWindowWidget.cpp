/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLineEditLevelWindowWidget.h>

// mitk core
#include <mitkRenderingManager.h>

// mitk qt widgets
#include <QmitkLevelWindowWidgetContextMenu.h>

// qt
#include <QLayout>
#include <QLineEdit>
#include <QValidator>

// itk
#include <itkCommand.h>

// c++
#include <algorithm>
#include <cmath>

namespace
{
  const QString LevelToolTip = QStringLiteral("Edit this field to change the center of the levelwindow.");
  const QString WindowToolTip = QStringLiteral(
    "Edit this field to change the span of the levelwindow. This number describes the whole span around the center.");

  QString FormatRounded(double value)
  {
    // Adding 0.0 turns the -0 of std::round(-0.4) into 0.
    return QString::number(std::round(value) + 0.0, 'f', 0);
  }

  // Five significant digits fit into the 50 pixel wide fields with the default
  // font, sign and decimal point included. There is no exponent notation: the
  // fields show only the leading characters of longer values, and those must
  // not read as a different magnitude.
  QString FormatSignificantDigits(double value)
  {
    if (0.0 == value || !std::isfinite(value))
      return QString::number(value + 0.0);

    const int decimals = std::max(0, 4 - static_cast<int>(std::floor(std::log10(std::abs(value)))));
    auto text = QString::number(value, 'f', decimals);

    if (decimals > 0)
    {
      while (text.endsWith('0'))
        text.chop(1);

      if (text.endsWith('.'))
        text.chop(1);
    }

    return text;
  }

  QString WithExactValue(const QString& toolTip, double value)
  {
    return toolTip + QStringLiteral("\nExact value: ") + QString::number(value, 'f', QLocale::FloatingPointShortest);
  }
}

QmitkLineEditLevelWindowWidget::QmitkLineEditLevelWindowWidget(QWidget *parent, Qt::WindowFlags f) : QWidget(parent, f)
{
  m_Manager = mitk::LevelWindowManager::New();

  itk::ReceptorMemberCommand<QmitkLineEditLevelWindowWidget>::Pointer command =
    itk::ReceptorMemberCommand<QmitkLineEditLevelWindowWidget>::New();
  command->SetCallbackFunction(this, &QmitkLineEditLevelWindowWidget::OnPropertyModified);
  m_ObserverTag = m_Manager->AddObserver(itk::ModifiedEvent(), command);
  m_IsObserverTagSet = true;

  m_Contextmenu = new QmitkLevelWindowWidgetContextMenu(this);

  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins({});
  layout->setSpacing(0);

  m_LevelInput = new QLineEdit(this);
  m_LevelInput->setSizePolicy(QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred));
  m_LevelInput->setToolTip(LevelToolTip);
  m_LevelInput->setAccessibleName("Level window center");

  m_WindowInput = new QLineEdit(this);
  m_WindowInput->setSizePolicy(QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred));
  m_WindowInput->setAccessibleName("Level window span");
  m_WindowInput->setToolTip(WindowToolTip);

  layout->addWidget(m_LevelInput);
  layout->addWidget(m_WindowInput);

  // signals and slots connections
  connect(m_LevelInput, SIGNAL(editingFinished()), this, SLOT(SetLevelValue()));
  connect(m_WindowInput, SIGNAL(editingFinished()), this, SLOT(SetWindowValue()));

  // The fields are read with QString::toDouble(), which ignores the system
  // locale, so their validators must not follow it either. The C locale takes
  // a comma for a group separator, which would turn "1,5" into 15.
  QLocale locale = QLocale::c();
  locale.setNumberOptions(QLocale::OmitGroupSeparator | QLocale::RejectGroupSeparator);

  auto *levelValidator = new QDoubleValidator(this);
  levelValidator->setLocale(locale);
  m_LevelInput->setValidator(levelValidator);

  auto *windowValidator = new QDoubleValidator(this);
  windowValidator->setBottom(0);
  windowValidator->setLocale(locale);
  m_WindowInput->setValidator(windowValidator);

  this->hide();
}

QmitkLineEditLevelWindowWidget::~QmitkLineEditLevelWindowWidget()
{
  if (m_IsObserverTagSet)
  {
    m_Manager->RemoveObserver(m_ObserverTag);
    m_IsObserverTagSet = false;
  }
}

void QmitkLineEditLevelWindowWidget::OnPropertyModified(const itk::EventObject &)
{
  if (m_Manager->GetLevelWindowProperty().IsNotNull())
  {
    m_LevelWindow = m_Manager->GetLevelWindow();
    const auto format = m_LevelWindow.IsFloatingValues() ? &FormatSignificantDigits : &FormatRounded;
    m_LevelInput->setText(format(m_LevelWindow.GetLevel()));
    m_WindowInput->setText(format(m_LevelWindow.GetWindow()));
    // The fields cannot show every value in full, the tool tips can.
    m_LevelInput->setToolTip(WithExactValue(LevelToolTip, m_LevelWindow.GetLevel()));
    m_WindowInput->setToolTip(WithExactValue(WindowToolTip, m_LevelWindow.GetWindow()));
    // The fields are narrower than long values; show their leading digits,
    // but leave the cursor of a field the user is typing in where it is.
    if (!m_LevelInput->hasFocus())
      m_LevelInput->setCursorPosition(0);
    if (!m_WindowInput->hasFocus())
      m_WindowInput->setCursorPosition(0);
    m_LevelInput->setEnabled(!m_LevelWindow.IsFixed());
    m_WindowInput->setEnabled(!m_LevelWindow.IsFixed());
    this->show();
  }
  else
  {
    this->hide();
  }
}

void QmitkLineEditLevelWindowWidget::SetLevelWindowManager(mitk::LevelWindowManager *levelWindowManager)
{
  if (m_IsObserverTagSet)
  {
    m_Manager->RemoveObserver(m_ObserverTag);
    m_IsObserverTagSet = false;
  }
  m_Manager = levelWindowManager;
  if (m_Manager.IsNotNull())
  {
    itk::ReceptorMemberCommand<QmitkLineEditLevelWindowWidget>::Pointer command =
      itk::ReceptorMemberCommand<QmitkLineEditLevelWindowWidget>::New();
    command->SetCallbackFunction(this, &QmitkLineEditLevelWindowWidget::OnPropertyModified);
    m_ObserverTag = m_Manager->AddObserver(itk::ModifiedEvent(), command);
    m_IsObserverTagSet = true;
  }
}

void QmitkLineEditLevelWindowWidget::SetDataStorage(mitk::DataStorage *ds)
{
  m_Manager->SetDataStorage(ds);
}

void QmitkLineEditLevelWindowWidget::SetLevelValue()
{
  // setText() alone makes QLineEdit emit editingFinished on the next focus
  // loss, and the text is rounded, so only typed input may be applied.
  if (!m_LevelInput->isModified())
    return;

  double level = m_LevelInput->text().toDouble();
  m_LevelWindow.SetLevelWindow(level, m_LevelWindow.GetWindow());
  m_Manager->SetLevelWindow(m_LevelWindow);
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkLineEditLevelWindowWidget::SetWindowValue()
{
  if (!m_WindowInput->isModified())
    return;

  double window = m_WindowInput->text().toDouble();
  m_LevelWindow.SetLevelWindow(m_LevelWindow.GetLevel(), window);
  m_Manager->SetLevelWindow(m_LevelWindow);
  mitk::RenderingManager::GetInstance()->RequestUpdateAll();
}

void QmitkLineEditLevelWindowWidget::contextMenuEvent(QContextMenuEvent *)
{
  m_Contextmenu->SetLevelWindowManager(m_Manager.GetPointer());
  m_Contextmenu->GetContextMenu();
}

mitk::LevelWindowManager *QmitkLineEditLevelWindowWidget::GetManager()
{
  return m_Manager.GetPointer();
}
