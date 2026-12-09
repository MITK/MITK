/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "org_mitk_gui_qt_matchpoint_framereg_Activator.h"

// Blueberry
#include <berryISelectionService.h>
#include <berryIWorkbenchWindow.h>
#include <berryISelectionProvider.h>
#include <berryQModelIndexObject.h>

// Mitk
#include <mitkStatusBar.h>
#include <mitkPointSet.h>
#include <mitkImageTimeSelector.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateOr.h>
#include <mitkNodePredicateAnd.h>
#include <mitkNodePredicateProperty.h>
#include <mitkNodePredicateDimension.h>
#include <mitkNodePredicateGeometry.h>
#include <mitkMAPAlgorithmInfoSelection.h>
#include <mitkMAPAlgorithmLoader.h>
#include <mitkRegistrationHelper.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkUIDHelper.h>
#include <mitkMultiLabelPredicateHelper.h>

// Qmitk
#include "QmitkMatchPointFrameCorrection.h"
#include <QmitkRegistrationJob.h>
#include <QmitkMappingJob.h>

// Qt
#include <QMessageBox>
#include <QFileDialog>
#include <QErrorMessage>
#include <QThreadPool>

#include <memory>
#include <QDateTime>

// MatchPoint
#include <mapImageRegistrationAlgorithmInterface.h>
#include <mapPointSetRegistrationAlgorithmInterface.h>
#include <mapRegistrationAlgorithmInterface.h>
#include <mapMaskedRegistrationAlgorithmInterface.h>
#include <mapAlgorithmEvents.h>
#include <mapAlgorithmWrapperEvent.h>
#include <mapExceptionObjectMacros.h>
#include <mapConvert.h>

#include <ui_QmitkMatchPointFrameCorrectionControls.h>

const std::string QmitkMatchPointFrameCorrection::VIEW_ID =
  "org.mitk.views.matchpoint.algorithm.framereg";

QmitkMatchPointFrameCorrection::QmitkMatchPointFrameCorrection()
  : m_Controls(std::make_unique<Ui::MatchPointFrameCorrectionControls>()),
    m_Parent(nullptr),
    m_LoadedDLLHandle(nullptr),
    m_LoadedAlgorithm(nullptr),
    m_CanLoadAlgorithm(false),
    m_Working(false)
{
  m_spSelectedTargetData = nullptr;
}

QmitkMatchPointFrameCorrection::~QmitkMatchPointFrameCorrection()
{
  // remove selection service
  berry::ISelectionService* s = this->GetSite()->GetWorkbenchWindow()->GetSelectionService();

  if (s)
  {
    s->RemoveSelectionListener(m_AlgorithmSelectionListener.data());
  }

}

void QmitkMatchPointFrameCorrection::SetFocus()
{
}

void QmitkMatchPointFrameCorrection::CreateConnections()
{
  connect(m_Controls->imageNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointFrameCorrection::OnNodeSelectionChanged);
  connect(m_Controls->maskNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointFrameCorrection::OnNodeSelectionChanged);

  // ------
  // Tab 1 - Shared library loading interface
  // ------

  connect(m_Controls->m_pbLoadSelected, SIGNAL(clicked()), this, SLOT(OnLoadAlgorithmButtonPushed()));

  // -----
  // Tab 2 - Execution
  // -----
  connect(m_Controls->m_pbStartReg, SIGNAL(clicked()), this, SLOT(OnStartRegBtnPushed()));
  connect(m_Controls->m_pbSaveLog, SIGNAL(clicked()), this, SLOT(OnSaveLogBtnPushed()));

  // -----
  // Tab 4 - Frames
  // -----
  connect(m_Controls->m_btnFrameSelAll, SIGNAL(clicked()), this, SLOT(OnFramesSelectAllPushed()));
  connect(m_Controls->m_btnFrameDeSelAll, SIGNAL(clicked()), this, SLOT(OnFramesDeSelectAllPushed()));
  connect(m_Controls->m_btnFrameInvert, SIGNAL(clicked()), this, SLOT(OnFramesInvertPushed()));

}

