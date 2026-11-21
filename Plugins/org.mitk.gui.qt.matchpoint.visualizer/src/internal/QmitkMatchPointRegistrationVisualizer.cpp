/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "org_mitk_gui_qt_matchpoint_visualizer_Activator.h"

// Blueberry
#include <berryISelectionService.h>
#include <berryIWorkbenchWindow.h>

// Mitk
#include <mitkStatusBar.h>
#include <mitkNodePredicateDataType.h>
#include <mitkNodePredicateAnd.h>
#include <mitkRelationDestinationResolver.h>
#include <mitkNodePredicateFunction.h>
#include <mitkRegVisStyleProperty.h>
#include <mitkRegVisHelper.h>
#include <mitkRegistrationRelationRules.h>
#include <mitkRegistrationHelper.h>

// Qmitk
#include "QmitkMatchPointRegistrationVisualizer.h"

// Qt
#include <QMessageBox>
#include <QErrorMessage>

#include <ui_QmitkMatchPointRegistrationVisualizer.h>

const std::string QmitkMatchPointRegistrationVisualizer::VIEW_ID =
"org.mitk.views.matchpoint.visualizer";

QmitkMatchPointRegistrationVisualizer::QmitkMatchPointRegistrationVisualizer()
  :
    m_Parent(nullptr),
    m_internalUpdateGuard(false),
    m_spSelectedFOVRefNode(nullptr),
    m_spSelectedRegNode(nullptr)
{
}

QmitkMatchPointRegistrationVisualizer::~QmitkMatchPointRegistrationVisualizer()
{
}

void QmitkMatchPointRegistrationVisualizer::SetFocus()
{
}

void QmitkMatchPointRegistrationVisualizer::CreateConnections()
{
    connect(m_Controls->registrationNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointRegistrationVisualizer::OnNodeSelectionChanged);
    connect(m_Controls->fovReferenceNodeSelector, &QmitkAbstractNodeSelectionWidget::CurrentSelectionChanged, this, &QmitkMatchPointRegistrationVisualizer::OnNodeSelectionChanged);

    connect(m_Controls->m_pbStyleGrid, SIGNAL(clicked()), this, SLOT(OnStyleButtonPushed()));
    connect(m_Controls->m_pbStyleGlyph, SIGNAL(clicked()), this, SLOT(OnStyleButtonPushed()));
    connect(m_Controls->m_pbStylePoints, SIGNAL(clicked()), this, SLOT(OnStyleButtonPushed()));

    connect(m_Controls->m_comboDirection, SIGNAL(currentIndexChanged(int)), this,
        SLOT(OnDirectionChanged(int)));
    connect(m_Controls->m_pbUpdateViz, SIGNAL(clicked()), this, SLOT(OnUpdateBtnPushed()));

    connect(m_Controls->radioColorUni, SIGNAL(toggled(bool)), m_Controls->btnUniColor,
        SLOT(setEnabled(bool)));
    connect(m_Controls->radioColorVecMag, SIGNAL(toggled(bool)), m_Controls->groupColorCoding,
        SLOT(setEnabled(bool)));

    connect(m_Controls->m_pbStyleGrid, SIGNAL(toggled(bool)), m_Controls->tabGrid,
        SLOT(setEnabled(bool)));

    connect(m_Controls->cbVevMagInterlolate, SIGNAL(toggled(bool)), this,
        SLOT(OnColorInterpolationChecked(bool)));

    connect(m_Controls->m_checkUseRefSize, SIGNAL(clicked()), this, SLOT(TransferFOVRefGeometry()));
    connect(m_Controls->m_checkUseRefSpacing, SIGNAL(clicked()), this, SLOT(TransferFOVRefGeometry()));
    connect(m_Controls->m_checkUseRefOrigin, SIGNAL(clicked()), this, SLOT(TransferFOVRefGeometry()));
    connect(m_Controls->m_checkUseRefOrientation, SIGNAL(clicked()), this, SLOT(TransferFOVRefGeometry()));
}

void QmitkMatchPointRegistrationVisualizer::Error(QString msg)
{
    mitk::StatusBar::GetInstance()->DisplayErrorText(msg.toLatin1());
    MITK_ERROR << msg.toStdString().c_str();
}

