/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "org_mitk_gui_qt_matchpoint_mapper_Activator.h"

// Blueberry
#include <berryISelectionService.h>
#include <berryIWorkbenchWindow.h>

// Mitk
#include <mitkDataMappingHelper.h>
#include <mitkImageAccessByItk.h>
#include <mitkStatusBar.h>
#include <mitkImageMappingHelper.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRegistrationHelper.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkUIDHelper.h>
#include <mitkMAPAlgorithmHelper.h>
#include <mitkResultNodeGenerationHelper.h>
#include <mitkNodePredicateFunction.h>
#include <mitkNodePredicateOr.h>
#include <mitkNodePredicateAnd.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkMultiLabelPredicateHelper.h>
#include <mitkLabelSetImage.h>

// Qmitk
#include "QmitkMatchPointMapper.h"

// Qt
#include <QMessageBox>
#include <QFileDialog>
#include <QErrorMessage>
#include <QThreadPool>

#include <memory>

#include <ui_QmitkMatchPointMapper.h>

#include <algorithm>
#include <optional>

const std::string QmitkMatchPointMapper::VIEW_ID = "org.mitk.views.matchpoint.mapper";

QmitkMatchPointMapper::QmitkMatchPointMapper()
    : m_Controls(std::make_unique<Ui::MatchPointMapperControls>()),
      m_Parent(nullptr),
      m_preparedForBinaryInput(false)
{
}

QmitkMatchPointMapper::~QmitkMatchPointMapper()
{
}

void QmitkMatchPointMapper::SetFocus()
{
    //m_Controls->buttonPerformImageProcessing->setFocus();
}

void QmitkMatchPointMapper::CreateConnections()
{
    connect(m_Controls->registrationNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointMapper::OnRegNodeSelectionChanged);
    connect(m_Controls->inputNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointMapper::OnInputNodeSelectionChanged);
    connect(m_Controls->referenceNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointMapper::OnReferenceNodeSelectionChanged);

    connect(m_Controls->m_cbManualRef, SIGNAL(clicked()), this, SLOT(OnManualRefChecked()));
    connect(m_Controls->m_cbLinkFactors, SIGNAL(clicked()), this, SLOT(OnLinkSampleFactorChecked()));

    connect(m_Controls->m_sbXFactor, SIGNAL(valueChanged(double)), this, SLOT(OnXFactorChanged(double)));

    connect(m_Controls->m_pbMap, SIGNAL(clicked()), this, SLOT(OnMapBtnPushed()));
    connect(m_Controls->m_pbRefine, SIGNAL(clicked()), this, SLOT(OnRefineBtnPushed()));
}

void QmitkMatchPointMapper::Error(QString msg)
{
    mitk::StatusBar::GetInstance()->DisplayErrorText(msg.toLatin1());
    MITK_ERROR << msg.toStdString().c_str();

    m_Controls->m_teLog->append(QStringLiteral("<font color='red'><b>") + msg + QStringLiteral("</b></font>"));
}