const map::deployment::DLLInfo* QmitkMatchPointFrameCorrection::GetSelectedAlgorithmDLL() const
{
  return m_SelectedAlgorithmInfo;
}

void QmitkMatchPointFrameCorrection::OnSelectedAlgorithmChanged()
{
  std::stringstream descriptionString;

  ::map::deployment::DLLInfo::ConstPointer currentItemInfo = GetSelectedAlgorithmDLL();

  if (!currentItemInfo)
  {
    return;
  }

  m_Controls->m_teAlgorithmDetails->updateInfo(currentItemInfo);

  m_Controls->m_lbSelectedAlgorithm->setText(QString::fromStdString(
        currentItemInfo->getAlgorithmUID().getName()));

  // enable loading
  m_CanLoadAlgorithm = true;
  this->AdaptFolderGUIElements();
}

void QmitkMatchPointFrameCorrection::OnLoadAlgorithmButtonPushed()
{
  map::deployment::DLLInfo::ConstPointer dllInfo = GetSelectedAlgorithmDLL();

  if (!dllInfo)
  {
    Error(QStringLiteral("No valid algorithm is selected. Cannot load algorithm. ABORTING."));
    return;
  }

  mitk::LoadedMAPAlgorithm loaded;

  // The library may be gone since the last scan. No exception may leave this slot.
  try
  {
    loaded = mitk::LoadMAPAlgorithm(dllInfo->getLibraryFilePath());
  }
  catch (const mitk::Exception& e)
  {
    Error(QString::fromStdString(e.GetDescription()));
    return;
  }

  this->m_LoadedAlgorithm = loaded.m_Algorithm;
  this->m_LoadedDLLHandle = loaded.m_Library;

  this->m_Controls->m_AlgoConfigurator->setAlgorithm(m_LoadedAlgorithm);

  this->AdaptFolderGUIElements();
  this->ConfigureNodeSelectorPredicates();
  this->CheckInputs();
  this->ConfigureRegistrationControls();
  this->ConfigureProgressInfos();
  this->m_Controls->m_tabs->setCurrentIndex(1);
}

void QmitkMatchPointFrameCorrection::Error(QString msg)
{
  mitk::StatusBar::GetInstance()->DisplayErrorText(msg.toLatin1());
  MITK_ERROR << msg.toStdString().c_str();

  m_Controls->m_teLog->append(QString("<font color='red'><b>") + msg + QString("</b></font>"));
}

void QmitkMatchPointFrameCorrection::AdaptFolderGUIElements()
{
  m_Controls->m_pbLoadSelected->setEnabled(m_CanLoadAlgorithm);
}

void QmitkMatchPointFrameCorrection::CreateQtPartControl(QWidget* parent)
{

  // create GUI widgets from the Qt Designer's .ui file
  m_Controls->setupUi(parent);
  m_Parent = parent;

  this->m_Controls->imageNodeSelector->SetDataStorage(this->GetDataStorage());
  this->m_Controls->imageNodeSelector->SetSelectionIsOptional(false);
  this->m_Controls->maskNodeSelector->SetDataStorage(this->GetDataStorage());
  this->m_Controls->maskNodeSelector->SetSelectionIsOptional(true);

  this->m_Controls->imageNodeSelector->SetInvalidInfo("Select dynamic image.");
  this->m_Controls->imageNodeSelector->SetPopUpTitel("Select dynamic image.");
  this->m_Controls->imageNodeSelector->SetPopUpHint("Select a dynamic image (time resolved) that should be frame corrected.");
  this->m_Controls->maskNodeSelector->SetInvalidInfo("Select target mask.");
  this->m_Controls->maskNodeSelector->SetPopUpTitel("Select target mask.");
  this->m_Controls->maskNodeSelector->SetPopUpHint("Select a target mask (mask of the target/first frame).");

  m_Controls->maskLabelSelector->SetHighlightingActivated(true);

  m_Controls->m_tabs->setCurrentIndex(0);

  m_Controls->m_mapperSettings->AllowSampling(false);

  m_AlgorithmSelectionListener.reset(new
                                     berry::SelectionChangedAdapter<QmitkMatchPointFrameCorrection>(this,
                                         &QmitkMatchPointFrameCorrection::OnAlgorithmSelectionChanged));

  // register selection listener
  GetSite()->GetWorkbenchWindow()->GetSelectionService()->AddSelectionListener(
    m_AlgorithmSelectionListener.data());

  this->ConfigureNodeSelectorPredicates();
  this->CreateConnections();
  this->AdaptFolderGUIElements();
  this->CheckInputs();
  this->ConfigureProgressInfos();
  this->ConfigureRegistrationControls();

  berry::ISelection::ConstPointer selection =
    GetSite()->GetWorkbenchWindow()->GetSelectionService()->GetSelection("org.mitk.views.matchpoint.algorithm.browser");

  this->UpdateAlgorithmSelection(selection);
}