void QmitkMatchPointRegistrationVisualizer::CreateQtPartControl(QWidget* parent)
{
    m_Controls = std::make_unique<Ui::MatchPointRegVisControls>();

    // create GUI widgets from the Qt Designer's .ui file
    m_Controls->setupUi(parent);

    m_Parent = parent;

    this->m_Controls->registrationNodeSelector->SetDataStorage(this->GetDataStorage());
    this->m_Controls->registrationNodeSelector->SetSelectionIsOptional(false);
    this->m_Controls->fovReferenceNodeSelector->SetDataStorage(this->GetDataStorage());
    this->m_Controls->fovReferenceNodeSelector->SetSelectionIsOptional(false);
    m_Controls->registrationNodeSelector->SetInvalidInfo("Select registration.");
    m_Controls->registrationNodeSelector->SetPopUpTitel("Select registration.");
    m_Controls->registrationNodeSelector->SetPopUpHint("Select the registration object whose registration visualization should be edited.");
    m_Controls->fovReferenceNodeSelector->SetInvalidInfo("Select a FOV reference image.");
    m_Controls->fovReferenceNodeSelector->SetPopUpTitel("Select a FOV reference image.");
    m_Controls->fovReferenceNodeSelector->SetPopUpHint("Select the the image that should be used to define the field of view (FOV) for the registration visualization. The visualization will use the image geometry (size, orientation, spacing...).");

    this->ConfigureNodePredicates();

    this->m_Controls->btnVecMagColorSmall->setDisplayColorName(false);
    this->m_Controls->btnVecMagColorMedium->setDisplayColorName(false);
    this->m_Controls->btnVecMagColorLarge->setDisplayColorName(false);
    this->m_Controls->btnVecMagColorNeg->setDisplayColorName(false);
    this->m_Controls->btnUniColor->setDisplayColorName(false);
    this->m_Controls->btnStartGridColor->setDisplayColorName(false);

    this->CreateConnections();

    this->m_Controls->radioColorUni->setChecked(false);
    this->m_Controls->radioColorVecMag->setChecked(true);

    this->CheckInputs();
    this->LoadStateFromNode();
    this->ConfigureVisualizationControls();

    //deactivate because currently not an implemented style
    this->m_Controls->m_pbStylePoints->setVisible(false);
}

void QmitkMatchPointRegistrationVisualizer::ConfigureNodePredicates()
{
  m_Controls->registrationNodeSelector->SetNodePredicate(mitk::MITKRegistrationHelper::RegNodePredicate());

  auto geometryCheck = [](const mitk::DataNode * node)
  {
    return node->GetData() && node->GetData()->GetGeometry();
  };
  mitk::NodePredicateFunction::Pointer hasGeometry = mitk::NodePredicateFunction::New(geometryCheck);

  auto nodePredicate = mitk::NodePredicateAnd::New(mitk::MITKRegistrationHelper::ImageNodePredicate().GetPointer(), hasGeometry.GetPointer());
  m_Controls->fovReferenceNodeSelector->SetNodePredicate(nodePredicate.GetPointer());
}

mitk::MAPRegistrationWrapper* QmitkMatchPointRegistrationVisualizer::GetCurrentRegistration()
{
    mitk::MAPRegistrationWrapper* result = nullptr;

    if (this->m_spSelectedRegNode.IsNotNull())
    {
        result = dynamic_cast<mitk::MAPRegistrationWrapper*>(this->m_spSelectedRegNode->GetData());
        assert(result);
    }

    return result;
}

mitk::DataNode::Pointer QmitkMatchPointRegistrationVisualizer::GetSelectedRegNode() const
{
    return m_Controls->registrationNodeSelector->GetSelectedNode();
}

mitk::DataNode::Pointer QmitkMatchPointRegistrationVisualizer::GetRefNodeOfReg(bool target) const
{
    mitk::DataNode::Pointer spResult = nullptr;

    if (this->m_spSelectedRegNode.IsNotNull() && m_spSelectedRegNode->GetData())
    {
        mitk::PropertyRelationRuleBase::ConstPointer rule;

        if (target)
        {
          rule = mitk::RegistrationTargetDataRelationRule::New().GetPointer();
        }
        else
        {
          rule = mitk::RegistrationMovingDataRelationRule::New().GetPointer();
        }

        const auto destination = mitk::ResolveRelationDestination(*rule, this->m_spSelectedRegNode, *this->GetDataStorage());
        // A preselection the user can change, so an ambiguous relation preselects a candidate too.
        spResult = mitk::RelationDestination::Status::Ambiguous == destination.status ? destination.candidates.front() : destination.node;
    }

    return spResult;
}

