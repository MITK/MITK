/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackLogCapture_h
#define mitkLongiTrackLogCapture_h

#include <mitkLog.h>
#include <mitkLogBackendBase.h>
#include <mitkLogMessage.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace mitk::LongiTrack::Test
{
  /** \brief The scan files' log lines, for as long as the object exists.
   *
   * Lines may arrive from any thread; WaitFor() lets a test wait for one.
   *
   * MITK's list of log backends is not guarded. Create the capture before
   * anything logs from another thread, and destroy it after that has ended.
   */
  class LogCapture : public LogBackendBase
  {
  public:
    LogCapture()
    {
      RegisterBackend(this);

      // The first message after a registration replaces the default
      // backend in that list; doing it here keeps that off other threads.
      MITK_INFO << "Capturing the LongiTrack scan files' log.";
    }

    ~LogCapture() override
    {
      UnregisterBackend(this);
    }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    void ProcessMessage(const LogMessage& message) override
    {
      if (0 != message.Message.rfind("LongiTrack scan files: ", 0))
        return;

      {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Lines.push_back(message.Message);
      }

      m_Changed.notify_all();
    }

    OutputType GetOutputType() const override
    {
      return OutputType::Other;
    }

    std::vector<std::string> Get(const std::string& containing = {}) const
    {
      std::lock_guard<std::mutex> lock(m_Mutex);
      return this->Select(containing);
    }

    std::size_t Count(const std::string& containing) const
    {
      return this->Get(containing).size();
    }

    /** \brief Waits until as many lines contain the text; false after 10 s. */
    bool WaitFor(const std::string& containing, std::size_t count = 1) const
    {
      return this->WaitUntil([&](const std::vector<std::string>&) { return this->Select(containing).size() >= count; });
    }

    /** \brief Waits until the predicate holds for all lines so far; false after 10 s.
     *
     * The predicate runs under the capture's lock, so it must not call the
     * capture's other methods.
     */
    template <typename Predicate>
    bool WaitUntil(Predicate done) const
    {
      std::unique_lock<std::mutex> lock(m_Mutex);
      return m_Changed.wait_for(lock, std::chrono::seconds(10), [&]() { return done(m_Lines); });
    }

  private:
    std::vector<std::string> Select(const std::string& containing) const
    {
      std::vector<std::string> lines;
      std::copy_if(m_Lines.begin(), m_Lines.end(), std::back_inserter(lines),
        [&containing](const std::string& line) { return std::string::npos != line.find(containing); });
      return lines;
    }

    mutable std::mutex m_Mutex;
    mutable std::condition_variable m_Changed;
    std::vector<std::string> m_Lines;
  };
}

#endif