void QmitkMatchPointFrameCorrection::ConfigureNodeSelectorPredicates()
{
  auto isImage = mitk::MITKRegistrationHelper::ImageNodePredicate();
  mitk::NodePredicateDimension::Pointer imageDimensionPredicate = mitk::NodePredicateDimension::New(4);

  m_Controls->imageNodeSelector->setEnabled(m_LoadedAlgorithm.IsNotNull());
  m_Controls->maskNodeSelector->setEnabled(m_LoadedAlgorithm.IsNotNull());

  m_Controls->imageNodeSelector->SetNodePredicate(mitk::NodePredicateAnd::New(isImage, imageDimensionPredicate));

  auto maskPredicate = (m_spSelectedTargetData.IsNull()) ? mitk::GetMultiLabelSegmentationPredicate() : mitk::GetMultiLabelSegmentationPredicate(m_spSelectedTargetData->GetGeometry());

  m_Controls->maskNodeSelector->SetNodePredicate(maskPredicate);
}

void QmitkMatchPointFrameCorrection::CheckInputs()
{
  mitk::DataNode::Pointer oldTargetNode = m_spSelectedTargetNode;

  m_spSelectedTargetNode = nullptr;
  m_spSelectedTargetData = nullptr;

  if (m_LoadedAlgorithm.IsNull())
  {
    m_spSelectedTargetMaskNode = nullptr;

    m_Controls->m_lbLoadedAlgorithmName->setText(
      QStringLiteral("<font color='red'>No algorithm selected!</font>"));
    m_Controls->m_lbLoadedAlgorithmName->setToolTip(QString());
  }
  else
  {
    m_spSelectedTargetNode = m_Controls->imageNodeSelector->GetSelectedNode();
    if (m_spSelectedTargetNode.IsNotNull())
    {
      m_spSelectedTargetData = m_spSelectedTargetNode->GetData();
    }

    if (m_Controls->maskNodeSelector->GetSelectedNode() != m_spSelectedTargetMaskNode)
    {
      m_Controls->maskLabelSelector->SetMultiLabelNode(m_Controls->maskNodeSelector->GetSelectedNode());
      m_spSelectedTargetMaskNode = m_Controls->maskNodeSelector->GetSelectedNode();
    }
  }

  if (oldTargetNode != m_spSelectedTargetNode)
  {
    ConfigureFrameList();
  }
}


mitk::DataStorage::SetOfObjects::Pointer QmitkMatchPointFrameCorrection::GetRegNodes() const
{

  mitk::DataStorage::SetOfObjects::ConstPointer nodes = this->GetDataStorage()->GetAll();
  mitk::DataStorage::SetOfObjects::Pointer result = mitk::DataStorage::SetOfObjects::New();

  for (mitk::DataStorage::SetOfObjects::const_iterator pos = nodes->begin(); pos != nodes->end();
       ++pos)
  {
    if (mitk::MITKRegistrationHelper::IsRegNode(*pos))
    {
      result->push_back(*pos);
    }
  }

  return result;
}