mitk::DataNode::Pointer QmitkMatchPointRegistrationVisualizer::GetSelectedDataNode()
{
  return m_Controls->fovReferenceNodeSelector->GetSelectedNode();
}

void QmitkMatchPointRegistrationVisualizer::CheckInputs()
{
  this->m_spSelectedRegNode = this->GetSelectedRegNode();

  this->InitRegNode();

  this->m_spSelectedFOVRefNode = this->GetSelectedDataNode();
}

void QmitkMatchPointRegistrationVisualizer::ConfigureVisualizationControls()
{
    if (!m_internalUpdateGuard)
    {
        m_internalUpdateGuard = true;
        m_Controls->groupViz->setVisible(this->m_spSelectedRegNode.IsNotNull());

        m_Controls->m_pbUpdateViz->setEnabled(this->m_spSelectedRegNode.IsNotNull());
        m_Controls->m_boxSettings->setEnabled(this->m_spSelectedRegNode.IsNotNull());
        m_Controls->m_boxStyles->setEnabled(this->m_spSelectedRegNode.IsNotNull());

        this->ActualizeRegInfo(this->GetCurrentRegistration());

        this->m_Controls->m_checkUseRefSize->setEnabled(this->m_spSelectedRegNode.IsNotNull()
            && this->m_spSelectedFOVRefNode.IsNotNull());
        this->m_Controls->m_checkUseRefOrigin->setEnabled(this->m_spSelectedRegNode.IsNotNull()
            && this->m_spSelectedFOVRefNode.IsNotNull());
        this->m_Controls->m_checkUseRefSpacing->setEnabled(this->m_spSelectedRegNode.IsNotNull()
            && this->m_spSelectedFOVRefNode.IsNotNull());

        m_internalUpdateGuard = false;
    }
}

bool QmitkMatchPointRegistrationVisualizer::StoreStateInNode()
{
    if (this->m_spSelectedRegNode.IsNull())
    {
        return true;
    }

    const auto toColor = [](const QColor& color)
    {
        mitk::Color result;
        result.Set(color.redF(), color.greenF(), color.blueF());
        return result;
    };

    mitk::RegVisSettings settings;

    if (this->m_Controls->m_pbStyleGrid->isChecked())
    {
        settings.m_Style = mitk::RegVisStyle::Grid;
    }
    else if (this->m_Controls->m_pbStyleGlyph->isChecked())
    {
        settings.m_Style = mitk::RegVisStyle::Glyph;
    }

    settings.m_Direction = 0 == this->m_Controls->m_comboDirection->currentIndex()
        ? mitk::MappingDirection::Direct
        : mitk::MappingDirection::Inverse;

    settings.m_ColorStyle = this->m_Controls->radioColorUni->isChecked()
        ? mitk::RegVisColorStyle::Uniform
        : mitk::RegVisColorStyle::Magnitude;
    settings.m_UniformColor = toColor(this->m_Controls->btnUniColor->color());
    settings.m_MagnitudeColors[0] = { 0.0, toColor(this->m_Controls->btnVecMagColorNeg->color()) };
    settings.m_MagnitudeColors[1] = { this->m_Controls->sbVecMagSmall->value(), toColor(this->m_Controls->btnVecMagColorSmall->color()) };
    settings.m_MagnitudeColors[2] = { this->m_Controls->sbVecMagMedium->value(), toColor(this->m_Controls->btnVecMagColorMedium->color()) };
    settings.m_MagnitudeColors[3] = { this->m_Controls->sbVecMagLarge->value(), toColor(this->m_Controls->btnVecMagColorLarge->color()) };
    settings.m_InterpolateColors = this->m_Controls->cbVevMagInterlolate->isChecked();

    settings.m_GridFrequency = this->m_Controls->m_sbGridFrequency->value();
    settings.m_ShowStartGrid = this->m_Controls->m_groupShowStartGrid->isChecked();
    settings.m_StartGridColor = toColor(this->m_Controls->btnStartGridColor->color());

    auto& fov = settings.m_FieldOfView;
    fov.m_Size[0] = this->m_Controls->m_sbFOVSizeX->value();
    fov.m_Size[1] = this->m_Controls->m_sbFOVSizeY->value();
    fov.m_Size[2] = this->m_Controls->m_sbFOVSizeZ->value();
    fov.m_Spacing[0] = this->m_Controls->m_sbGridSpX->value();
    fov.m_Spacing[1] = this->m_Controls->m_sbGridSpY->value();
    fov.m_Spacing[2] = this->m_Controls->m_sbGridSpZ->value();
    fov.m_Origin[0] = this->m_Controls->m_sbFOVOriginX->value();
    fov.m_Origin[1] = this->m_Controls->m_sbFOVOriginY->value();
    fov.m_Origin[2] = this->m_Controls->m_sbFOVOriginZ->value();
    fov.m_Orientation = m_FOVRefOrientation;

    try
    {
        mitk::SetRegVisSettings(this->m_spSelectedRegNode, settings);
    }
    catch (const mitk::InvalidRegVisSettingsException& e)
    {
        this->Error(QString::fromStdString(e.GetDescription()));
        return false;
    }

    return true;
}

