/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackTrackingDisplayPreferencePage.h"

#include "QmitkLongiTrackActiveCase.h"
#include "QmitkLongiTrackPreferences.h"
#include "mitkPluginActivator.h"

#include <berryIConfigurationElement.h>

#include <mitkLog.h>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

namespace
{
  using mitk::LongiTrack::CellView;
  using QmitkLongiTrackPreferences::PrimaryPlane;
  using QmitkLongiTrackPreferences::SubCell;

  QString NameOf(CellView view)
  {
    switch (view)
    {
      case CellView::Axial:
        return QObject::tr("axial");
      case CellView::Sagittal:
        return QObject::tr("sagittal");
      case CellView::Coronal:
        return QObject::tr("coronal");
      default:
        return QObject::tr("3D");
    }
  }

  QString Capitalized(QString text)
  {
    if (!text.isEmpty())
      text[0] = text[0].toUpper();

    return text;
  }

  SubCell SubCellOf(const QComboBox* combo)
  {
    return static_cast<SubCell>(combo->currentData().toInt());
  }
}

QmitkLongiTrackTrackingDisplayPreferencePage::QmitkLongiTrackTrackingDisplayPreferencePage() = default;

QmitkLongiTrackTrackingDisplayPreferencePage::~QmitkLongiTrackTrackingDisplayPreferencePage() = default;

void QmitkLongiTrackTrackingDisplayPreferencePage::SetInitializationData(const berry::IConfigurationElement::Pointer& config,
  const QString&, const berry::Object::Pointer&)
{
  try
  {
    m_ViewerPage = config->CreateExecutableExtension<berry::IPreferencePage>("viewerPage");
  }
  catch (const std::exception& e)
  {
    m_ViewerPageError = QString::fromLocal8Bit(e.what());
  }

  if (m_ViewerPage.IsNull() || nullptr == dynamic_cast<berry::IQtPreferencePage*>(m_ViewerPage.GetPointer()))
  {
    m_ViewerPage = nullptr;
    if (m_ViewerPageError.isEmpty())
      m_ViewerPageError = tr("The 'viewerPage' element names no Qt preference page.");

    MITK_ERROR << "LongiTrack tracking display preferences: the viewer settings are not available. "
               << m_ViewerPageError.toStdString();
  }
}

void QmitkLongiTrackTrackingDisplayPreferencePage::Init(berry::IWorkbench::Pointer workbench)
{
  if (m_ViewerPage.IsNotNull())
    m_ViewerPage->Init(workbench);
}

void QmitkLongiTrackTrackingDisplayPreferencePage::CreateQtControl(QWidget* parent)
{
  m_Control = new QWidget(parent);
  auto* layout = new QVBoxLayout(m_Control);

  auto* cells = new QGroupBox(tr("Cells"), m_Control);
  m_CellsForm = new QFormLayout(cells);

  m_PrimaryPlane = new QComboBox(cells);
  m_PrimaryPlane->addItem(tr("Automatic (as the scan is stored)"), static_cast<int>(PrimaryPlane::Automatic));
  m_PrimaryPlane->addItem(tr("Axial"), static_cast<int>(PrimaryPlane::Axial));
  m_PrimaryPlane->addItem(tr("Sagittal"), static_cast<int>(PrimaryPlane::Sagittal));
  m_PrimaryPlane->addItem(tr("Coronal"), static_cast<int>(PrimaryPlane::Coronal));
  m_PrimaryPlane->setToolTip(tr("The plane of each column's large cell, where you prompt and decide. Automatic takes "
    "the plane the case's first scan was stored in."));
  connect(m_PrimaryPlane, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() {
    this->UpdateCellChoices();
    this->UpdateAutomaticNote();
  });
  m_CellsForm->addRow(tr("Primary plane"), m_PrimaryPlane);

  for (auto** cell : { &m_FirstSubCell, &m_SecondSubCell })
  {
    *cell = new QComboBox(cells);
    connect(*cell, qOverload<int>(&QComboBox::currentIndexChanged), this, [this]() { this->UpdateAutomaticNote(); });
  }
  m_CellsForm->addRow(tr("Lower left cell"), m_FirstSubCell);
  m_CellsForm->addRow(tr("Lower right cell"), m_SecondSubCell);

  m_AutomaticNote = new QLabel(cells);
  m_AutomaticNote->setWordWrap(true);
  m_CellsForm->addRow(m_AutomaticNote);

  m_VolumeRendering = new QCheckBox(tr("Volume rendering in 3D cells"), cells);
  m_VolumeRendering->setToolTip(tr("Can slow the display down noticeably for large images."));
  m_CellsForm->addRow(m_VolumeRendering);

  m_ShowPointsUnderMasks = new QCheckBox(tr("Show confirmed points under masks"), cells);
  m_ShowPointsUnderMasks->setToolTip(tr("Off: a confirmed point is hidden while a current mask covers it, because the "
    "mask shows the lesion. On: confirmed points are always shown."));
  m_CellsForm->addRow(m_ShowPointsUnderMasks);

  layout->addWidget(cells);

  if (m_ViewerPage.IsNotNull())
  {
    auto* viewerPage = dynamic_cast<berry::IQtPreferencePage*>(m_ViewerPage.GetPointer());
    viewerPage->CreateQtControl(m_Control);
    layout->addWidget(viewerPage->GetQtControl());
  }
  else
  {
    auto* error = new QLabel(tr("The viewer settings are not available: %1").arg(m_ViewerPageError), m_Control);
    error->setWordWrap(true);
    layout->addWidget(error);
  }

  layout->addStretch();

  this->Update();
}