std::string QmitkMatchPointFrameCorrection::GetDefaultJobName() const
{

  mitk::DataStorage::SetOfObjects::ConstPointer nodes = this->GetRegNodes().GetPointer();
  mitk::DataStorage::SetOfObjects::ElementIdentifier newIndex = 0;

  bool isUnique = false;

  std::string baseName = "corrected #";

  if (m_spSelectedTargetNode.IsNotNull())
  {
    baseName = m_spSelectedTargetNode->GetName() + "corrected #";
  }

  std::string result = baseName;

  while (!isUnique)
  {
    ++newIndex;
    result = baseName + ::map::core::convert::toStr(newIndex);
    isUnique =  this->GetDataStorage()->GetNamedNode(result) == nullptr;
  }

  return result;
}

void QmitkMatchPointFrameCorrection::ConfigureRegistrationControls()
{
  m_Controls->m_tabSelection->setEnabled(!m_Working);
  m_Controls->m_leRegJobName->setEnabled(!m_Working);

  m_Controls->m_pbStartReg->setEnabled(false);

  m_Controls->imageNodeSelector->setEnabled(!m_Working);
  m_Controls->maskNodeSelector->setEnabled(!m_Working);

  m_Controls->maskLabelSelector->setVisible(m_spSelectedTargetMaskNode.IsNotNull());

  if (m_LoadedAlgorithm.IsNotNull())
  {
    m_Controls->m_tabSettings->setEnabled(!m_Working);
    m_Controls->m_tabExclusion->setEnabled(!m_Working);
    m_Controls->m_tabExecution->setEnabled(true);
    m_Controls->m_pbStartReg->setEnabled(m_spSelectedTargetNode.IsNotNull() && !m_Working);
    m_Controls->m_leRegJobName->setEnabled(!m_Working);

    typedef ::map::algorithm::facet::MaskedRegistrationAlgorithmInterface<3, 3> MaskRegInterface;
    const MaskRegInterface* pMaskReg = dynamic_cast<const MaskRegInterface*>
                                       (m_LoadedAlgorithm.GetPointer());

    m_Controls->maskNodeSelector->setVisible(pMaskReg != nullptr);
    m_Controls->maskLabelSelector->setVisible(m_spSelectedTargetMaskNode.IsNotNull() && pMaskReg != nullptr);
    m_Controls->label_TargetMask->setVisible(pMaskReg != nullptr);
    if (!pMaskReg)
    {
      m_Controls->maskNodeSelector->SetCurrentSelection(QmitkSingleNodeSelectionWidget::NodeList());
    }

    const auto algorithmName = QString::fromStdString(m_LoadedAlgorithm->getUID()->toStr());
    this->m_Controls->m_lbLoadedAlgorithmName->setText(algorithmName);
    this->m_Controls->m_lbLoadedAlgorithmName->setToolTip(algorithmName);
  }
  else
  {
    m_Controls->m_tabSettings->setEnabled(false);
    m_Controls->m_tabExclusion->setEnabled(false);
    m_Controls->m_tabExecution->setEnabled(false);
    this->m_Controls->m_lbLoadedAlgorithmName->setText(
      QStringLiteral("<font color='red'>no algorithm loaded!</font>"));
    this->m_Controls->m_lbLoadedAlgorithmName->setToolTip(QString());
    m_Controls->maskNodeSelector->setVisible(false);
    m_Controls->label_TargetMask->setVisible(false);
  }

  if (!m_Working)
  {
    this->m_Controls->m_leRegJobName->setText(QString::fromStdString(this->GetDefaultJobName()));
  }
}

void QmitkMatchPointFrameCorrection::ConfigureProgressInfos()
{
  const IIterativeAlgorithm* pIterative = dynamic_cast<const IIterativeAlgorithm*>
                                          (m_LoadedAlgorithm.GetPointer());
  const IMultiResAlgorithm* pMultiRes = dynamic_cast<const IMultiResAlgorithm*>
                                        (m_LoadedAlgorithm.GetPointer());

  m_Controls->m_progBarIteration->setVisible(pIterative);
  m_Controls->m_lbProgBarIteration->setVisible(pIterative);


  if (pIterative)
  {
    QString format = "%p% (%v/%m)";

    if (!pIterative->hasMaxIterationCount())
    {
      format = "%v";
      m_Controls->m_progBarIteration->setMaximum(0);
    }
    else
    {
      m_Controls->m_progBarIteration->setMaximum(pIterative->getMaxIterations());
    }

    m_Controls->m_progBarIteration->setFormat(format);
  }

  if (pMultiRes)
  {
    m_Controls->m_progBarLevel->setMaximum(pMultiRes->getResolutionLevels());

  }
  else
  {
    m_Controls->m_progBarLevel->setMaximum(1);
  }

  m_Controls->m_progBarIteration->reset();
  m_Controls->m_progBarLevel->reset();
  m_Controls->m_progBarFrame->reset();
}