void QmitkMatchPointRegistrationVisualizer::LoadStateFromNode()
{
    if (this->m_spSelectedRegNode.IsNull())
    {
        return;
    }

    if (!mitk::HasRegVisProperties(this->m_spSelectedRegNode))
    {
        m_FOVRefOrientation.SetIdentity();
        this->UpdateOrientationMatrixWidget();
        this->Error(QStringLiteral("Cannot configure plugin controls correctly. The visualization properties of the registration node are not correctly defined."));
        return;
    }

    const auto settings = mitk::GetRegVisSettings(this->m_spSelectedRegNode);
    const auto toQColor = [](const mitk::Color& color)
    {
        QColor result;
        result.setRgbF(color[0], color[1], color[2]);
        return result;
    };

    this->m_Controls->m_comboDirection->setCurrentIndex(mitk::MappingDirection::Direct == settings.m_Direction ? 0 : 1);

    const bool gridActive = settings.m_Style.has_value() && mitk::RegVisStyle::Grid == *settings.m_Style;
    this->m_Controls->m_pbStyleGrid->setChecked(gridActive);
    this->m_Controls->tabGrid->setEnabled(gridActive);
    this->m_Controls->m_pbStyleGlyph->setChecked(settings.m_Style.has_value() && mitk::RegVisStyle::Glyph == *settings.m_Style);
    this->m_Controls->m_pbStylePoints->setChecked(false);

    ///////////////////////////////////////////////////////
    //visualization
    this->m_Controls->radioColorUni->setChecked(mitk::RegVisColorStyle::Uniform == settings.m_ColorStyle);
    this->m_Controls->radioColorVecMag->setChecked(mitk::RegVisColorStyle::Magnitude == settings.m_ColorStyle);

    this->m_Controls->btnUniColor->setColor(toQColor(settings.m_UniformColor));
    this->m_Controls->btnVecMagColorNeg->setColor(toQColor(settings.m_MagnitudeColors[0].m_Color));
    this->m_Controls->btnVecMagColorSmall->setColor(toQColor(settings.m_MagnitudeColors[1].m_Color));
    this->m_Controls->btnVecMagColorMedium->setColor(toQColor(settings.m_MagnitudeColors[2].m_Color));
    this->m_Controls->btnVecMagColorLarge->setColor(toQColor(settings.m_MagnitudeColors[3].m_Color));

    this->m_Controls->sbVecMagSmall->setValue(settings.m_MagnitudeColors[1].m_Magnitude);
    this->m_Controls->sbVecMagMedium->setValue(settings.m_MagnitudeColors[2].m_Magnitude);
    this->m_Controls->sbVecMagLarge->setValue(settings.m_MagnitudeColors[3].m_Magnitude);

    this->m_Controls->cbVevMagInterlolate->setChecked(settings.m_InterpolateColors);

    ///////////////////////////////////////////////////////
    //Grid general
    this->m_Controls->m_groupShowStartGrid->setChecked(settings.m_ShowStartGrid);
    this->m_Controls->m_sbGridFrequency->setValue(settings.m_GridFrequency);
    this->m_Controls->btnStartGridColor->setColor(toQColor(settings.m_StartGridColor));

    ///////////////////////////////////////////////////////
    //FOV
    const auto& fov = settings.m_FieldOfView;
    this->m_Controls->m_sbFOVSizeX->setValue(fov.m_Size[0]);
    this->m_Controls->m_sbFOVSizeY->setValue(fov.m_Size[1]);
    this->m_Controls->m_sbFOVSizeZ->setValue(fov.m_Size[2]);
    this->m_Controls->m_sbGridSpX->setValue(fov.m_Spacing[0]);
    this->m_Controls->m_sbGridSpY->setValue(fov.m_Spacing[1]);
    this->m_Controls->m_sbGridSpZ->setValue(fov.m_Spacing[2]);
    this->m_Controls->m_sbFOVOriginX->setValue(fov.m_Origin[0]);
    this->m_Controls->m_sbFOVOriginY->setValue(fov.m_Origin[1]);
    this->m_Controls->m_sbFOVOriginZ->setValue(fov.m_Origin[2]);
    m_FOVRefOrientation = fov.m_Orientation;

    this->UpdateOrientationMatrixWidget();
}