void QmitkMatchPointMapper::CreateQtPartControl(QWidget* parent)
{
    // create GUI widgets from the Qt Designer's .ui file
    m_Controls->setupUi(parent);

    m_Parent = parent;

    this->m_Controls->registrationNodeSelector->SetDataStorage(this->GetDataStorage());
    this->m_Controls->registrationNodeSelector->SetSelectionIsOptional(true);
    this->m_Controls->inputNodeSelector->SetDataStorage(this->GetDataStorage());
    this->m_Controls->inputNodeSelector->SetSelectionIsOptional(false);
    this->m_Controls->referenceNodeSelector->SetDataStorage(this->GetDataStorage());
    this->m_Controls->referenceNodeSelector->SetSelectionIsOptional(false);

    this->m_Controls->registrationNodeSelector->SetInvalidInfo("Select valid registration.");
    this->m_Controls->registrationNodeSelector->SetEmptyInfo("Assuming identity mapping. Select registration to change.");
    this->m_Controls->registrationNodeSelector->SetPopUpTitel("Select registration.");
    this->m_Controls->registrationNodeSelector->SetPopUpHint("Select a registration object that should be used for the mapping of the input data. If no registration is selected, identity will be assumed for the mapping.");

    this->m_Controls->inputNodeSelector->SetInvalidInfo("Select input data.");
    this->m_Controls->inputNodeSelector->SetPopUpTitel("Select input data.");
    this->m_Controls->inputNodeSelector->SetPopUpHint("Select the input data for the mapping. (Images, segmentations or point sets are supported so far).");
    this->m_Controls->referenceNodeSelector->SetInvalidInfo("Select the reference image.");
    this->m_Controls->referenceNodeSelector->SetPopUpTitel("Select the reference image.");
    this->m_Controls->referenceNodeSelector->SetPopUpHint("Select the reference image that specifies the target geometry the input should be mapped into.");

    this->ConfigureRegNodePredicate();
    this->ConfigureNodePredicates();

    // show first page
    m_Controls->m_tabs->setCurrentIndex(0);

    this->CreateConnections();
    this->CheckInputs();
    this->ConfigureProgressInfos();
    this->ConfigureMappingControls();
}

/** Method checks if the currently selected reg node has a direct kernel that
* can be decomposed in a rotation matrix and a offset. If this is true, true
* is returned. In all other cases false is returned.*/
bool  QmitkMatchPointMapper::IsAbleToRefineGeometry() const
{
    bool result = false;

    if (this->m_spSelectedRegNode.IsNotNull())
    {
        const mitk::MAPRegistrationWrapper* wrapper = dynamic_cast<const mitk::MAPRegistrationWrapper*>
            (this->m_spSelectedRegNode->GetData());

        //if the helper does not return null, we can refine the geometry.
        result = mitk::MITKRegistrationHelper::getAffineMatrix(wrapper, false).IsNotNull();
    }

    return result;
}

bool  QmitkMatchPointMapper::IsBinaryInput() const
{
    auto maskPredicate = mitk::GetMultiLabelSegmentationPredicate();

    bool result = false;

    if(this->m_spSelectedInputNode.IsNotNull())
    {
      result = maskPredicate->CheckNode(this->m_spSelectedInputNode);
    }

    return result;
}

bool  QmitkMatchPointMapper::IsPointSetInput() const
{
    bool result = false;

    if (this->m_spSelectedInputNode.IsNotNull())
    {
        result = dynamic_cast<const mitk::PointSet*>(this->m_spSelectedInputNode->GetData()) != nullptr;
    }

    return result;
}

mitk::DataNode::Pointer QmitkMatchPointMapper::GetAutoRefNodeByReg()
{
    mitk::DataNode::Pointer spResult = nullptr;

    if (this->m_spSelectedRegNode.IsNotNull() && this->m_spSelectedRegNode->GetData())
    {
        const auto target = mitk::ResolveRelationDestination(*mitk::RegistrationTargetDataRelationRule::New(),
            this->m_spSelectedRegNode, *this->GetDataStorage());
        // A preselection the user can change, so an ambiguous relation preselects a candidate too.
        spResult = mitk::RelationDestination::Status::Ambiguous == target.status ? target.candidates.front() : target.node;

        // The reference gives the grid of the result, which the target of a point-set registration has none of.
        const auto* referencePredicate = this->m_Controls->referenceNodeSelector->GetNodePredicate();
        if (spResult.IsNotNull() && nullptr != referencePredicate && !referencePredicate->CheckNode(spResult))
        {
            spResult = nullptr;
        }
    }
    // A point set is mapped without a reference.
    if (spResult.IsNull() && this->m_spSelectedInputNode.IsNotNull() && !this->IsPointSetInput())
    {
        //no really reference is available -> use the input as reference
        spResult = this->m_spSelectedInputNode;
        if (this->m_spSelectedRefNode != spResult)
        {
          m_Controls->m_teLog->append(
            QStringLiteral("<font color='gray'><i>Cannot determine reference automatically. Use input image as reference.</i></font>"));
        }
    }

    return spResult;
}