void QmitkMatchPointFrameCorrection::ConfigureFrameList()
{
  m_Controls->m_listFrames->clear();

  if (m_spSelectedTargetData.IsNotNull())
  {
    mitk::TimeGeometry::ConstPointer tg = m_spSelectedTargetData->GetTimeGeometry();

    for (mitk::TimeStepType i = 1; i < tg->CountTimeSteps(); ++i)
    {
      QString lable = "Timepoint #" + QString::number(i) + QString(" (") + QString::number(
                        tg->GetMinimumTimePoint(i)) + QString(" ms - " + QString::number(tg->GetMaximumTimePoint(
                              i)) + QString(" ms)"));
      QListWidgetItem* item = new QListWidgetItem(lable, m_Controls->m_listFrames);
      item->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
      item->setCheckState(Qt::Checked);
    }
  }
}

void QmitkMatchPointFrameCorrection::OnFramesSelectAllPushed()
{
  for (int row = 0; row < m_Controls->m_listFrames->count(); row++)
  {
    QListWidgetItem* item = m_Controls->m_listFrames->item(row);
    item->setCheckState(Qt::Checked);
  }
};

void QmitkMatchPointFrameCorrection::OnFramesDeSelectAllPushed()
{
  for (int row = 0; row < m_Controls->m_listFrames->count(); row++)
  {
    QListWidgetItem* item = m_Controls->m_listFrames->item(row);
    item->setCheckState(Qt::Unchecked);
  }
};

void QmitkMatchPointFrameCorrection::OnFramesInvertPushed()
{
  for (int row = 0; row < m_Controls->m_listFrames->count(); row++)
  {
    QListWidgetItem* item = m_Controls->m_listFrames->item(row);

    if (item->checkState() == Qt::Unchecked)
    {
      item->setCheckState(Qt::Checked);
    }
    else
    {
      item->setCheckState(Qt::Unchecked);
    }
  }
};

mitk::TimeFramesRegistrationHelper::IgnoreListType
QmitkMatchPointFrameCorrection::GenerateIgnoreList() const
{
  mitk::TimeFramesRegistrationHelper::IgnoreListType result;

  for (int row = 0; row < m_Controls->m_listFrames->count(); row++)
  {
    QListWidgetItem* item = m_Controls->m_listFrames->item(row);

    if (item->checkState() == Qt::Unchecked)
    {
      result.push_back(static_cast<mitk::TimeStepType>(row + 1));
    }
  }

  return result;
}

void QmitkMatchPointFrameCorrection::OnNodeSelectionChanged(QList<mitk::DataNode::Pointer> /*nodes*/)

{
  if (!m_Working)
  {
    ConfigureNodeSelectorPredicates();
    CheckInputs();
    ConfigureRegistrationControls();
  }
}

