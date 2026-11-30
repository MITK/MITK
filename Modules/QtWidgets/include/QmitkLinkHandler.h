/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLinkHandler_h
#define QmitkLinkHandler_h

#include <MitkQtWidgetsExports.h>

#include <QHash>
#include <QObject>
#include <QString>

#include <functional>

class QUrl;

/**
 * \ingroup QmitkModule
 * \brief Opens links of the "mitk" scheme within the application.
 *
 * A link like "mitk:preferences/org.mitk.views.segmentation" names a route,
 * "preferences", and passes the rest of its path to it as argument. Whoever
 * can open such links adds a route for them. QDesktopServices::openUrl() hands
 * all links of the scheme to this handler, and so do labels that open external
 * links. The route opens these links after the call returned. Open() opens a
 * link right away instead. A link that no route opens is logged instead of
 * being passed to the operating system.
 *
 * The MITK applications have the routes "preferences", whose argument is the
 * ID of a preference page, and "welcome", whose argument names a page of the
 * welcome screen.
 */
class MITKQTWIDGETS_EXPORT QmitkLinkHandler : public QObject
{
  Q_OBJECT

public:
  /** \brief Opens a link with the given argument and tells whether it could. */
  using Route = std::function<bool(const QString& argument)>;

  /** \brief Replaces a route of the same name. */
  static void AddRoute(const QString& name, const Route& route);

  static void RemoveRoute(const QString& name);

  /** \brief Takes over the links of the scheme, which the module activator does. */
  static void Install();

  static void Uninstall();

  /**
   * \brief Opens a link of the scheme, or logs why it could not.
   *
   * Returns once the route did, for example after a modal dialog that it
   * opened was closed.
   */
  static void Open(const QUrl& url);

private:
  QmitkLinkHandler() = default;

  /**
   * \brief Opens a link that QDesktopServices::openUrl() handed over, once that call returned.
   *
   * QDesktopServices::openUrl() passes every link to the operating system while
   * a handler runs, so a link in a dialog of a route would not reach its route.
   */
  Q_INVOKABLE void OpenLater(const QUrl& url) const;

  static QmitkLinkHandler* GetInstance();

  QHash<QString, Route> m_Routes;
};

#endif
