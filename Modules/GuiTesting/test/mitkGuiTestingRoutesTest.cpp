/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkTestQApplication.h"

#include <mitkGuiTestingRoutes.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCursor>
#include <QEventLoop>
#include <QLabel>
#include <QMainWindow>
#include <QPixmap>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>

#include <exception>
#include <future>
#include <memory>
#include <regex>

namespace
{
  /**
   * A server that only keeps the routes it is given and runs what is handed
   * to the GUI thread in the thread of the application, as the server of
   * the Workbench does.
   */
  class RouteKeepingServer : public mitk::IRestServerService
  {
  public:
    std::map<mitk::RestRouteId, mitk::RestRoute> Routes;

    mitk::RestRouteId AddRoute(mitk::RestRoute route) override
    {
      this->Routes[++m_LastId] = std::move(route);
      return m_LastId;
    }

    void RemoveRoute(mitk::RestRouteId id) override
    {
      this->Routes.erase(id);
    }

    void Dispatch(const std::function<void()>& task) const override
    {
      if (QThread::currentThread() == qApp->thread())
      {
        task();
        return;
      }

      QMetaObject::invokeMethod(qApp, task, Qt::BlockingQueuedConnection);
    }

    void Post(std::function<void()> task) const override
    {
      QMetaObject::invokeMethod(qApp, std::move(task), Qt::QueuedConnection);
    }

    bool Start() override { return false; }
    bool Start(const mitk::RestServerConfig&, const std::string&) override { return false; }
    std::string GetStartedBy() const override { return {}; }
    void Stop() override {}
    bool IsRunning() const override { return false; }
    void SetConfig(const mitk::RestServerConfig&) override {}
    mitk::RestServerConfig GetPendingConfig() const override { return {}; }
    std::optional<mitk::RestServerConfig> GetRunningConfig() const override { return std::nullopt; }
    mitk::RenderWindowBridge* GetRenderWindowBridge() override { return nullptr; }
    void SetDataStorage(mitk::DataStorage*) override {}
    mitk::DataStorage::Pointer GetDataStorage() const override { return nullptr; }
    mitk::RestResponse HandleRequest(mitk::RestRequest) override { return {}; }
    std::shared_ptr<mitk::RestJob> CreateJob(const std::string&) override { return nullptr; }
    std::shared_ptr<mitk::RestJob> CreateJob(const std::string&, mitk::ProgressTaskId) override { return nullptr; }
    mitk::DataNodeHandle FindNode(const std::string&) const override { return nullptr; }
    mitk::DataNodeHandle HoldNode(mitk::DataNode*) const override { return nullptr; }
    std::string GetNodeUid(mitk::DataNode*) const override { return {}; }
    std::string CreateToken(const std::string&, const mitk::RestTokenRights&) override { return {}; }
    void RemoveToken(const std::string&) override {}
    std::vector<mitk::RestTokenInfo> GetTokens() const override { return {}; }
    std::optional<std::string> GetServerUrl() const override { return std::nullopt; }
    std::optional<std::string> GetLastError() const override { return std::nullopt; }
    std::vector<std::string> GetClientIPs() const override { return {}; }
    std::optional<mitk::RequestInfo> GetLastRequestInfo() const override { return std::nullopt; }
    void SetLogLimit(std::optional<unsigned int>) override {}
    std::optional<unsigned int> GetLogLimit() const override { return std::nullopt; }
    std::vector<mitk::RequestInfo> GetRequestLog() const override { return {}; }
    void ClearRequestLog() override {}
    uint64_t GetRequestLogVersion() const override { return 0; }
    std::optional<int64_t> GetUptimeSeconds() const override { return std::nullopt; }

  private:
    mitk::RestRouteId m_LastId = 0;
  };
}

/**
 * The routes run on threads of the server while the widgets live in the GUI
 * thread, and an action is only half of an answer: the other half is what
 * the application did with it, which takes waiting for.
 */
class mitkGuiTestingRoutesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkGuiTestingRoutesTestSuite);

  MITK_TEST(Routes_AreAddedAndRemoved);
  MITK_TEST(State_NamesTheMainWindow);
  MITK_TEST(Widgets_ListsWhatIsInsideAWidget);
  MITK_TEST(Click_ReportsWhatTheApplicationDidWithIt);
  MITK_TEST(Click_OnAnUnknownWidget_Answers404);
  MITK_TEST(Click_OnADisabledWidget_Answers409);
  MITK_TEST(Value_OfTheWrongKind_Answers400);
  MITK_TEST(Value_WaitsForInputThatTakesSeveralSteps);
  MITK_TEST(Screenshot_AnswersWithAPng);
  MITK_TEST(Cursor_NamesTheShapeAndCarriesAnImage);
  MITK_TEST(Resize_ResizesTheWindow);
  MITK_TEST(Foreground_AnswersWhatCameOfIt);
  MITK_TEST(Keys_HoldAndReleaseAKey);
  MITK_TEST(Click_WithoutWaiting_ReturnsRightAfterTheInput);
  MITK_TEST(Clipboard_IsReadSavedAndRestored);

  CPPUNIT_TEST_SUITE_END();

  RouteKeepingServer m_Server;
  std::unique_ptr<mitk::GuiTestingRoutes> m_Routes;
  std::unique_ptr<QMainWindow> m_Window;
  QLabel* m_Status = nullptr;
  QComboBox* m_Method = nullptr;

  /** Answers a request on another thread, as the server does, while this one runs the application. */
  mitk::RestResponse Request(const std::string& method, const std::string& target, const nlohmann::json& body = nullptr)
  {
    mitk::RestRequest request;
    request.Method = method;
    request.SetTarget("/api/v1" + target);

    if (!body.is_null())
      request.Body = body.dump();

    const mitk::RestRoute* route = nullptr;

    for (const auto& [id, candidate] : m_Server.Routes)
    {
      // Path parameters match any one segment.
      const std::regex pattern("/api/v1" + std::regex_replace(candidate.Path, std::regex(":[a-z]+"), "([^/]+)"));
      std::smatch match;

      if (candidate.Method == method && std::regex_match(request.Path, match, pattern))
      {
        route = &candidate;

        if (match.size() > 1)
          request.PathParams["id"] = match[1];
      }
    }

    CPPUNIT_ASSERT_MESSAGE("No route for " + method + " " + target, route != nullptr);

    QEventLoop loop;

    auto answer = std::async(std::launch::async, [&]() {
      std::exception_ptr exception;
      mitk::RestResponse response;

      try
      {
        response = route->Handler(request);
      }
      catch (...)
      {
        exception = std::current_exception();
      }

      QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);

      if (exception)
        std::rethrow_exception(exception);

      return response;
    });

    loop.exec();
    return answer.get();
  }

  int GetStatusOfError(const std::string& method, const std::string& target, const nlohmann::json& body)
  {
    try
    {
      this->Request(method, target, body);
    }
    catch (const mitk::RestException& e)
    {
      return e.GetError()["error"].value("status", 0);
    }

    return 0;
  }

  /** The id that a listing gives the widget with the given text. */
  int FindId(const std::string& text)
  {
    const auto listing = nlohmann::json::parse(this->Request("GET", "/gui/widgets").Body)["data"]["text"].get<std::string>();
    std::smatch match;

    CPPUNIT_ASSERT_MESSAGE("\"" + text + "\" is missing in:\n" + listing,
      std::regex_search(listing, match, std::regex("\\[([0-9]+)\\][^\\n]*" + text)));

    return std::stoi(match[1]);
  }

