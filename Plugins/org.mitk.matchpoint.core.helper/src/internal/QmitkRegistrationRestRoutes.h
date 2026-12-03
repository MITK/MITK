/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRegistrationRestRoutes_h
#define QmitkRegistrationRestRoutes_h

#include <mitkDataStorage.h>
#include <mitkRestRoute.h>
#include <mitkWeakPointer.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace mitk
{
  class MAPAlgorithmCatalog;
  struct IRestServerService;
}

/**
 * \brief What the registration routes share with the plugin that offers them: the algorithm catalogue,
 *        and whether the application is closing.
 *
 * Requests and runs still in flight hold a share, so the catalogue lives as long as they need it. Once
 * m_Stopped is set, work that ends no longer touches server or storage, and its job fails instead: the
 * closing GUI thread processes no events any more, and once the data storage service is gone, a result
 * handed over would be stored in the worker's thread.
 */
struct QmitkRegistrationRouteState
{
  std::shared_ptr<mitk::MAPAlgorithmCatalog> m_Catalog;
  std::atomic<bool> m_Stopped = false;
};

/**
 * \brief Removes the registration evaluations of a data storage whose registration, moving or target data is
 *        removed, as the Registration Evaluator view does for its evaluation.
 *
 * An evaluation keeps what it shows alive, so without this it would go on showing removed data. Acts on all
 * evaluations of the storage, also those the view made. Watches one data storage at a time and detaches from it
 * when destroyed.
 */
class QmitkRegistrationEvaluationCleanup
{
public:
  QmitkRegistrationEvaluationCleanup() = default;
  ~QmitkRegistrationEvaluationCleanup();

  QmitkRegistrationEvaluationCleanup(const QmitkRegistrationEvaluationCleanup&) = delete;
  QmitkRegistrationEvaluationCleanup& operator=(const QmitkRegistrationEvaluationCleanup&) = delete;

  /** \brief Watches the data storage from now on, instead of the one watched so far. Call in the GUI thread. */
  void Watch(mitk::DataStorage* storage);

private:
  void Detach();
  void OnNodeRemoved(const mitk::DataNode* node);

  std::mutex m_Mutex;
  mitk::WeakPointer<mitk::DataStorage> m_Storage;
};

/**
 * \brief REST endpoints for registration with MatchPoint, as the MatchPoint views offer it,
 *        without any of them open.
 *
 * \param server The server the routes serve requests of; the caller adds the returned routes to it.
 * \param evaluationCleanup Watches the data storage the evaluation endpoints add evaluations to.
 * \param state The catalogue the routes use and the flag that the application is closing.
 */
std::vector<mitk::RestRoute> CreateRegistrationRoutes(mitk::IRestServerService* server,
  std::shared_ptr<QmitkRegistrationEvaluationCleanup> evaluationCleanup, std::shared_ptr<QmitkRegistrationRouteState> state);

#endif
