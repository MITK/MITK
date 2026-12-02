/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkWidgetInspector_h
#define QmitkWidgetInspector_h

#include <MitkGuiTestingExports.h>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <map>
#include <vector>

class QMenu;

/**
 * \brief Describes the widgets of the application as text and finds them again.
 *
 * Widgets get short ids that stay the same for as long as the widget lives,
 * so a client can act on a widget it saw in an earlier listing. Only visible
 * widgets are described. A listing has one line per widget:
 * [id] kind "label" value and state.
 *
 * Use only in the GUI thread.
 */
class MITKGUITESTING_EXPORT QmitkWidgetInspector
{
public:
  QmitkWidgetInspector();

  /**
   * \brief The main window, dialogs, menus and other popups, tool bars, tab
   *        groups of views, and render windows. Windows come with the
   *        position and size of their frame.
   */
  QString DescribeWorkbench();

  /** \brief The widgets inside the given one, as an indented list. */
  QString DescribeTree(QWidget* root);

  /** \brief One line: id, kind, label, and state. */
  QString Describe(QWidget* widget);

  /** \brief The ids and one-line descriptions of everything inside the given widget. */
  std::map<int, QString> Snapshot(QWidget* root);

  /**
   * \brief The visible top-level windows other than the main window: dialogs,
   *        and popups like menus, open dropdowns, completers and tool tip windows.
   */
  std::vector<QWidget*> GetDialogs() const;

  /** \brief The widget with the given id, or nullptr if it is gone or hidden. */
  QWidget* Find(int id) const;

  int GetId(QWidget* widget);

  /** \brief The visible main window of the application, or nullptr. */
  static QWidget* GetMainWindow();

  /**
   * \brief The text as a control shows it that marks a mnemonic with "&":
   *        "&Open" reads "Open", "Feedback && Contribution" reads
   *        "Feedback & Contribution".
   */
  static QString StripMnemonic(const QString& text);

  /** \brief The text that rich text like that of a label or tool tip shows; plain text as it is. */
  static QString GetPlainText(const QString& text);

private:
  void DescribeMenu(QMenu* menu, QStringList& lines, int& budget);
  void DescribeTree(QWidget* widget, int depth, QStringList& lines, int& budget);

  std::map<int, QPointer<QWidget>> m_Widgets;
  QHash<const QWidget*, int> m_Ids;
  int m_NextId;

  /** Scopes the connections that forget destroyed widgets; last, so it goes first. */
  QObject m_Context;
};

#endif