namespace
{
  /** The dimension of an image or a segmentation, counted as Image::GetDimension() does; 0 for other data. */
  unsigned int GetImageBasedDimension(const mitk::BaseData* data)
  {
    if (const auto* image = dynamic_cast<const mitk::Image*>(data); nullptr != image)
      return image->GetDimension();

    if (const auto* segmentation = dynamic_cast<const mitk::MultiLabelSegmentation*>(data); nullptr != segmentation)
      return segmentation->GetDimension();

    return 0;
  }
}

void QmitkMatchPointMapper::ConfigureRegNodePredicate(const mitk::DataNode* input)
{
  mitk::NodePredicateBase::ConstPointer nodePredicate = mitk::MITKRegistrationHelper::RegNodePredicate();

  if (input != nullptr)
  {
    unsigned int dimension = GetImageBasedDimension(input->GetData());

    auto pointset = dynamic_cast<const mitk::PointSet*>(input->GetData());
    if (0 != dimension)
    {
      if (input->GetData()->GetTimeSteps() > 1)
      {
        //images has multiple time steps -> remove one dimension.
        dimension -= 1;
      }
    }
    else if (pointset)
    {
      dimension = 3;
    }

    auto dimCheck = [dimension](const mitk::DataNode * node)
    {
      const mitk::MAPRegistrationWrapper* wrapper = dynamic_cast < const mitk::MAPRegistrationWrapper* >(node->GetData());

      return wrapper != nullptr && wrapper->GetMovingDimensions() == dimension;
    };
    mitk::NodePredicateFunction::Pointer hasCorrectDim = mitk::NodePredicateFunction::New(dimCheck);

    nodePredicate = mitk::NodePredicateAnd::New(nodePredicate, hasCorrectDim).GetPointer();
  }

  this->m_Controls->registrationNodeSelector->SetNodePredicate(nodePredicate);
}

std::function<bool(const mitk::DataNode *)> GenerateDimCheckLambda(unsigned int dim)
{
  auto dimCheck = [dim](const mitk::DataNode * node)
  {
    const auto* data = node->GetData();
    const auto dimension = GetImageBasedDimension(data);

    return 0 != dimension &&
      (dimension == dim ||
      (dimension == dim + 1 && data->GetTimeSteps()>1));
  };

  return dimCheck;
}

void QmitkMatchPointMapper::ConfigureNodePredicates(const mitk::DataNode* reg)
{
  auto isImage = mitk::MITKRegistrationHelper::ImageNodePredicate();
  auto isPointSet = mitk::MITKRegistrationHelper::PointSetNodePredicate();

  auto isImageBasedData = mitk::NodePredicateOr::New(isImage, mitk::GetMultiLabelSegmentationPredicate());

  mitk::NodePredicateBase::ConstPointer inputPredicate = mitk::NodePredicateOr::New(isImageBasedData, isPointSet);
  mitk::NodePredicateBase::ConstPointer refPredicate = isImageBasedData.GetPointer();

  if (reg != nullptr)
  {
    const mitk::MAPRegistrationWrapper* wrapper = dynamic_cast <const mitk::MAPRegistrationWrapper*>(reg->GetData());

    if (wrapper != nullptr)
    {
      auto movingDim = wrapper->GetMovingDimensions();

      auto dimCheck = GenerateDimCheckLambda(movingDim);
      auto hasCorrectDim = mitk::NodePredicateFunction::New(dimCheck);

      if (movingDim == 3)
      {
        //Remark: Point sets are always 3D
        auto is3DInput = mitk::NodePredicateOr::New(isPointSet, mitk::NodePredicateAnd::New(isImageBasedData, hasCorrectDim));
        inputPredicate = is3DInput.GetPointer();
      }
      else
      {
        auto is2DInput = mitk::NodePredicateAnd::New(isImageBasedData, hasCorrectDim);
        inputPredicate = is2DInput.GetPointer();
      }

      auto targetDim = wrapper->GetTargetDimensions();

      auto targetDimCheck = GenerateDimCheckLambda(targetDim);
      auto hasCorrectTargetDim = mitk::NodePredicateFunction::New(targetDimCheck);

      auto isRef = mitk::NodePredicateAnd::New(isImageBasedData, hasCorrectTargetDim);
      refPredicate = isRef;

    }
  }
  this->m_Controls->inputNodeSelector->SetNodePredicate(inputPredicate);
  this->m_Controls->referenceNodeSelector->SetNodePredicate(refPredicate);
}

