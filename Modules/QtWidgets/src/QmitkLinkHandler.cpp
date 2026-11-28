/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLinkHandler.h>

#include <mitkLog.h>

#include <QDesktopServices>
#include <QTimer>
#include <QUrl>

namespace
{
  // Constant-initialized, since the module activator calls Install() during
  // the static initialization of the module, possibly before a QString of this
  // file would be constructed.
  constexpr const char* Scheme = "mitk";
}

void QmitkLinkHandler::AddRoute(const QString& name, const Route& route)
{
  GetInstance()->m_Routes.insert(name, route);
}

void QmitkLinkHandler::RemoveRoute(const QString& name)
{
  GetInstance()->m_Routes.remove(name);
}

void QmitkLinkHandler::Install()
{
  QDesktopServices::setUrlHandler(Scheme, GetInstance(), "OpenLater");
}

void QmitkLinkHandler::Uninstall()
{
  QDesktopServices::unsetUrlHandler(Scheme);
}

void QmitkLinkHandler::Open(const QUrl& url)
{
  const auto path = url.path();
  const auto separator = path.indexOf('/');
  const auto name = path.left(separator);
  const auto argument = separator != -1 ? path.mid(separator + 1) : QString();

  const auto& routes = GetInstance()->m_Routes;
  const auto route = routes.find(name);

  if (route == routes.end())
  {
    MITK_WARN << "No route opens the link \"" << url.toString().toStdString() << "\".";
    return;
  }

  // A copy, since the routes may change while a dialog of this one is open.
  const auto open = *route;

  if (!open(argument))
    MITK_WARN << "The link \"" << url.toString().toStdString() << "\" could not be opened.";
}

void QmitkLinkHandler::OpenLater(const QUrl& url) const
{
  QTimer::singleShot(0, this, [url]() { Open(url); });
}

QmitkLinkHandler* QmitkLinkHandler::GetInstance()
{
  static QmitkLinkHandler instance;
  return &instance;
}
