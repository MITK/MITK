/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkExtDefaultPerspective.h"

#include <mitkWorkbenchUtil.h>

#include <berryIViewLayout.h>
#include <berryIWorkbench.h>
#include <berryIWorkbenchWindow.h>
#include <berryPlatformUI.h>
#include <berryShell.h>

#include <QMainWindow>

#include <algorithm>

namespace
{
  constexpr double LEFT_COLUMN_WIDTH = 24.0;
  constexpr double RIGHT_COLUMN_WIDTH = 30.0;

  // Upper bounds, as shares of the width that is left for a column, so that
  // small windows keep room for the display.
  constexpr float MAX_LEFT_COLUMN_SHARE = 0.21f;
  constexpr float MAX_RIGHT_COLUMN_SHARE = 0.38f;

  struct WindowMetrics
  {
    double Width = 0.0;
    double FontHeight = 0.0;
  };

  // Measures the window that the layout is created for. On the first start,
  // it is not active yet, but already has its initial size.
  WindowMetrics MeasureWindow()
  {
    const auto* workbench = berry::PlatformUI::GetWorkbench();
    auto window = workbench->GetActiveWorkbenchWindow();

    if (window.IsNull())
    {
      const auto windows = workbench->GetWorkbenchWindows();

      if (windows.isEmpty())
        return {};

      window = windows.front();
    }

    const auto* control = window->GetShell()->GetControl();
    control->ensurePolished();

    // Tool bars docked at the sides are not part of the page.
    const auto* mainWindow = qobject_cast<const QMainWindow*>(control);
    const auto* page = mainWindow != nullptr && mainWindow->centralWidget() != nullptr
      ? mainWindow->centralWidget()
      : control;

    return { static_cast<double>(page->width()), static_cast<double>(control->fontMetrics().height()) };
  }

  // Without a width to measure against, the bound serves as a plain ratio.
  float GetColumnShare(double columnWidth, double fontHeight, double availableWidth, float maxShare)
  {
    if (availableWidth <= 0.0)
      return maxShare;

    return std::min(maxShare, static_cast<float>(columnWidth * fontHeight / availableWidth));
  }
}

QmitkExtDefaultPerspective::QmitkExtDefaultPerspective()
{
}

void QmitkExtDefaultPerspective::CreateInitialLayout(berry::IPageLayout::Pointer layout)
{
  const QString editorArea = layout->GetEditorArea();

  // BlueBerry turns each ratio into pixels once, against the current size of
  // the window, and gives every later change of its width to the editor area.
  // Ratios derived from the current width thus keep the columns at their
  // widths in any window.
  const auto window = MeasureWindow();
  const auto leftShare = GetColumnShare(LEFT_COLUMN_WIDTH, window.FontHeight, window.Width, MAX_LEFT_COLUMN_SHARE);

  berry::IFolderLayout::Pointer leftFolder;

  if (mitk::WorkbenchUtil::IsViewAvailable("org.mitk.views.datamanager"))
  {
    leftFolder = layout->CreateFolder("left", berry::IPageLayout::LEFT, leftShare, editorArea);
    leftFolder->AddView("org.mitk.views.datamanager");
    layout->GetViewLayout("org.mitk.views.datamanager")->SetCloseable(false);
  }

  const auto bottomLeftViews = mitk::WorkbenchUtil::FilterAvailableViewIds(
    { "org.mitk.views.imagenavigator", "org.mitk.views.pixelvalue" });

  berry::IFolderLayout::Pointer bottomLeftFolder;

  if (!bottomLeftViews.isEmpty())
  {
    // Anchored on the folder ID instead of on the Data Manager, so it keeps resolving
    // when the Data Manager is not part of the build. Without a folder above it, this
    // becomes the left column itself.
    bottomLeftFolder = leftFolder.IsNotNull()
      ? layout->CreateFolder("bottomleft", berry::IPageLayout::BOTTOM, 0.72f, "left")
      : layout->CreateFolder("bottomleft", berry::IPageLayout::LEFT, leftShare, editorArea);

    for (const auto& viewId : bottomLeftViews)
      bottomLeftFolder->AddView(viewId);
  }

  // A placeholder only reserves the spot a view takes once it is opened, so it has to
  // join a folder that holds views of its own. A folder is laid out whether or not it
  // has content, so one created for nothing but a placeholder leaves an empty panel.
  const auto helpIndexHost = leftFolder.IsNotNull() ? leftFolder : bottomLeftFolder;

  if (helpIndexHost.IsNotNull() && mitk::WorkbenchUtil::IsViewAvailable("org.blueberry.views.helpindex"))
    helpIndexHost->AddPlaceholder("org.blueberry.views.helpindex");

  if (leftFolder.IsNotNull() && mitk::WorkbenchUtil::IsViewAvailable("org.mitk.views.agent"))
    leftFolder->AddPlaceholder("org.mitk.views.agent");

  if (mitk::WorkbenchUtil::IsViewAvailable("org.mitk.views.viewnavigator"))
  {
    const auto hasLeftColumn = leftFolder.IsNotNull() || bottomLeftFolder.IsNotNull();
    const auto remainingWidth = hasLeftColumn ? window.Width * (1.0 - leftShare) : window.Width;
    const auto rightShare = GetColumnShare(RIGHT_COLUMN_WIDTH, window.FontHeight, remainingWidth, MAX_RIGHT_COLUMN_SHARE);

    // The ratio is the share of the editor area, which the view splits.
    layout->AddView("org.mitk.views.viewnavigator", berry::IPageLayout::RIGHT, 1.0f - rightShare, editorArea);
  }

  const auto bottomViews = mitk::WorkbenchUtil::FilterAvailableViewIds(
    { "org.blueberry.views.logview", "org.mitk.views.modules", "org.mitk.views.pythonenvironments" });

  if (!bottomViews.isEmpty())
  {
    auto bottomFolder = layout->CreatePlaceholderFolder("bottom", berry::IPageLayout::BOTTOM, 0.7f, editorArea);

    for (const auto& viewId : bottomViews)
      bottomFolder->AddPlaceholder(viewId);
  }
}