void QmitkMatchPointRegistrationVisualizer::CheckAndSetDefaultFOVRef()
{
    //check if node has a default reference node.
    mitk::DataNode::Pointer defaultRef = this->GetRefNodeOfReg(
        this->m_Controls->m_comboDirection->currentIndex() ==
        1); //direction value 1 = show inverse mapping -> we need the target image used for the registration.

    //if there is a default node and no m_spSelectedFOVRefNode is set -> set default node and transfer values
    if (defaultRef.IsNotNull() && this->m_spSelectedFOVRefNode.IsNull())
    {
      //there is a default ref and no ref lock -> select default ref and transfer its values
      this->m_spSelectedFOVRefNode = defaultRef;
      QmitkSingleNodeSelectionWidget::NodeList selection({ defaultRef });
      this->m_Controls->fovReferenceNodeSelector->SetCurrentSelection(selection);
      this->m_Controls->m_checkUseRefSize->setChecked(true);
      this->m_Controls->m_checkUseRefOrigin->setChecked(true);
      this->m_Controls->m_checkUseRefSpacing->setChecked(true);
      this->m_Controls->m_checkUseRefOrientation->setChecked(true);
    }

    if (this->m_spSelectedFOVRefNode.IsNotNull())
    {
      //auto transfer values
      this->TransferFOVRefGeometry();
    }
}

void QmitkMatchPointRegistrationVisualizer::OnNodeSelectionChanged(QList<mitk::DataNode::Pointer> /*nodes*/)
{
  this->CheckInputs();
  this->LoadStateFromNode();
  this->CheckAndSetDefaultFOVRef();
  this->ConfigureVisualizationControls();
}

void QmitkMatchPointRegistrationVisualizer::ActualizeRegInfo(mitk::MAPRegistrationWrapper*
    currentReg)
{
    std::stringstream descriptionString;

    m_Controls->m_teRegInfo->clear();

    if (currentReg)
    {
        descriptionString << "Moving dimension: " << currentReg->GetMovingDimensions() << "<br/>";
        descriptionString << "Target dimension: " << currentReg->GetTargetDimensions() << "<br/>";
        descriptionString << "Limited moving representation: " <<
            currentReg->HasLimitedMovingRepresentation() << "<br/>";
        descriptionString << "Limited target representation: " <<
            currentReg->HasLimitedTargetRepresentation() << "<br/>";

        mitk::MAPRegistrationWrapper::TagMapType tagMap = currentReg->GetTags();

        descriptionString << "<br/><b>Tags:</b><br/>";

        for (mitk::MAPRegistrationWrapper::TagMapType::const_iterator pos = tagMap.begin();
            pos != tagMap.end(); ++pos)
        {
            descriptionString << pos->first << " : " << pos->second << "<br/>";
        }
    }
    else
    {
        descriptionString << "<font color='red'>no registration selected!</font>";
    }

    m_Controls->m_teRegInfo->insertHtml(QString::fromStdString(descriptionString.str()));

}

