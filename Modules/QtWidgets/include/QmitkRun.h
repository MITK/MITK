/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRun_h
#define QmitkRun_h

#include <MitkQtWidgetsExports.h>

#include <QString>

#include <functional>
#include <utility>
#include <vector>

class QWidget;

namespace mitk
{
  class BaseData;
}

/** \brief Keeps the event loop turning until the given condition holds.
 *
 * For waiting out a task that this thread may itself be needed for:
 * mitk::StandaloneDataStorage hands its mutations to the thread that owns it,
 * so a wait that stops processing events deadlocks against its own worker.
 *
 * \param[in] done Polled until it returns true.
 */
MITKQTWIDGETS_EXPORT void QmitkProcessEventsUntil(const std::function<bool()>& done);

/** \brief Whether this thread waits for a task of QmitkRunAsyncBlocking() or
 *         QmitkRunWithInputBlocked().
 *
 * The event loop keeps turning during the wait, while the task reads or writes
 * data, a save for example. What was posted to this thread and changes data,
 * like the result of a computation that ended meanwhile, can ask this first
 * and run once the task has ended.
 */
MITKQTWIDGETS_EXPORT bool QmitkIsWaitingForBlockingTask();

/** \brief Runs a long task in a background thread while keeping the UI responsive.
 *
 * The function blocks until the task finishes, but keeps processing events, so
 * that the UI does not freeze and the data storage can still hand the task the
 * part of its work that has to run on this thread.
 *
 * While the task is running, a QProgressDialog is shown with a delay of 250ms.
 *
 * Exceptions are caught in the background thread and rethrown in the calling thread.
 *
 * \param[in] parent Parent of the progress dialog, usually the window() of the
 *        calling widget, so the dialog is placed over it.
 * \param[in] title Window title of the progress dialog.
 * \param[in] label Text of the progress dialog, saying what the task does.
 * \param[in] task Runs in the background thread.
 * \param[in] cancel Asks the task to end early. If given, the dialog has a
 *        Cancel button, which calls it once, on this thread. The wait goes on
 *        until the task has ended, and what it then returns or throws is
 *        passed on as usual. Without it, the task cannot be cancelled.
 */
MITKQTWIDGETS_EXPORT void QmitkRunAsyncBlocking(QWidget* parent, const QString& title, const QString& label, std::function<void()> task,
  std::function<void()> cancel = {});

/** \brief Runs a long task that produces a value. \sa QmitkRunAsyncBlocking()
 *
 * \return What the task returned. A task that threw returns nothing: its
 *         exception is rethrown here, as in the overload above.
 */
template<typename T>
T QmitkRunAsyncBlocking(QWidget* parent, const QString& title, const QString& label, std::function<T()> task,
  std::function<void()> cancel = {})
{
  T result{};

  // Resolves to the overload above, which is the better match for an argument
  // that already is a std::function<void()>, so this does not recurse.
  QmitkRunAsyncBlocking(parent, title, label, std::function<void()>([&result, &task]() { result = task(); }), std::move(cancel));

  return result;
}

/** \brief Runs a long task in a background thread and blocks user input.
 *
 * The function blocks until the task finishes, but keeps processing events,
 * so that anything the task reports through mitk::ProgressTask is shown and
 * keeps moving. No dialog is used: the progress notifications are the
 * feedback.
 *
 * User input is discarded for the duration. A second operation started into
 * a reader that is not written to expect one would be worse than an
 * unresponsive window.
 *
 * Exceptions are caught in the background thread and rethrown in the calling
 * thread.
 *
 * \param[in] task The operation to run on a worker.
 * \param[in] read Data on display that the task reads. Its VTK representation
 *        is built here, on this thread, through
 *        mitk::BaseData::PrebuildVtkRepresentation(), so that the task does
 *        not build it on the worker while the mappers are reading the same
 *        object. Declare everything the task touches; what it creates itself
 *        needs no entry.
 */
MITKQTWIDGETS_EXPORT void QmitkRunWithInputBlocked(std::function<void()> task,
                                                   const std::vector<const mitk::BaseData *> &read = {});

#endif
