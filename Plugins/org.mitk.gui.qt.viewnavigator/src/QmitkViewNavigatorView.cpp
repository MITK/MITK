/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkViewNavigatorView.h"

#include "QmitkCategoryItem.h"
#include "QmitkViewItem.h"
#include "QmitkViewModel.h"
#include "QmitkViewProxyModel.h"

#include <QmitkApplicationConstants.h>

#include <mitkCoreServices.h>
#include <mitkIPreferencesService.h>
#include <mitkIPreferences.h>

#include <berryUIException.h>

#include <QStyledItemDelegate>

#include <ui_QmitkViewNavigatorView.h>

namespace
{
  /** \brief Shows the category rows (the top level) in a larger font than the view rows.
   *
   * The size derives from the font of the tree view, which follows the workbench style
   * sheet. The default font of a QStandardItem is the application font instead, which
   * the style sheet does not change.
   */
  class QmitkCategoryFontDelegate : public QStyledItemDelegate
  {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

  protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
    {
      QStyledItemDelegate::initStyleOption(option, index);

      if (index.parent().isValid())
        return;

      constexpr double scale = 1.25;

      if (option->font.pixelSize() > 0)
      {
        option->font.setPixelSize(qRound(option->font.pixelSize() * scale));
      }
      else
      {
        option->font.setPointSizeF(option->font.pointSizeF() * scale);
      }

      option->fontMetrics = QFontMetrics(option->font);
    }
  };
}

QmitkViewNavigatorView::QmitkViewNavigatorView()
  : m_Ui(std::make_unique<Ui::QmitkViewNavigatorView>()),
    m_Model(nullptr),
    m_ProxyModel(nullptr)
{
}

QmitkViewNavigatorView::~QmitkViewNavigatorView()
{
  this->GetPartService()->RemovePartListener(this);
}

void QmitkViewNavigatorView::CreateQtPartControl(QWidget* parent)
{
  m_Ui->setupUi(parent);

  m_Model = new QmitkViewModel(parent);

  m_ProxyModel = new QmitkViewProxyModel(parent);
  m_ProxyModel->setSourceModel(m_Model);
  m_ProxyModel->sort(0);

  m_Ui->viewTreeView->setModel(m_ProxyModel);
  m_Ui->viewTreeView->setItemDelegate(new QmitkCategoryFontDelegate(m_Ui->viewTreeView));

  connect(m_Ui->filterLineEdit, &QLineEdit::textChanged, this, &QmitkViewNavigatorView::OnFilterTextChanged);
  connect(m_Ui->viewTreeView, &QTreeView::doubleClicked, this, &QmitkViewNavigatorView::OnItemDoubleClicked);

  this->GetPartService()->AddPartListener(this); // The part service is not available earlier (e.g. in the constructor).
}

void QmitkViewNavigatorView::SetFocus()
{
  m_Ui->filterLineEdit->setFocus();
}

mitk::IPreferences* QmitkViewNavigatorView::GetPreferences() const
{
  auto prefService = mitk::CoreServices::GetPreferencesService();
  return prefService->GetSystemPreferences()->Node(QmitkApplicationConstants::TOOL_BARS_PREFERENCES);
}

void QmitkViewNavigatorView::OnPreferencesChanged(const mitk::IPreferences* prefs)
{
  for (const auto& category : prefs->Keys())
  {
    if (auto* categoryItem = m_Model->GetCategoryItem(QString::fromStdString(category)); categoryItem != nullptr)
      categoryItem->SetVisible(prefs->GetBool(category, true));
  }

  m_Ui->viewTreeView->expandAll();
}

berry::IWorkbenchPage* QmitkViewNavigatorView::GetActivePage() const
{
  if (auto site = this->GetSite(); site.IsNotNull())
  {
    if (auto workbenchWindow = site->GetWorkbenchWindow(); workbenchWindow.IsNotNull())
      return workbenchWindow->GetActivePage().GetPointer();
  }

  return nullptr;
}

berry::IPartService* QmitkViewNavigatorView::GetPartService() const
{
  if (auto site = this->GetSite(); site.IsNotNull())
  {
    if (auto workbenchWindow = site->GetWorkbenchWindow(); workbenchWindow.IsNotNull())
      return workbenchWindow->GetPartService();
  }

  return nullptr;
}

void QmitkViewNavigatorView::OnFilterTextChanged(const QString& filter)
{
  m_ProxyModel->setFilterFixedString(filter);
  m_Ui->viewTreeView->expandAll();
}

void QmitkViewNavigatorView::OnItemDoubleClicked(const QModelIndex& index)
{
  auto viewItem = dynamic_cast<QmitkViewItem*>(m_Model->itemFromIndex(m_ProxyModel->mapToSource(index)));

  if (viewItem != nullptr)
  {
    if (auto activePage = this->GetActivePage(); activePage != nullptr)
    {
      try
      {
        activePage->ShowView(viewItem->data().toString());
      }
      catch (const berry::PartInitException& e)
      {
        MITK_ERROR << e.what();
      }
    }
  }
}

berry::IPartListener::Events::Types QmitkViewNavigatorView::GetPartEventTypes() const
{
  return Events::OPENED | Events::CLOSED;
}

void QmitkViewNavigatorView::PartOpened(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  if (partRef->GetId() != "org.mitk.views.viewnavigator")
  {
    auto viewItem = m_Model->GetViewItemFromId(partRef->GetId());

    if (viewItem != nullptr)
      viewItem->SetBoldFont(true);
  }
  else if (auto activePage = this->GetActivePage(); activePage != nullptr)
  {
    // The active page is not available during view initialization. Hence, we hook
    // into PartOpened() for the View Navigator itself, which is called shortly after,
    // to initialize the state of all views.

    for (const auto& viewRef : activePage->GetViewReferences())
    {
      auto viewItem = m_Model->GetViewItemFromId(viewRef->GetId());

      if (viewItem != nullptr)
        viewItem->SetBoldFont(true);
    }
  }
}

void QmitkViewNavigatorView::PartClosed(const berry::IWorkbenchPartReference::Pointer& partRef)
{
  auto viewItem = m_Model->GetViewItemFromId(partRef->GetId());

  if (viewItem != nullptr)
    viewItem->SetBoldFont(false);
}