void QmitkMatchPointRegistrationVisualizer::OnDirectionChanged(int)
{
    this->CheckAndSetDefaultFOVRef();
    this->ConfigureVisualizationControls();
}

void QmitkMatchPointRegistrationVisualizer::OnUpdateBtnPushed()
{
    if (!this->StoreStateInNode())
    {
        return;
    }

    mitk::Geometry3D::Pointer gridDesc;
    unsigned int gridFrequ = 5;

    mitk::GetGridGeometryFromNode(this->m_spSelectedRegNode, gridDesc, gridFrequ);

    this->GetCurrentRegistration()->SetGeometry(gridDesc);
    mitk::RenderingManager::GetInstance()->ForceImmediateUpdateAll();
}

void QmitkMatchPointRegistrationVisualizer::OnStyleButtonPushed()
{

}

void QmitkMatchPointRegistrationVisualizer::OnColorInterpolationChecked(bool checked)
{
    if (checked)
    {
        this->m_Controls->labelVecMagSmall->setText(QStringLiteral("="));
        this->m_Controls->labelVecMagMedium->setText(QStringLiteral("="));
        this->m_Controls->labelVecMagLarge->setText(QStringLiteral("="));
    }
    else
    {
        this->m_Controls->labelVecMagSmall->setText(QStringLiteral(">"));
        this->m_Controls->labelVecMagMedium->setText(QStringLiteral(">"));
        this->m_Controls->labelVecMagLarge->setText(QStringLiteral(">"));
    }
}

void QmitkMatchPointRegistrationVisualizer::TransferFOVRefGeometry()
{
    if (this->m_spSelectedFOVRefNode.IsNotNull())
    {
        assert(this->m_spSelectedFOVRefNode->GetData());
        assert(this->m_spSelectedFOVRefNode->GetData()->GetGeometry());

        const auto fov = mitk::DeriveRegVisFieldOfView(this->m_spSelectedFOVRefNode->GetData()->GetUpdatedGeometry());

        if (this->m_Controls->m_checkUseRefSize->isChecked())
        {
            this->m_Controls->m_sbFOVSizeX->setValue(fov.m_Size[0]);
            this->m_Controls->m_sbFOVSizeY->setValue(fov.m_Size[1]);
            this->m_Controls->m_sbFOVSizeZ->setValue(fov.m_Size[2]);
        }

        if (this->m_Controls->m_checkUseRefSpacing->isChecked())
        {
            this->m_Controls->m_sbGridSpX->setValue(fov.m_Spacing[0]);
            this->m_Controls->m_sbGridSpY->setValue(fov.m_Spacing[1]);
            this->m_Controls->m_sbGridSpZ->setValue(fov.m_Spacing[2]);
        }

        if (this->m_Controls->m_checkUseRefOrigin->isChecked())
        {
            this->m_Controls->m_sbFOVOriginX->setValue(fov.m_Origin[0]);
            this->m_Controls->m_sbFOVOriginY->setValue(fov.m_Origin[1]);
            this->m_Controls->m_sbFOVOriginZ->setValue(fov.m_Origin[2]);
        }

        if (this->m_Controls->m_checkUseRefOrientation->isChecked())
        {
            this->m_FOVRefOrientation = fov.m_Orientation;
            this->UpdateOrientationMatrixWidget();
        }

    }
}

void QmitkMatchPointRegistrationVisualizer::UpdateOrientationMatrixWidget()
{
    for (unsigned int r = 0; r < 3; ++r)
    {
        for (unsigned int c = 0; c < 3; ++c)
        {
            this->m_Controls->m_tableOrientation->item(r,
                c)->setText(QString::number(this->m_FOVRefOrientation.GetVnlMatrix().get(r, c)));
        }
    }
}

void QmitkMatchPointRegistrationVisualizer::InitRegNode()
{
    if (this->m_spSelectedRegNode.IsNotNull())
    {
        mitk::InitializeRegVisProperties(this->m_spSelectedRegNode);
    }
}