void QmitkMatchPointMapper::CheckInputs()
{
    this->m_spSelectedRegNode = this->m_Controls->registrationNodeSelector->GetSelectedNode();
    this->m_spSelectedInputNode = this->m_Controls->inputNodeSelector->GetSelectedNode();
    this->m_spSelectedRefNode = this->m_Controls->referenceNodeSelector->GetSelectedNode();

    if (!(m_Controls->m_cbManualRef->isChecked()))
    {
        auto autoRefNode = this->GetAutoRefNodeByReg();
        if (this->m_spSelectedRefNode != autoRefNode)
        {
          this->m_spSelectedRefNode = autoRefNode;
          QmitkSingleNodeSelectionWidget::NodeList selection;

          if (this->m_spSelectedRefNode.IsNotNull())
          {
            selection.append(this->m_spSelectedRefNode);
          }
          this->m_Controls->referenceNodeSelector->SetCurrentSelection(selection);

          // The selector keeps only nodes its predicate accepts; the mapping uses what it shows.
          this->m_spSelectedRefNode = this->m_Controls->referenceNodeSelector->GetSelectedNode();
        }
    }

    if (this->m_spSelectedRefNode.IsNotNull() && this->m_spSelectedRefNode->GetData()
        && this->m_spSelectedRefNode->GetData()->GetTimeSteps() > 1)
    {
        m_Controls->m_teLog->append(
          QStringLiteral("<font color='gray'><i>Selected reference image has multiple time steps. Only geometry of time step 1 is used as reference.</i></font>"));
    }
}

void QmitkMatchPointMapper::ConfigureMappingControls()
{
    bool validInput = m_spSelectedInputNode.IsNotNull();
    bool validRef = m_spSelectedRefNode.IsNotNull() || this->IsPointSetInput();

    this->m_Controls->referenceNodeSelector->setEnabled(this->m_Controls->m_cbManualRef->isChecked());
    this->m_Controls->m_pbMap->setEnabled(validInput  && validRef);
    this->m_Controls->m_pbRefine->setEnabled(validInput && this->IsAbleToRefineGeometry() && !this->IsPointSetInput());

    if (validInput)
    {
      const auto registrationName = m_spSelectedRegNode.IsNotNull()
        ? std::optional<std::string>(m_spSelectedRegNode->GetName())
        : std::nullopt;

      this->m_Controls->m_leMappedName->setText(QString::fromStdString(
        mitk::DataMappingHelper::GenerateMappedDataName(m_spSelectedInputNode->GetName(), registrationName)));
    }
    else
    {
        this->m_Controls->m_leMappedName->setText(tr("mappedData"));
    }

    if (this->IsBinaryInput() != this->m_preparedForBinaryInput)
    {
        const auto defaults = mitk::DataMappingHelper::GetDefaultSettings(
          validInput ? m_spSelectedInputNode->GetData() : nullptr);
        const auto& interpolators = mitk::DataMappingHelper::GetSelectableInterpolators();
        const auto interpolatorPos = std::find(interpolators.begin(), interpolators.end(), defaults.m_Interpolator);

        this->m_Controls->m_comboInterpolator->setCurrentIndex(
          static_cast<int>(std::distance(interpolators.begin(), interpolatorPos)));

        if (this->IsBinaryInput())
        {
            m_Controls->m_teLog->append(
              QStringLiteral("<font color='gray'><i>Binary input (mask) detected. Preparing for mask mapping (default interpolation: nearest neighbour; padding value: 0)</i></font>"));

            this->m_Controls->m_sbErrorValue->setValue(defaults.m_ErrorValue);
            this->m_Controls->m_sbPaddingValue->setValue(defaults.m_PaddingValue);
        }

        this->m_preparedForBinaryInput = this->IsBinaryInput();
    }

    OnLinkSampleFactorChecked();
}

