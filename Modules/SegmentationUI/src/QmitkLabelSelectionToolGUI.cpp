/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLabelSelectionToolGUI.h>

#include <QmitkFloatingTextPopup.h>

#include <mitkLabelSelectionTool.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkLabelSetImage.h>

#include <ui_QmitkLabelSelectionToolGUIControls.h>

#include <QTabWidget>

namespace
{
  /** Whether the widget is in the current page of the nearest tab widget around it. Without a tab
   * widget around it, it counts as current. */
  bool IsInCurrentTab(const QWidget* widget)
  {
    for (auto* ancestor = widget->parentWidget(); nullptr != ancestor; ancestor = ancestor->parentWidget())
    {
      if (const auto* tabWidget = qobject_cast<const QTabWidget*>(ancestor); nullptr != tabWidget)
        return nullptr != tabWidget->currentWidget() && tabWidget->currentWidget()->isAncestorOf(widget);
    }

    return true;
  }
}

MITK_TOOL_GUI_MACRO(MITKSEGMENTATIONUI_EXPORT, QmitkLabelSelectionToolGUI, "")

QmitkLabelSelectionToolGUI::QmitkLabelSelectionToolGUI() : QmitkToolGUI(),
  m_Controls(std::make_unique<Ui::QmitkLabelSelectionToolGUIControls>()),
  m_FloatingPopup(std::make_unique<QmitkFloatingTextPopup>())
{
  m_Controls->setupUi(this);

  connect(m_Controls->m_OnlyActiveGroupCheck, &QCheckBox::checkStateChanged, this, &QmitkLabelSelectionToolGUI::OnCheckChanged);

  connect(this, &QmitkLabelSelectionToolGUI::NewToolAssociated, this, &QmitkLabelSelectionToolGUI::OnNewToolAssociated);

  if (auto activeWindow = qApp->activeWindow(); activeWindow != nullptr)
    activeWindow->installEventFilter(this);

  m_FloatingPopup->SetOpacity(100);
  m_FloatingPopup->SetEnabled(false);

  this->OnIndicatedLabelsChanged();
}

bool QmitkLabelSelectionToolGUI::eventFilter(QObject* object, QEvent* event)
{
  if (event->type() == QEvent::Enter)
  {
    this->OnIndicatedLabelsChanged();
  }
  else if (event->type() == QEvent::Leave)
  {
    m_FloatingPopup->SetEnabled(false);
  }

  return QmitkToolGUI::eventFilter(object, event);
}

QmitkLabelSelectionToolGUI::~QmitkLabelSelectionToolGUI()
{
  if (auto activeWindow = qApp->activeWindow(); activeWindow != nullptr)
    activeWindow->removeEventFilter(this);

  if (m_LabelSelectionTool.IsNotNull())
  {
    m_LabelSelectionTool->IndicatedLabelsChanged -=
      mitk::MessageDelegate<QmitkLabelSelectionToolGUI>(this, &QmitkLabelSelectionToolGUI::OnIndicatedLabelsChanged);
  }

}

void QmitkLabelSelectionToolGUI::OnNewToolAssociated(mitk::Tool *tool)
{
  if (m_LabelSelectionTool.IsNotNull())
  {
    m_LabelSelectionTool->IndicatedLabelsChanged -=
      mitk::MessageDelegate<QmitkLabelSelectionToolGUI>(this, &QmitkLabelSelectionToolGUI::OnIndicatedLabelsChanged);
  }

  m_LabelSelectionTool = dynamic_cast<mitk::LabelSelectionTool *>(tool);

  if (m_LabelSelectionTool.IsNotNull())
  {
    m_LabelSelectionTool->IndicatedLabelsChanged +=
      mitk::MessageDelegate<QmitkLabelSelectionToolGUI>(this, &QmitkLabelSelectionToolGUI::OnIndicatedLabelsChanged);

    this->UpdateOnlyActiveGroupCheck();
  }
}

void QmitkLabelSelectionToolGUI::UpdateOnlyActiveGroupCheck()
{
  if (m_LabelSelectionTool.IsNull())
    return;

  m_InternalEventCall = true;
  m_Controls->m_OnlyActiveGroupCheck->setChecked(m_LabelSelectionTool->GetCheckOnlyActiveGroup());
  m_InternalEventCall = false;
}

void QmitkLabelSelectionToolGUI::showEvent(QShowEvent* event)
{
  QmitkToolGUI::showEvent(event);

  // The tool is offered in more than one tool box, each with a GUI of its own. The other GUI may
  // have changed the setting while this one was hidden.
  this->UpdateOnlyActiveGroupCheck();
}

void QmitkLabelSelectionToolGUI::hideEvent(QHideEvent* event)
{
  m_FloatingPopup->SetEnabled(false);
  QmitkToolGUI::hideEvent(event);
}

void QmitkLabelSelectionToolGUI::OnIndicatedLabelsChanged()
{
  if (m_LabelSelectionTool.IsNotNull())
  {
    mitk::MultiLabelSegmentation::LabelValueVectorType labels = m_LabelSelectionTool->GetIndicatedLabels();
    auto segmentation = m_LabelSelectionTool->GetWorkingData();
    if (nullptr != segmentation)
    {
      QString content;

      for (auto it = labels.crbegin(); it != labels.crend(); ++it)
      {
        content.append("<p><b>\n");
        content.append(QString::fromStdString(mitk::LabelSetImageHelper::CreateHTMLLabelName(segmentation->GetLabel(*it), segmentation)));
        content.append("</b><br/>\n");
        content.append(QString::fromStdString(mitk::LabelSetImageHelper::CreateHTMLLabelDetails(segmentation->GetLabel(*it), segmentation)));
        content.append("</p>\n");
      }

      m_FloatingPopup->SetHtmlContent(content);
    }

    // The tool is offered in more than one tool box, each in a tab with a GUI of its own. Only the GUI
    // in the current tab shows the popup, also while the whole view is hidden and the tool still runs.
    m_FloatingPopup->SetEnabled(!labels.empty() && IsInCurrentTab(this));
  }
  else
  {
    m_FloatingPopup->SetEnabled(false);
  }
}

void QmitkLabelSelectionToolGUI::OnCheckChanged(Qt::CheckState /*current*/)
{
  if (m_InternalEventCall)
    return;

  if (m_LabelSelectionTool.IsNotNull())
  {
    m_LabelSelectionTool->SetCheckOnlyActiveGroup(m_Controls->m_OnlyActiveGroupCheck->isChecked());
  }
}
