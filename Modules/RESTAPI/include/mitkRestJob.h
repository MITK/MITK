/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRestJob_h
#define mitkRestJob_h

#include <mitkRestRoute.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mitk
{
  class RestJob;

  /**
   * \brief Ends the waits for jobs of the requests that carry it in
   *        RestRequest::WaitInterruption.
   *
   * For a client that gives up the work it asked for: once Interrupt() was
   * called, such requests wait no longer, and later ones do not wait at all.
   * They answer as if their wait had run out. All methods are thread-safe.
   */
  class MITKRESTAPI_EXPORT RestWaitInterruption
  {
  public:
    RestWaitInterruption();

    RestWaitInterruption(const RestWaitInterruption&) = delete;
    RestWaitInterruption& operator=(const RestWaitInterruption&) = delete;

    void Interrupt();
    bool IsInterrupted() const;

  private:
    friend class RestJob;

    /** \return False if the waits are interrupted already. */
    bool AddWait(const RestJob* job);

    void RemoveWait(const RestJob* job);

    std::mutex m_Mutex;
    std::atomic<bool> m_Interrupted;
    std::vector<const RestJob*> m_Waits;
  };

  /**
   * \brief Work that an endpoint started and that takes longer than a
   *        request should, like running a model.
   *
   * Clients follow jobs below /api/v1/jobs. An endpoint makes one with
   * IRestServerService::CreateJob(), answers with Respond(), and reports
   * progress and the outcome through the job. All methods are thread-safe.
   */
  class MITKRESTAPI_EXPORT RestJob
  {
  public:
    enum class State
    {
      Running,
      Succeeded,
      Failed,
      Canceled
    };

    RestJob(const std::string& id, const std::string& description);

    RestJob(const RestJob&) = delete;
    RestJob& operator=(const RestJob&) = delete;

    std::string GetId() const;
    State GetState() const;
    bool HasEnded() const;

    /**
     * \brief Tell clients how far the work has come. Changes nothing once the job has ended.
     *
     * \param fraction The part of the work that is done, from 0 to 1, or
     *        negative if that is unknown.
     * \param message What the work is doing, for example "Level 2 of 3,
     *        iteration 37 of 200"; empty for none.
     */
    void SetProgress(double fraction, const std::string& message = "");

    /**
     * \brief End the job with a result.
     *
     * The first of Succeed(), Fail() and Cancel() ends the job; later calls
     * change nothing.
     */
    void Succeed(const nlohmann::json& result = nlohmann::json::object());

    /** \brief End the job with an error. */
    void Fail(const std::string& message);

    /**
     * \brief Make the job cancelable.
     *
     * \param handler Stops the work. Runs in the thread that calls Cancel(): a thread of the server
     *        for DELETE /api/v1/jobs/{id}, or the thread of the work if the endpoint cancels the
     *        job itself.
     */
    void SetCancelHandler(std::function<void()> handler);

    /**
     * \brief Tell clients what a cancel discards beyond the work of the job.
     *
     * For work that cannot stop without losing more, like the session it
     * belongs to. A client that only stops waiting for the job, rather than
     * wanting its work undone, leaves such a job running.
     *
     * \param what Says what is lost, for example "the session".
     */
    void SetCancelAlsoDiscards(const std::string& what);

    /**
     * \brief End the job as canceled, after asking its handler to stop the work.
     *
     * The job ends at once, while the work may still finish the step it is
     * in. Work of several steps looks at HasEnded() before each further step
     * and stops there.
     *
     * \return False if the job has no cancel handler or has ended already.
     */
    bool Cancel();

    /**
     * \return Whether the job has ended within the timeout. The wait also
     *         ends early while waits are interrupted, for all requests
     *         (SetWaitsInterrupted()) or by the given interruption.
     */
    bool WaitUntilEnded(std::chrono::milliseconds timeout, RestWaitInterruption* interruption = nullptr) const;

    /**
     * \brief End the waits for the job that run, and keep later ones from
     *        waiting, until this is switched off again.
     *
     * For the server while it stops: it waits for the requests in flight,
     * which must not wait for a job in turn.
     */
    void SetWaitsInterrupted(bool interrupted);

    /**
     * \brief The job as clients see it: {id, description, state, seconds,
     *        while it runs progress (null if unknown), message (if set),
     *        cancelable and cancel_also_discards (if set), result | error}.
     */
    nlohmann::json ToJson() const;

    /**
     * \brief How long the query parameter "wait" of a request asks to wait for
     *        a job: its seconds, at most 120; 0 without it.
     *
     * Endpoints that start a job should call it before they start any work, so
     * that a malformed value is refused before the job exists; Respond() reads
     * it only after the work has started.
     *
     * \throw RestException with status 400 if wait is not a number.
     */
    static std::chrono::milliseconds GetWait(const RestRequest& request);

    /**
     * \brief The answer of an endpoint that started a job.
     *
     * Waits up to the seconds that the query parameter "wait" of the request
     * gives (GetWait()). Then answers with the job: status 200 if it has
     * ended, 202 and its location if it still runs. Either way, header
     * Content-Location names the job's resource, so clients can tell a job
     * from other answers without knowing what form its id has.
     *
     * Only so many requests wait at the same time (see
     * SetMaxConcurrentWaits()), as each one occupies a thread of the server.
     * A further request does not wait and answers as if its wait had run out,
     * as does one whose RestRequest::WaitInterruption is interrupted.
     *
     * \throw RestException with status 400 if wait is not a number.
     */
    static RestResponse Respond(const RestRequest& request, const std::shared_ptr<RestJob>& job);

    /**
     * \brief Sets how many requests of the process wait for jobs at the same
     *        time, at least one; four until it is set.
     *
     * The server sets half of its threads, so that waiting requests never
     * take all of them.
     */
    static void SetMaxConcurrentWaits(int count);

  private:
    friend class RestWaitInterruption;

    bool End(State state, const nlohmann::json& result, const std::string& error);

    void WakeWaits() const;

    const std::string m_Id;
    const std::string m_Description;
    const std::chrono::steady_clock::time_point m_Start;

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Ended;
    State m_State;
    bool m_WaitsInterrupted;
    double m_Progress;
    std::string m_Message;
    nlohmann::json m_Result;
    std::string m_Error;
    std::chrono::steady_clock::time_point m_End;
    std::function<void()> m_CancelHandler;
    std::string m_CancelAlsoDiscards;
  };
}

#endif