void QmitkMatchPointFrameCorrection::OnStartRegBtnPushed()
{
  this->m_Working = true;

  ////////////////////////////////
  //configure GUI
  this->ConfigureProgressInfos();

  m_Controls->m_progBarIteration->reset();
  m_Controls->m_progBarLevel->reset();

  this->ConfigureRegistrationControls();

  if (m_Controls->m_checkClearLog->checkState() == Qt::Checked)
  {
    this->m_Controls->m_teLog->clear();
  }


  /////////////////////////
  //create job and put it into the thread pool
  auto pJob = std::make_unique<QmitkFramesRegistrationJob>(m_LoadedAlgorithm,
    "Register frames of '" + m_spSelectedTargetNode->GetName() + "'");
  pJob->setAutoDelete(true);

  pJob->m_spTargetData = m_spSelectedTargetData;
  // The result node writer copies it into the deprecated legacy relation property.
  mitk::EnsureUID(this->m_spSelectedTargetNode->GetData());
  pJob->m_IgnoreList = this->GenerateIgnoreList();

  if (m_spSelectedTargetMaskNode.IsNotNull())
  {
    auto targetMask = m_Controls->maskLabelSelector->CreateSelectedLabelMask();
    if (targetMask.IsNotNull())
    {
      pJob->m_spTargetMask = mitk::SelectImageByTimeStep(targetMask, 0);
    }
  }

  pJob->m_MappedName = m_Controls->m_leRegJobName->text().toStdString();

  m_Controls->m_mapperSettings->ConfigureJobSettings(pJob.get());

  connect(pJob.get(), SIGNAL(Error(QString)), this, SLOT(OnRegJobError(QString)));
  connect(pJob.get(), SIGNAL(Finished()), this, SLOT(OnRegJobFinished()));
  connect(pJob.get(), SIGNAL(ResultIsAvailable(mitk::Image::Pointer, const QmitkFramesRegistrationJob*)),
          this, SLOT(OnMapResultIsAvailable(mitk::Image::Pointer, const QmitkFramesRegistrationJob*)),
          Qt::BlockingQueuedConnection);

  connect(pJob.get(), SIGNAL(AlgorithmInfo(QString)), this, SLOT(OnAlgorithmInfo(QString)));
  connect(pJob.get(), SIGNAL(AlgorithmStatusChanged(QString)), this,
          SLOT(OnAlgorithmStatusChanged(QString)));
  connect(pJob.get(), SIGNAL(AlgorithmIterated(QString, bool, unsigned long)), this,
          SLOT(OnAlgorithmIterated(QString, bool, unsigned long)));
  connect(pJob.get(), SIGNAL(LevelChanged(QString, bool, unsigned long)), this, SLOT(OnLevelChanged(QString,
          bool, unsigned long)));
  connect(pJob.get(), SIGNAL(FrameRegistered(double)), this, SLOT(OnFrameRegistered(double)));
  connect(pJob.get(), SIGNAL(FrameMapped(double)), this, SLOT(OnFrameMapped(double)));
  connect(pJob.get(), SIGNAL(FrameProcessed(double)), this, SLOT(OnFrameProcessed(double)));

  QThreadPool* threadPool = QThreadPool::globalInstance();
  threadPool->start(pJob.release());
}

void QmitkMatchPointFrameCorrection::OnSaveLogBtnPushed()
{
  QDateTime currentTime = QDateTime::currentDateTime();
  QString fileName = tr("registration_log_") + currentTime.toString(tr("yyyy-MM-dd_hh-mm-ss")) +
                     tr(".txt");
  fileName = QFileDialog::getSaveFileName(nullptr, tr("Save registration log"), fileName,
                                          tr("Text files (*.txt)"));

  if (fileName.isEmpty())
  {
    return;
  }

  std::ofstream file;

  std::ios_base::openmode iOpenFlag = std::ios_base::out | std::ios_base::trunc;
  file.open(fileName.toStdString().c_str(), iOpenFlag);

  if (!file.is_open())
  {
    QMessageBox::critical(nullptr, tr("Cannot save registration log"),
                          tr("The log file cannot be created or opened:\n%1").arg(fileName));
    return;
  }

  file << this->m_Controls->m_teLog->toPlainText().toStdString() << std::endl;

  file.close();
}

void QmitkMatchPointFrameCorrection::OnRegJobError(QString err)
{
  Error(err);
};

void QmitkMatchPointFrameCorrection::OnRegJobFinished()
{
  this->m_Working = false;

  auto* renderWindowPart = this->GetRenderWindowPart();

  if (nullptr != renderWindowPart)
    renderWindowPart->RequestUpdate();

  this->CheckInputs();
  this->ConfigureRegistrationControls();
  this->ConfigureProgressInfos();
};


