/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackCellNotices.h>

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>

#include <set>

QmitkLongiTrackCellNotices::QmitkLongiTrackCellNotices(QmitkMxNMultiWidget* display, QObject* parent)
  : QObject(parent),
    m_Display(display)
{
  // A new layout rebuilds the cells, and the notices went with them.
  connect(display, &QmitkMxNMultiWidget::LayoutChanged, this, &QmitkLongiTrackCellNotices::Apply);
}

QmitkLongiTrackCellNotices::~QmitkLongiTrackCellNotices()
{
  for (auto& [windowId, widget] : m_Widgets)
    delete widget;
}

void QmitkLongiTrackCellNotices::SetNotices(const std::vector<WindowNotice>& notices)
{
  m_Notices = notices;
  this->Apply();
}

QmitkLongiTrackCellNotice* QmitkLongiTrackCellNotices::GetNoticeWidget(const QString& windowId) const
{
  const auto found = m_Widgets.find(windowId);
  if (m_Widgets.end() == found || nullptr == found->second || found->second->parentWidget() != this->RenderWindowOf(windowId))
    return nullptr;

  return found->second;
}

QmitkRenderWindow* QmitkLongiTrackCellNotices::RenderWindowOf(const QString& windowId) const
{
  return nullptr != m_Display ? m_Display->GetRenderWindow(windowId) : nullptr;
}

void QmitkLongiTrackCellNotices::Apply()
{
  std::set<QString> shown;

  for (const auto& notice : m_Notices)
  {
    auto* renderWindow = this->RenderWindowOf(notice.WindowId);
    if (nullptr == renderWindow || (notice.Text.isEmpty() && !notice.Veiled))
      continue;

    // Window ids are reused across layouts, and an old cell can outlive the
    // layout that replaced it: a widget counts only in the render window the
    // display gives for its id now.
    auto& widget = m_Widgets[notice.WindowId];
    if (nullptr != widget && widget->parentWidget() != renderWindow)
      delete widget;

    if (nullptr == widget)
      widget = new QmitkLongiTrackCellNotice(renderWindow);

    // Both return early on unchanged values: the case changes on every move of a point drag.
    widget->SetNotice(notice.Text, notice.Color);
    widget->SetVeiled(notice.Veiled);
    shown.insert(notice.WindowId);
  }

  for (auto it = m_Widgets.begin(); it != m_Widgets.end();)
  {
    if (0 != shown.count(it->first))
    {
      ++it;
      continue;
    }

    delete it->second;
    it = m_Widgets.erase(it);
  }
}