QWidget* QmitkLongiTrackTrackingDisplayPreferencePage::GetQtControl() const
{
  return m_Control;
}

bool QmitkLongiTrackTrackingDisplayPreferencePage::PerformOk()
{
  auto* preferences = QmitkLongiTrackPreferences::Get();
  preferences->Put(QmitkLongiTrackPreferences::PrimaryPlaneKey,
    QmitkLongiTrackPreferences::ToString(static_cast<PrimaryPlane>(m_PrimaryPlane->currentData().toInt())));
  preferences->Put(QmitkLongiTrackPreferences::FirstSubCellKey, QmitkLongiTrackPreferences::ToString(SubCellOf(m_FirstSubCell)));
  preferences->Put(QmitkLongiTrackPreferences::SecondSubCellKey, QmitkLongiTrackPreferences::ToString(SubCellOf(m_SecondSubCell)));
  preferences->PutBool(QmitkLongiTrackPreferences::VolumeRenderingKey, m_VolumeRendering->isChecked());
  preferences->PutBool(QmitkLongiTrackPreferences::ShowPointsUnderMasksKey, m_ShowPointsUnderMasks->isChecked());
  preferences->Flush();

  const bool viewerAccepted = m_ViewerPage.IsNull() || m_ViewerPage->PerformOk();

  // An open tracking display takes the new arrangement at once.
  mitk::PluginActivator::GetActiveCase()->Rebind();
  return viewerAccepted;
}

void QmitkLongiTrackTrackingDisplayPreferencePage::PerformCancel()
{
  if (m_ViewerPage.IsNotNull())
    m_ViewerPage->PerformCancel();
}

void QmitkLongiTrackTrackingDisplayPreferencePage::Update()
{
  m_PrimaryPlane->setCurrentIndex(m_PrimaryPlane->findData(static_cast<int>(QmitkLongiTrackPreferences::GetPrimaryPlane())));
  this->UpdateCellChoices();

  m_FirstSubCell->setCurrentIndex(m_FirstSubCell->findData(
    static_cast<int>(QmitkLongiTrackPreferences::GetSubCell(QmitkLongiTrackPreferences::FirstSubCellKey))));
  m_SecondSubCell->setCurrentIndex(m_SecondSubCell->findData(
    static_cast<int>(QmitkLongiTrackPreferences::GetSubCell(QmitkLongiTrackPreferences::SecondSubCellKey))));
  this->UpdateAutomaticNote();

  m_VolumeRendering->setChecked(QmitkLongiTrackPreferences::Get()->GetBool(QmitkLongiTrackPreferences::VolumeRenderingKey, false));
  m_ShowPointsUnderMasks->setChecked(QmitkLongiTrackPreferences::ShowsPointsUnderMasks());

  if (m_ViewerPage.IsNotNull())
    m_ViewerPage->Update();
}

void QmitkLongiTrackTrackingDisplayPreferencePage::UpdateCellChoices()
{
  const auto primary = QmitkLongiTrackPreferences::GetView(static_cast<PrimaryPlane>(m_PrimaryPlane->currentData().toInt()));

  for (auto* combo : { m_FirstSubCell, m_SecondSubCell })
  {
    const QSignalBlocker blocker(combo);
    const auto selected = combo->currentData();
    combo->clear();

    for (const auto cell : { SubCell::FirstOtherPlane, SubCell::SecondOtherPlane, SubCell::ThreeD })
    {
      QString name;
      if (primary.has_value())
        name = Capitalized(NameOf(QmitkLongiTrackPreferences::GetView(cell, *primary)));
      else if (SubCell::FirstOtherPlane == cell)
        name = tr("First other plane");
      else if (SubCell::SecondOtherPlane == cell)
        name = tr("Second other plane");
      else
        name = tr("3D");

      combo->addItem(name, static_cast<int>(cell));
    }

    if (selected.isValid())
      combo->setCurrentIndex(combo->findData(selected));
  }
}

void QmitkLongiTrackTrackingDisplayPreferencePage::UpdateAutomaticNote()
{
  const bool automatic = PrimaryPlane::Automatic == static_cast<PrimaryPlane>(m_PrimaryPlane->currentData().toInt());
  m_CellsForm->setRowVisible(m_AutomaticNote, automatic);

  if (!automatic)
    return;

  QStringList lines = { tr("The other planes are the two the primary cell does not show, in the order axial, "
    "sagittal, coronal. The lower cells show, by the plane a scan is stored in:") };

  for (const auto primary : { CellView::Axial, CellView::Sagittal, CellView::Coronal })
  {
    lines << tr("%1: %2 | %3")
      .arg(Capitalized(NameOf(primary)))
      .arg(NameOf(QmitkLongiTrackPreferences::GetView(SubCellOf(m_FirstSubCell), primary)))
      .arg(NameOf(QmitkLongiTrackPreferences::GetView(SubCellOf(m_SecondSubCell), primary)));
  }

  m_AutomaticNote->setText(lines.join('\n'));
}