void QmitkMatchPointFrameCorrection::OnMapResultIsAvailable(mitk::Image::Pointer spMappedData,
    const QmitkFramesRegistrationJob* job)
{
  m_Controls->m_teLog->append(QString("<b><font color='blue'>Corrected image stored. Name: ") +
                             QString::fromStdString(job->m_MappedName) + QString("</font></b>"));

  // The per-frame registrations are not stored, so there is no registration to relate to.
  mitk::DataNode::Pointer spResultNode = mitk::generateMappedResultNode(job->m_MappedName,
                                         spMappedData.GetPointer(), nullptr, job->m_spTargetData, false, job->m_MappingSettings.m_Interpolator);

  this->GetDataStorage()->Add(spResultNode, this->m_spSelectedTargetNode);

  auto* renderWindowPart = this->GetRenderWindowPart();

  if (nullptr != renderWindowPart)
    renderWindowPart->RequestUpdate();
};

void QmitkMatchPointFrameCorrection::OnMapJobError(QString err)
{
  Error(err);
};

void QmitkMatchPointFrameCorrection::OnAlgorithmIterated(QString info, bool hasIterationCount,
    unsigned long currentIteration)
{
  if (hasIterationCount)
  {
    m_Controls->m_progBarIteration->setValue(currentIteration);
  }

  m_Controls->m_teLog->append(info);
};

void QmitkMatchPointFrameCorrection::OnLevelChanged(QString info, bool hasLevelCount,
    unsigned long currentLevel)
{
  if (hasLevelCount)
  {
    m_Controls->m_progBarLevel->setValue(currentLevel);
  }

  m_Controls->m_teLog->append(QString("<b><font color='green'>") + info + QString("</font></b>"));
};

void QmitkMatchPointFrameCorrection::OnAlgorithmStatusChanged(QString info)
{
  m_Controls->m_teLog->append(QString("<b><font color='blue'>") + info + QString(" </font></b>"));
};

void QmitkMatchPointFrameCorrection::OnAlgorithmInfo(QString info)
{
  m_Controls->m_teLog->append(QString("<font color='gray'><i>") + info + QString("</i></font>"));
};

void QmitkMatchPointFrameCorrection::OnFrameProcessed(double progress)
{
  m_Controls->m_teLog->append(QStringLiteral("<b><font color='blue'>Frame processed...</font></b>"));
  m_Controls->m_progBarFrame->setValue(qRound(100 * progress));
};

void QmitkMatchPointFrameCorrection::OnFrameRegistered(double progress)
{
  m_Controls->m_teLog->append(QStringLiteral("<b><font color='blue'>Frame registered...</font></b>"));
  m_Controls->m_progBarFrame->setValue(qRound(100 * progress));
};

void QmitkMatchPointFrameCorrection::OnFrameMapped(double progress)
{
  m_Controls->m_teLog->append(QStringLiteral("<b><font color='blue'>Frame mapped...</font></b>"));
  m_Controls->m_progBarFrame->setValue(qRound(100 * progress));
};

void QmitkMatchPointFrameCorrection::OnAlgorithmSelectionChanged(const
    berry::IWorkbenchPart::Pointer& sourcepart,
    const berry::ISelection::ConstPointer& selection)
{
  // check for null selection
  if (selection.IsNull())
  {
    return;
  }

  if (sourcepart != this)
  {
    UpdateAlgorithmSelection(selection);
  }
}

void QmitkMatchPointFrameCorrection::UpdateAlgorithmSelection(berry::ISelection::ConstPointer
    selection)
{
  mitk::MAPAlgorithmInfoSelection::ConstPointer currentSelection =
    selection.Cast<const mitk::MAPAlgorithmInfoSelection>();

  if (currentSelection)
  {
    mitk::MAPAlgorithmInfoSelection::AlgorithmInfoVectorType infoVector =
      currentSelection->GetSelectedAlgorithmInfo();

    if (!infoVector.empty())
    {
      // only the first selection is of interest, the rest will be skipped.
      this->m_SelectedAlgorithmInfo = infoVector[0];
    }
    this->OnSelectedAlgorithmChanged();
  }

};