void QmitkMatchPointMapper::ConfigureProgressInfos()
{

}

void QmitkMatchPointMapper::OnRegNodeSelectionChanged(QList<mitk::DataNode::Pointer> nodes)
{
  mitk::DataNode::Pointer regNode;
  if (!nodes.isEmpty())
  {
    regNode = nodes.front();
  }

  this->ConfigureNodePredicates(regNode);
  this->CheckInputs();
  this->ConfigureMappingControls();
}

void QmitkMatchPointMapper::OnInputNodeSelectionChanged(QList<mitk::DataNode::Pointer> nodes)
{
  mitk::DataNode::Pointer inputNode;
  if (!nodes.isEmpty())
  {
    inputNode = nodes.front();
  }

  this->ConfigureRegNodePredicate(inputNode);
  this->CheckInputs();
  this->ConfigureMappingControls();
}

void QmitkMatchPointMapper::OnReferenceNodeSelectionChanged(QList<mitk::DataNode::Pointer> /*nodes*/)
{
  this->CheckInputs();
  this->ConfigureMappingControls();
}

void QmitkMatchPointMapper::OnManualRefChecked()
{
    this->CheckInputs();
    this->ConfigureMappingControls();
}

void QmitkMatchPointMapper::OnLinkSampleFactorChecked()
{
    this->m_Controls->m_sbYFactor->setEnabled(!(this->m_Controls->m_cbLinkFactors->isChecked()));
    this->m_Controls->m_sbZFactor->setEnabled(!(this->m_Controls->m_cbLinkFactors->isChecked()));

    if (m_Controls->m_cbLinkFactors->isChecked())
    {
        this->m_Controls->m_sbYFactor->setValue(this->m_Controls->m_sbXFactor->value());
        this->m_Controls->m_sbZFactor->setValue(this->m_Controls->m_sbXFactor->value());
    }
}


void QmitkMatchPointMapper::OnMapBtnPushed()
{
    SpawnMappingJob();
}

void QmitkMatchPointMapper::OnRefineBtnPushed()
{
    SpawnMappingJob(true);
}