public:
  void setUp() override
  {
    EnsureQApplication();

    m_Routes = std::make_unique<mitk::GuiTestingRoutes>(&m_Server);
    m_Window = std::make_unique<QMainWindow>();
    m_Window->setWindowTitle("Routes");

    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);

    m_Status = new QLabel("Idle");
    layout->addWidget(m_Status);

    auto* start = new QPushButton("Start");
    QObject::connect(start, &QPushButton::clicked, [this]() { m_Status->setText("Started"); });
    layout->addWidget(start);

    auto* later = new QPushButton("Later");
    later->setEnabled(false);
    layout->addWidget(later);

    m_Method = new QComboBox;
    m_Method->addItems({ "Fast", "Exact" });
    layout->addWidget(m_Method);

    m_Window->setCentralWidget(content);
    m_Window->show();
    QCoreApplication::processEvents();
  }

  void tearDown() override
  {
    m_Window.reset();
    m_Routes.reset();
  }

  void Routes_AreAddedAndRemoved()
  {
    CPPUNIT_ASSERT(!m_Server.Routes.empty());

    for (const auto& [id, route] : m_Server.Routes)
    {
      CPPUNIT_ASSERT_MESSAGE(route.Path, route.Path.rfind("/gui/", 0) == 0);
      CPPUNIT_ASSERT_MESSAGE(route.Path, !route.Summary.empty() && !route.Description.empty());

      // Old browsers send none of the headers that tell their requests apart with GET.
      CPPUNIT_ASSERT_MESSAGE(route.Path + " changes state", route.Method == "POST" || route.Path == "/gui/state" || route.Path == "/gui/clipboard" || route.Path.rfind("/gui/widgets", 0) == 0);
    }

    m_Routes.reset();
    CPPUNIT_ASSERT(m_Server.Routes.empty());
  }

  void State_NamesTheMainWindow()
  {
    const auto state = nlohmann::json::parse(this->Request("GET", "/gui/state").Body)["data"]["text"].get<std::string>();

    CPPUNIT_ASSERT_MESSAGE(state, state.find("window \"Routes\"") != std::string::npos);
    CPPUNIT_ASSERT_MESSAGE(state, std::regex_search(state, std::regex("window \"Routes\".* frame: [0-9]+ x [0-9]+ at \\(-?[0-9]+, -?[0-9]+\\)")));
    CPPUNIT_ASSERT_MESSAGE(state, state.find("Running tasks: none") != std::string::npos);
  }

  void Widgets_ListsWhatIsInsideAWidget()
  {
    const auto id = this->FindId("window \"Routes\"");
    const auto listing = nlohmann::json::parse(this->Request("GET", "/gui/widgets?root=" + std::to_string(id)).Body)["data"]["text"].get<std::string>();

    CPPUNIT_ASSERT_MESSAGE(listing, listing.find("label \"Idle\"") != std::string::npos);
    CPPUNIT_ASSERT_MESSAGE(listing, listing.find("button \"Later\" (disabled)") != std::string::npos);

    CPPUNIT_ASSERT_EQUAL(404, this->GetStatusOfError("GET", "/gui/widgets?root=4711", nullptr));
    CPPUNIT_ASSERT_EQUAL(400, this->GetStatusOfError("GET", "/gui/widgets?root=first", nullptr));
  }

  void Click_ReportsWhatTheApplicationDidWithIt()
  {
    const auto id = this->FindId("button \"Start\"");

    const auto response = this->Request("POST", "/gui/click", { { "id", id } });
    const auto data = nlohmann::json::parse(response.Body)["data"];

    CPPUNIT_ASSERT_EQUAL(200, response.Status);
    CPPUNIT_ASSERT(m_Status->text() == "Started");
    CPPUNIT_ASSERT(data["settled"].get<bool>());
    CPPUNIT_ASSERT(!data["note"].get<std::string>().empty());

    const auto report = data["report"].get<std::string>();
    CPPUNIT_ASSERT_MESSAGE(report, report.find("label \"Started\"") != std::string::npos);
  }

  void Click_OnAnUnknownWidget_Answers404()
  {
    CPPUNIT_ASSERT_EQUAL(404, this->GetStatusOfError("POST", "/gui/click", { { "id", 4711 } }));
  }

  void Click_OnADisabledWidget_Answers409()
  {
    const auto id = this->FindId("button \"Later\"");
    CPPUNIT_ASSERT_EQUAL(409, this->GetStatusOfError("POST", "/gui/click", { { "id", id } }));
  }

  void Value_OfTheWrongKind_Answers400()
  {
    const auto id = this->FindId("button \"Start\"");
    CPPUNIT_ASSERT_EQUAL(400, this->GetStatusOfError("POST", "/gui/value", { { "id", id }, { "value", "true" } }));
    CPPUNIT_ASSERT_EQUAL(400, this->GetStatusOfError("POST", "/gui/click", { { "id", id }, { "button", "fourth" } }));
  }

  void Value_WaitsForInputThatTakesSeveralSteps()
  {
    // A dropdown is opened first, and the click on the option follows later.
    const auto id = this->FindId("dropdown");
    const auto data = nlohmann::json::parse(this->Request("POST", "/gui/value", { { "id", id }, { "value", "Exact" } }).Body)["data"];

    CPPUNIT_ASSERT_MESSAGE(data.dump(), m_Method->currentText() == "Exact");
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["settled"].get<bool>());
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["report"].get<std::string>().find("Exact") != std::string::npos);
  }

  void Screenshot_AnswersWithAPng()
  {
    const auto id = this->FindId("button \"Start\"");
    const auto response = this->Request("GET", "/gui/widgets/" + std::to_string(id) + "/screenshot?grid=true");

    CPPUNIT_ASSERT(response.ContentType == "image/png");
    CPPUNIT_ASSERT(response.Body.rfind("\x89PNG", 0) == 0);
  }

  void Cursor_NamesTheShapeAndCarriesAnImage()
  {
    const auto target = "/gui/widgets/" + std::to_string(this->FindId("button \"Start\"")) + "/cursor";

    auto data = nlohmann::json::parse(this->Request("GET", target).Body)["data"];
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["shape"] == "arrow" && !data.contains("image"));

    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::red);
    QApplication::setOverrideCursor(QCursor(pixmap));
    data = nlohmann::json::parse(this->Request("GET", target).Body)["data"];
    QApplication::restoreOverrideCursor();

    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["shape"] == "an image of 16 x 16 pixels");
    CPPUNIT_ASSERT(QByteArray::fromBase64(QByteArray::fromStdString(data["image"].get<std::string>())).startsWith("\x89PNG"));

    CPPUNIT_ASSERT_EQUAL(404, this->GetStatusOfError("GET", "/gui/widgets/4711/cursor", nullptr));
  }

  void Resize_ResizesTheWindow()
  {
    const auto id = this->FindId("button \"Start\"");
    const auto data = nlohmann::json::parse(this->Request("POST", "/gui/resize", { { "id", id }, { "width", 500 }, { "height", 400 } }).Body)["data"];

    CPPUNIT_ASSERT_MESSAGE(data.dump(), m_Window->size() == QSize(500, 400));
    CPPUNIT_ASSERT_EQUAL(400, this->GetStatusOfError("POST", "/gui/resize", { { "id", id }, { "width", 0 }, { "height", 400 } }));
  }

  void Click_WithoutWaiting_ReturnsRightAfterTheInput()
  {
    const auto id = this->FindId("button \"Start\"");
    const auto data = nlohmann::json::parse(this->Request("POST", "/gui/click", { { "id", id }, { "wait", false } }).Body)["data"];

    CPPUNIT_ASSERT_MESSAGE(data.dump(), !data["settled"].get<bool>());
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["report"].get<std::string>().rfind("Returned right after the input", 0) == 0);
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["report"].get<std::string>().find("did not settle") == std::string::npos);
    CPPUNIT_ASSERT_MESSAGE("The input has arrived", m_Status->text() == "Started");
  }

  void Keys_HoldAndReleaseAKey()
  {
    auto data = nlohmann::json::parse(this->Request("POST", "/gui/keys", { { "down", { "Ctrl" } } }).Body)["data"];
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["report"].get<std::string>().find("Held down: keys Ctrl (was: nothing)") != std::string::npos);

    const auto state = nlohmann::json::parse(this->Request("GET", "/gui/state").Body)["data"]["text"].get<std::string>();
    CPPUNIT_ASSERT_MESSAGE(state, state.find("Held down: keys Ctrl") != std::string::npos);

    data = nlohmann::json::parse(this->Request("POST", "/gui/keys", { { "up", { "Ctrl" } } }).Body)["data"];
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["report"].get<std::string>().find("Held down: nothing (was: keys Ctrl)") != std::string::npos);

    CPPUNIT_ASSERT_EQUAL(409, this->GetStatusOfError("POST", "/gui/keys", { { "up", { "Ctrl" } } }));
  }

  void Clipboard_IsReadSavedAndRestored()
  {
    auto* clipboard = QGuiApplication::clipboard();
    clipboard->setText("What the person at the computer copied");

    const auto saved = nlohmann::json::parse(this->Request("GET", "/gui/clipboard?data=true").Body)["data"];
    CPPUNIT_ASSERT_MESSAGE(saved.dump(), saved["text"] == "What the person at the computer copied");
    CPPUNIT_ASSERT_MESSAGE(saved.dump(), saved["data"].contains("text/plain") && !saved.contains("image"));

    QImage picture(4, 3, QImage::Format_RGB32);
    picture.fill(Qt::green);
    clipboard->setImage(picture);

    const auto copied = nlohmann::json::parse(this->Request("GET", "/gui/clipboard").Body)["data"];
    const auto png = QByteArray::fromBase64(QByteArray::fromStdString(copied.value("image", std::string())));
    CPPUNIT_ASSERT_MESSAGE(copied.dump().substr(0, 300), QImage::fromData(png, "PNG").size() == QSize(4, 3));
    CPPUNIT_ASSERT_MESSAGE("Without data=true, only the names of the formats", !copied.contains("data"));

    nlohmann::json restore;
    restore["data"] = saved["data"];
    this->Request("POST", "/gui/clipboard", restore);

    CPPUNIT_ASSERT(clipboard->text() == "What the person at the computer copied");
    CPPUNIT_ASSERT(clipboard->image().isNull());

    this->Request("POST", "/gui/clipboard", nlohmann::json::object());
    CPPUNIT_ASSERT(clipboard->text().isEmpty());

    CPPUNIT_ASSERT_EQUAL(400, this->GetStatusOfError("POST", "/gui/clipboard", { { "image", "bm90IGEgcG5n" } }));
  }

  void Foreground_AnswersWhatCameOfIt()
  {
    const auto data = nlohmann::json::parse(this->Request("POST", "/gui/foreground", nlohmann::json::object()).Body)["data"];
    CPPUNIT_ASSERT_MESSAGE(data.dump(), data["note"].get<std::string>().find("\"Routes\"") != std::string::npos);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkGuiTestingRoutes)