void QmitkMatchPointMapper::SpawnMappingJob(bool doGeometryRefinement)
{
    if (m_Controls->m_checkClearLog->checkState() == Qt::Checked)
    {
        this->m_Controls->m_teLog->clear();
    }

    /////////////////////////
    //create job and put it into the thread pool
    const std::string mappedName = m_Controls->m_leMappedName->text().toStdString();
    auto pJob = std::make_unique<QmitkMappingJob>(
      "Map '" + this->m_spSelectedInputNode->GetName() + "' as '" + mappedName + "'");
    pJob->setAutoDelete(true);

    pJob->m_spInputData = this->m_spSelectedInputNode->GetData();
    // The result node writer copies it into the deprecated legacy relation property.
    mitk::EnsureUID(this->m_spSelectedInputNode->GetData());
    pJob->m_MappingSettings.m_RefineGeometry = doGeometryRefinement;

    pJob->m_spRegNode = m_spSelectedRegNode;
    if (m_spSelectedRegNode.IsNull())
    {
        pJob->m_spRegNode = mitk::DataNode::New();
        pJob->m_spRegNode->SetData(mitk::GenerateIdentityRegistration3D().GetPointer());
        pJob->m_spRegNode->SetName("Auto_Generated_Identity_Transform");
        m_Controls->m_teLog->append(
          QStringLiteral("<font color='gray'><i>No registration selected. Performing mapping with identity transform</i></font>"));
    }

    if (!doGeometryRefinement && m_spSelectedRefNode.IsNotNull())
    {
        pJob->m_spRefGeometry = m_spSelectedRefNode->GetData()->GetGeometry()->Clone().GetPointer();

        //check for super/sub sampling
        if (m_Controls->m_groupActivateSampling->isChecked())
        {
          pJob->m_spRefGeometry = mitk::ImageMappingHelper::GenerateSuperSampledGeometry(pJob->m_spRefGeometry,
            m_Controls->m_sbXFactor->value(),
            m_Controls->m_sbYFactor->value(),
            m_Controls->m_sbZFactor->value());
        }
    }

    pJob->m_MappedName = mappedName;
    pJob->m_MappingSettings.m_AllowUndefinedPixels = m_Controls->m_groupAllowUndefPixels->isChecked();
    pJob->m_MappingSettings.m_PaddingValue = m_Controls->m_sbPaddingValue->value();
    pJob->m_MappingSettings.m_AllowUnregisteredPixels = m_Controls->m_groupAllowUnregPixels->isChecked();
    pJob->m_MappingSettings.m_ErrorValue = m_Controls->m_sbErrorValue->value();
    pJob->m_MappingSettings.m_Interpolator = mitk::DataMappingHelper::GetSelectableInterpolators().at(
      static_cast<std::size_t>(m_Controls->m_comboInterpolator->currentIndex()));

    // Decided now: a registration node removed while the job runs still did the mapping.
    const bool relateRegistration = m_spSelectedRegNode.IsNotNull();

    connect(pJob.get(), SIGNAL(Error(QString)), this, SLOT(OnMapJobError(QString)));
    connect(pJob.get(), &QmitkMappingJob::MapResultIsAvailable, this,
        [this, relateRegistration](mitk::BaseData::Pointer spMappedData, const QmitkMappingJob* job) {
          this->OnMapResultIsAvailable(spMappedData, job, relateRegistration);
        },
        Qt::BlockingQueuedConnection);
    connect(pJob.get(), SIGNAL(AlgorithmInfo(QString)), this, SLOT(OnMappingInfo(QString)));

    m_Controls->m_teLog->append(QStringLiteral("<b><font color='blue'>Started mapping job. Name: ") +
        m_Controls->m_leMappedName->text() + QStringLiteral("</font></b>"));

    QThreadPool* threadPool = QThreadPool::globalInstance();
    threadPool->start(pJob.release());
}



void QmitkMatchPointMapper::OnMapJobError(QString err)
{
    Error(err);
}

void QmitkMatchPointMapper::OnMapResultIsAvailable(mitk::BaseData::Pointer spMappedData,
    const QmitkMappingJob* job, bool relateRegistration)
{
    m_Controls->m_teLog->append(QStringLiteral("<b><font color='blue'>Mapped entity stored. Name: ") +
        QString::fromStdString(job->m_MappedName) + QStringLiteral("</font></b>"));

    // Without a selected registration the job maps with an identity; the result then has no
    // registration to relate to.
    const auto* registration = relateRegistration
      ? dynamic_cast<const mitk::MAPRegistrationWrapper*>(job->m_spRegNode->GetData())
      : nullptr;

    mitk::DataNode::Pointer spMappedNode = mitk::generateMappedResultNode(job->m_MappedName,
        spMappedData, registration, job->m_spInputData,
        job->m_MappingSettings.m_RefineGeometry, job->m_MappingSettings.m_Interpolator);
    this->GetDataStorage()->Add(spMappedNode);

    auto* renderWindowPart = this->GetRenderWindowPart();

    if (nullptr != renderWindowPart)
      renderWindowPart->RequestUpdate();

    this->CheckInputs();
    this->ConfigureMappingControls();
}

void QmitkMatchPointMapper::OnMappingInfo(QString info)
{
    m_Controls->m_teLog->append(QStringLiteral("<font color='gray'><i>") + info + QStringLiteral("</i></font>"));
}

void QmitkMatchPointMapper::OnXFactorChanged(double d)
{
    if (m_Controls->m_cbLinkFactors->isChecked())
    {
        this->m_Controls->m_sbYFactor->setValue(d);
        this->m_Controls->m_sbZFactor->setValue(d);
    }
}
