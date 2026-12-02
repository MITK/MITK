/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkGuiTestingRoutes.h>

#include <mitkGuiTestingExceptions.h>
#include <QmitkGuiDriver.h>

#include <mitkErrorResponse.h>
#include <mitkRestGuiThread.h>
#include <mitkRestHelpers.h>

#include <QBuffer>

#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>

namespace
{
  constexpr double DefaultTimeoutSeconds = 20.0;
  constexpr double MaxTimeoutSeconds = 300.0;
  constexpr auto SettlePollInterval = std::chrono::milliseconds(100);
  constexpr auto InputPollInterval = std::chrono::milliseconds(10);
  constexpr int SettledPolls = 3;

  const std::string ReportDescription =
    "Then waits until the application has settled (no more changes, and no running tasks unless a dialog waits "
    "for an answer) and returns {data: {note, "
    "settled, report}}: note says what exactly was done, report lists what changed: opened and closed dialogs and "
    "menus with their content, changed data, and widgets that appeared (+), changed (~) or disappeared (-). timeout "
    "(optional, seconds, default 20) limits the wait; settled is false if it ran out. wait: false (optional) returns "
    "as soon as the input has reached the application, to look at a state that lasts only while something runs; "
    "settled is false then. Errors: 404 WIDGET_NOT_FOUND, "
    "409 ACTION_REFUSED if the application would not take the input from a user either (disabled, covered, blocked "
    "by a dialog, no such item), 400 INVALID_REQUEST.";

  Qt::MouseButton ParseButton(const nlohmann::json& body, const std::string& path)
  {
    const auto button = body.value("button", std::string("left"));

    if (button == "left")
      return Qt::LeftButton;

    if (button == "right")
      return Qt::RightButton;

    if (button == "middle")
      return Qt::MiddleButton;

    throw mitk::RestException(mitk::ErrorResponse::InvalidRequest("button must be left, right or middle.", path));
  }

  Qt::KeyboardModifiers ParseModifiers(const nlohmann::json& body, const std::string& path)
  {
    Qt::KeyboardModifiers modifiers = Qt::NoModifier;

    for (const auto& modifier : body.value("modifiers", nlohmann::json::array()))
    {
      const auto name = modifier.get<std::string>();

      if (name == "shift")
      {
        modifiers |= Qt::ShiftModifier;
      }
      else if (name == "ctrl")
      {
        modifiers |= Qt::ControlModifier;
      }
      else if (name == "alt")
      {
        modifiers |= Qt::AltModifier;
      }
      else
      {
        throw mitk::RestException(mitk::ErrorResponse::InvalidRequest("modifiers may hold shift, ctrl and alt.", path));
      }
    }

    return modifiers;
  }

  int ParseWidgetId(const std::string& text, const std::string& path)
  {
    try
    {
      std::size_t length = 0;
      const auto id = std::stoi(text, &length);

      if (length == text.size())
        return id;
    }
    catch (const std::exception&)
    {
    }

    throw mitk::RestException(mitk::ErrorResponse::InvalidRequest("A widget id is a number.", path));
  }

  /** Runs a handler and answers its refusals with the errors of the API. */
  mitk::RestResponse AnswerRefusals(const std::string& path, const std::function<mitk::RestResponse()>& handler)
  {
    try
    {
      return handler();
    }
    catch (const mitk::GuiWidgetNotFoundException& e)
    {
      mitk::ThrowRestError("WIDGET_NOT_FOUND", "Not Found", e.GetDescription(), 404, path);
    }
    catch (const mitk::GuiActionRefusedException& e)
    {
      mitk::ThrowRestError("ACTION_REFUSED", "Conflict", e.GetDescription(), 409, path);
    }
    catch (const mitk::GuiInvalidInputException& e)
    {
      throw mitk::RestException(mitk::ErrorResponse::InvalidRequest(e.GetDescription(), path));
    }
  }
}

struct mitk::GuiTestingRoutes::Session
{
  using Action = std::function<QString(QmitkGuiDriver&)>;

  explicit Session(IRestServerService* server)
    : Server(server)
  {
  }

  /** In the GUI thread. */
  QmitkGuiDriver& GetDriver()
  {
    if (this->IsClosed)
      ThrowRestError("GUI_TESTING_NOT_AVAILABLE", "Service Unavailable", "The application is closing.", 503, "/api/v1/gui");

    if (!this->Driver)
      this->Driver = std::make_unique<QmitkGuiDriver>();

    return *this->Driver;
  }

  /** In the GUI thread. */
  void Close()
  {
    this->IsClosed = true;
    this->Driver.reset();
  }

  template <typename Function>
  auto CallDriver(Function function)
  {
    return CallInGuiThread(*this->Server, [this, &function]() { return function(this->GetDriver()); });
  }

  QmitkGuiDriver::State WaitUntilSettled(const DataStorage* dataStorage, double timeoutSeconds, bool& settled)
  {
    const auto start = std::chrono::steady_clock::now();
    const auto timeout = std::chrono::duration<double>(std::clamp(timeoutSeconds, 0.5, MaxTimeoutSeconds));

    auto last = this->CallDriver([dataStorage](QmitkGuiDriver& driver) { return driver.TakeState(dataStorage); });
    int stablePolls = 0;

    while (true)
    {
      std::this_thread::sleep_for(SettlePollInterval);

      auto current = this->CallDriver([dataStorage](QmitkGuiDriver& driver) { return driver.TakeState(dataStorage); });

      // A task that waits for the answer to a dialog does not end by waiting for it.
      const bool isIdle = !current.HasPendingInput && (current.Tasks.isEmpty() || current.HasModalDialog);

      stablePolls = current == last && isIdle
        ? stablePolls + 1
        : 0;

      last = std::move(current);

      if (stablePolls >= SettledPolls)
      {
        settled = true;
        return last;
      }

      if (std::chrono::steady_clock::now() - start > timeout)
      {
        settled = false;
        return last;
      }
    }
  }

  /** Waits only until the input of the action has reached the application. */
  QmitkGuiDriver::State WaitForInput(const DataStorage* dataStorage, double timeoutSeconds)
  {
    const auto start = std::chrono::steady_clock::now();
    const auto timeout = std::chrono::duration<double>(std::clamp(timeoutSeconds, 0.5, MaxTimeoutSeconds));

    auto state = this->CallDriver([dataStorage](QmitkGuiDriver& driver) { return driver.TakeState(dataStorage); });

    while (state.HasPendingInput && std::chrono::steady_clock::now() - start < timeout)
    {
      std::this_thread::sleep_for(InputPollInterval);
      state = this->CallDriver([dataStorage](QmitkGuiDriver& driver) { return driver.TakeState(dataStorage); });
    }

    return state;
  }

  /** Runs an action, waits, and reports the changes. */
  RestResponse Act(const RestRequest& request, const nlohmann::json& body, const Action& action)
  {
    const auto timeoutSeconds = body.value("timeout", DefaultTimeoutSeconds);
    const auto waits = body.value("wait", true);

    return AnswerRefusals(request.Path, [&]() {
      // A report compares the states before and after one action.
      const std::lock_guard<std::mutex> lock(this->ActionMutex);

      // Not in the GUI thread, see CallInGuiThread().
      const auto dataStorage = this->Server->GetDataStorage();

      const auto before = this->CallDriver([&dataStorage](QmitkGuiDriver& driver) { return driver.TakeState(dataStorage); });
      const auto note = this->CallDriver(action);

      bool settled = false;

      const auto after = waits
        ? this->WaitUntilSettled(dataStorage, timeoutSeconds, settled)
        : this->WaitForInput(dataStorage, timeoutSeconds);

      auto report = this->CallDriver([&](QmitkGuiDriver& driver) {
        // Not settling was asked for, so the report does not mention it.
        return driver.Report(before, after, settled || !waits, timeoutSeconds);
      });

      if (!waits)
        report.prepend("Returned right after the input, without waiting for the application to settle.\n");

      return RestResponse::FromData({
        { "note", note.toStdString() },
        { "settled", settled },
        { "report", report.toStdString() }
      });
    });
  }

  IRestServerService* Server;
  std::mutex ActionMutex;

  // Both only in the GUI thread.
  std::unique_ptr<QmitkGuiDriver> Driver;
  bool IsClosed = false;
};

mitk::GuiTestingRoutes::GuiTestingRoutes(IRestServerService* server)
  : m_Server(server),
    m_Session(std::make_shared<Session>(server))
{
  const auto session = m_Session;
  std::vector<RestRoute> routes;

  RestRoute state;
  state.Method = "GET";
  state.Path = "/gui/state";
  state.Summary = "Describe the application as a user sees it";
  state.Description =
    "For tests that operate the application through its widgets. Returns {data: {text}}: the main window, the "
    "menu bar, tool bars, open dialogs, menus and other popups (open dropdowns, completers, tool tip windows), "
    "each window with the position and size of its frame, the tab groups of views with the id of the shown "
    "view's content, render windows, the level window, the keyboard focus, running tasks, the mouse cursor that "
    "the application set for all of its windows, keys and mouse buttons held down, and whether the application "
    "is in the foreground. Each widget is a "
    "line [id] kind \"label\" value (state); ids stay valid as long as the widget exists. Start here, then list a "
    "widget with GET /gui/widgets?root=id.";
  state.Handler = [session](const RestRequest& request) {
    return AnswerRefusals(request.Path, [&]() {
      const auto text = session->CallDriver([](QmitkGuiDriver& driver) { return driver.DescribeWorkbench(); });
      return RestResponse::FromData({ { "text", text.toStdString() } });
    });
  };
  routes.push_back(state);

  RestRoute widgets;
  widgets.Method = "GET";
  widgets.Path = "/gui/widgets";
  widgets.Summary = "List the widgets inside a widget";
  widgets.Description =
    "Query parameter: root (optional), the id of a widget like a view's content, a group, a tool bar, a dialog "
    "or a menu; without it, the main window. Returns {data: {text}}: the visible controls inside, indented by "
    "nesting, one line each: [id] kind \"label\" value (state). Lists, trees and tables show their items, menus "
    "their entries. Error: 404 WIDGET_NOT_FOUND.";
  widgets.Handler = [session](const RestRequest& request) {
    const auto rootParam = request.GetQueryParam("root");

    const auto root = rootParam.has_value()
      ? std::optional<int>(ParseWidgetId(*rootParam, request.Path))
      : std::nullopt;

    return AnswerRefusals(request.Path, [&]() {
      const auto text = session->CallDriver([root](QmitkGuiDriver& driver) { return driver.DescribeTree(root); });
      return RestResponse::FromData({ { "text", text.toStdString() } });
    });
  };
  routes.push_back(widgets);

  RestRoute screenshot;
  screenshot.Method = "GET";
  screenshot.Path = "/gui/widgets/:id/screenshot";
  screenshot.Summary = "Take a picture of a widget";
  screenshot.Description =
    "A PNG of the widget as it looks on screen (a view, a dialog, a popup, a render window, the main window), at most "
    "1280 pixels wide and high. Query parameter: grid=true (optional) draws faint lines every 50 pixels, "
    "labeled every 100, to read off the coordinates that POST /gui/gesture expects. Error: 404 WIDGET_NOT_FOUND.";
  screenshot.Handler = [session](const RestRequest& request) {
    const auto id = ParseWidgetId(request.PathParams.at("id"), request.Path);
    const auto grid = request.GetQueryParam("grid").value_or("false");

    if (grid != "true" && grid != "false")
      throw RestException(ErrorResponse::InvalidRequest("grid must be true or false.", request.Path));

    return AnswerRefusals(request.Path, [&]() {
      auto png = session->CallDriver([id, &grid](QmitkGuiDriver& driver) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        driver.TakeScreenshot(id, grid == "true").save(&buffer, "PNG");
        return bytes.toStdString();
      });

      return RestResponse::FromBytes(std::move(png), "image/png");
    });
  };
  routes.push_back(screenshot);

  RestRoute cursor;
  cursor.Method = "GET";
  cursor.Path = "/gui/widgets/:id/cursor";
  cursor.Summary = "Get the mouse cursor over a widget";
  cursor.Description =
    "Returns {data: {shape, image?}}: the cursor the mouse has over the widget, which is the one the application "
    "set for all of its windows if there is one, or else the one of the widget. shape is a word like arrow, "
    "pointing hand or cross, or says that the cursor is an image; image then is that image as a base64-encoded "
    "PNG. Tools show what they do in the cursor. Error: 404 WIDGET_NOT_FOUND.";
  cursor.Handler = [session](const RestRequest& request) {
    const auto id = ParseWidgetId(request.PathParams.at("id"), request.Path);

    return AnswerRefusals(request.Path, [&]() {
      return session->CallDriver([id](QmitkGuiDriver& driver) {
        nlohmann::json data = { { "shape", driver.DescribeCursor(id).toStdString() } };

        if (const auto image = driver.TakeCursorImage(id); !image.isNull())
        {
          QByteArray bytes;
          QBuffer buffer(&bytes);
          buffer.open(QIODevice::WriteOnly);
          image.save(&buffer, "PNG");
          data["image"] = bytes.toBase64().toStdString();
        }

        return RestResponse::FromData(data);
      });
    });
  };
  routes.push_back(cursor);

  RestRoute readClipboard;
  readClipboard.Method = "GET";
  readClipboard.Path = "/gui/clipboard";
  readClipboard.Summary = "Read the clipboard";
  readClipboard.Description =
    "Returns {data: {formats, text, image?, data?}}: the formats on the clipboard as MIME types, its plain text, "
    "and its image as a base64-encoded PNG if it holds one. Query parameter: data=true (optional) adds data, the "
    "content of every format, base64-encoded, keyed by format, which POST /gui/clipboard takes to put it back. "
    "The clipboard is the one of the computer: save it before a check copies something and restore it after.";
  readClipboard.Handler = [session](const RestRequest& request) {
    const auto withData = request.GetQueryParam("data").value_or("false");

    if (withData != "true" && withData != "false")
      throw RestException(ErrorResponse::InvalidRequest("data must be true or false.", request.Path));

    return AnswerRefusals(request.Path, [&]() {
      return session->CallDriver([&withData](QmitkGuiDriver& driver) {
        const auto content = driver.ReadClipboard();
        nlohmann::json formats = nlohmann::json::array();
        nlohmann::json data = nlohmann::json::object();

        for (const auto& [format, bytes] : content.Formats)
        {
          formats.push_back(format.toStdString());

          if (withData == "true")
            data[format.toStdString()] = bytes.toBase64().toStdString();
        }

        nlohmann::json answer = { { "formats", formats }, { "text", content.Text.toStdString() } };

        if (!content.Image.isNull())
        {
          QByteArray png;
          QBuffer buffer(&png);
          buffer.open(QIODevice::WriteOnly);
          content.Image.save(&buffer, "PNG");
          answer["image"] = png.toBase64().toStdString();
        }

        if (withData == "true")
          answer["data"] = data;

        return RestResponse::FromData(answer);
      });
    });
  };
  routes.push_back(readClipboard);

  RestRoute writeClipboard;
  writeClipboard.Method = "POST";
  writeClipboard.Path = "/gui/clipboard";
  writeClipboard.Summary = "Put content on the clipboard";
  writeClipboard.Description =
    "Body: {data?, image?}. data maps formats (MIME types) to their base64-encoded content, image is a "
    "base64-encoded PNG; both as GET /gui/clipboard?data=true returns them. Replaces what the clipboard holds; "
    "with neither, empties it. For giving the person at the computer their clipboard back after a check, not for "
    "pasting: a check pastes through the application. Returns {data: {note}}.";
  writeClipboard.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    QmitkGuiDriver::ClipboardContent content;

    // Not in the head of the loop: items() refers to the object, which would be gone by then.
    const auto data = body.value("data", nlohmann::json::object());

    for (const auto& [format, encoded] : data.items())
      content.Formats.emplace_back(QString::fromStdString(format), QByteArray::fromBase64(QByteArray::fromStdString(encoded.get<std::string>())));

    if (body.contains("image"))
    {
      content.Image = QImage::fromData(QByteArray::fromBase64(QByteArray::fromStdString(body["image"].get<std::string>())), "PNG");

      if (content.Image.isNull())
        throw RestException(ErrorResponse::InvalidRequest("image is no base64-encoded PNG.", request.Path));
    }

    return AnswerRefusals(request.Path, [&]() {
      const auto note = session->CallDriver([&content](QmitkGuiDriver& driver) { return driver.WriteClipboard(content); });
      return RestResponse::FromData({ { "note", note.toStdString() } });
    });
  };
  routes.push_back(writeClipboard);

  RestRoute click;
  click.Method = "POST";
  click.Path = "/gui/click";
  click.Summary = "Click a widget";
  click.Description =
    "Body: {id, item?, button?, double?, modifiers?, timeout?}. Clicks the widget with the mouse as a user "
    "would. item names an item of a list, tree or table, an entry of a menu or of the menu bar, or a tab, by "
    "its text; \"Parent/Child\" tells apart items of the same name. button is left (default), right (opens the "
    "context menu, which then is listed as a menu) or middle; double: true double-clicks; modifiers holds shift, "
    "ctrl, alt. " + ReportDescription;
  click.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const auto item = QString::fromStdString(body.value("item", std::string()));
    const auto button = ParseButton(body, request.Path);
    const auto doubleClick = body.value("double", false);
    const auto modifiers = ParseModifiers(body, request.Path);

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.Click(id, item, button, doubleClick, modifiers);
    });
  };
  routes.push_back(click);

  RestRoute value;
  value.Method = "POST";
  value.Path = "/gui/value";
  value.Summary = "Change the value of a control";
  value.Description =
    "Body: {id, value, item?, enter?, timeout?}; value is a string. For a dropdown an option's text, for a "
    "number field or slider a number, for a text field or text area the text, for a checkbox, checkable button "
    "or checkable group true or false, for tabs a tab's text, for a list, tree or table an item's text, which "
    "selects it; with item, true or false for that item's check box. All of it with mouse and keyboard as a "
    "user would: the option is clicked in the opened list of the dropdown, the handle of the slider is dragged, "
    "check boxes are clicked, and a field is clicked into before all it holds is replaced by typing. enter: false "
    "(default true) does not press Return afterwards, which in a dialog would also press its default button. "
    "Where the mouse cannot do it, the value is set directly and note says so, for example for a slider whose "
    "value lies between two positions of the mouse. A field that the click gives no keyboard focus gets it "
    "directly, and a number field that did not take the number, all said in a line \"Mind:\" of the report. " +
    ReportDescription;
  value.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const auto text = QString::fromStdString(body.at("value").get<std::string>());
    const auto item = QString::fromStdString(body.value("item", std::string()));
    const auto pressReturn = body.value("enter", true);

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.SetValue(id, text, item, pressReturn);
    });
  };
  routes.push_back(value);

  RestRoute keys;
  keys.Method = "POST";
  keys.Path = "/gui/keys";
  keys.Summary = "Type text and press keys";
  keys.Description =
    "Body: {id?, text?, keys?, up?, down?, timeout?}. Types text, then presses keys, a list like [\"Ctrl+Z\", "
    "\"Delete\", \"Return\"], with the keyboard as a user would, so shortcuts apply. With id, that widget gets the "
    "keyboard focus first, as if the user had moved the focus there with the Tab key: it is not clicked, so a "
    "view does not become the active one by it. Without id, the input goes to whatever has the focus, which GET "
    "/gui/state names. down is a list of single keys like [\"Ctrl\"] that are pressed after all else and held "
    "down; a held modifier key goes with all later input, mouse included, until a request names it in up, which "
    "releases keys before all else. GET /gui/state names what is held down. " + ReportDescription;
  keys.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.contains("id") ? std::optional<int>(body["id"].get<int>()) : std::nullopt;
    const auto text = QString::fromStdString(body.value("text", std::string()));

    auto readNames = [&body](const char* field) {
      QStringList names;

      for (const auto& name : body.value(field, nlohmann::json::array()))
        names << QString::fromStdString(name.get<std::string>());

      return names;
    };

    const auto keyNames = readNames("keys");
    const auto down = readNames("down");
    const auto up = readNames("up");

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      if (down.isEmpty() && up.isEmpty())
        return driver.PressKeys(id, text, keyNames);

      if (text.isEmpty() && keyNames.isEmpty())
        return driver.HoldKeys(down, up);

      // In the order the description gives: released keys first, held ones last.
      QStringList notes;

      if (!up.isEmpty())
        notes << driver.HoldKeys({}, up);

      notes << driver.PressKeys(id, text, keyNames);

      if (!down.isEmpty())
        notes << driver.HoldKeys(down, {});

      return notes.join(' ');
    });
  };
  routes.push_back(keys);

  RestRoute gesture;
  gesture.Method = "POST";
  gesture.Path = "/gui/gesture";
  gesture.Summary = "Click or drag at points of a widget";
  gesture.Description =
    "Body: {id, points, button?, modifiers?, double?, press?, release?, timeout?}. points is [[x, y], ...] in "
    "the pixel coordinates of the widget's screenshot (origin at the top left), so take one with grid=true "
    "first. The mouse moves to the first point and rests there a moment, so that controls see where it is. One "
    "point is a click there; with more, the button is pressed at the first, moved through the others in small "
    "steps, and released at the last. double: true ends with a double-click at the last point. A button that an "
    "earlier gesture holds stays down, so two buttons can be down at once. A drag that starts on an item that can "
    "be dragged, or inside a popup, is refused: use POST /gui/drop. For "
    "render windows (placing points, drawing, moving the crosshair, turning the 3D scene) and for anything else "
    "that is operated at a position, like the level window. release: false keeps the button pressed at the last "
    "point, to look at the application in the middle of a drag; a later gesture with press: false moves on and "
    "releases it. With both false the mouse only moves, which is hovering at a position. button and modifiers "
    "as for POST /gui/click. " + ReportDescription;
  gesture.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();

    QmitkGuiDriver::Gesture input;
    input.WidgetId = body.at("id").get<int>();

    for (const auto& point : body.at("points"))
      input.Points.emplace_back(point.at(0).get<double>(), point.at(1).get<double>());

    input.Button = ParseButton(body, request.Path);
    input.Modifiers = ParseModifiers(body, request.Path);
    input.DoubleClick = body.value("double", false);
    input.Press = body.value("press", true);
    input.Release = body.value("release", true);

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.PerformGesture(input);
    });
  };
  routes.push_back(gesture);

  RestRoute drop;
  drop.Method = "POST";
  drop.Path = "/gui/drop";
  drop.Summary = "Drag items of a list, tree or table and drop them on a widget";
  drop.Description =
    "Body: {id, item?, target, targetItem?, point?, place?, action?, timeout?}. Drag and drop without the drag "
    "loop of the system, which would wait for the real mouse: id is the list, tree or table to drag from, like "
    "the Data Manager; item drags that item, or the selection if the item is part of it, as a press on it would; "
    "without item, the selection. target is the widget to drop on, like a render window or the same tree; "
    "targetItem an item of it, place on (default), above or below that item, which a tree tells apart for "
    "reordering; or point [x, y] in the pixels of the target's screenshot. action (copy, move or link) limits what "
    "the drag offers, which is otherwise what the source offers. The target gets the drag and the drop as from the "
    "window system; what it accepted follows in the report. Anything else than items cannot be dragged, and POST "
    "/gui/gesture refuses drags that would start the drag of the system. " + ReportDescription;
  drop.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto sourceId = body.at("id").get<int>();
    const auto item = QString::fromStdString(body.value("item", std::string()));
    const auto targetId = body.at("target").get<int>();
    const auto targetItem = QString::fromStdString(body.value("targetItem", std::string()));

    const auto point = body.contains("point")
      ? std::optional<QPointF>(QPointF(body["point"].at(0).get<double>(), body["point"].at(1).get<double>()))
      : std::nullopt;

    const auto placeName = body.value("place", std::string("on"));
    auto place = QmitkGuiDriver::DropPlace::On;

    if (placeName == "above")
    {
      place = QmitkGuiDriver::DropPlace::Above;
    }
    else if (placeName == "below")
    {
      place = QmitkGuiDriver::DropPlace::Below;
    }
    else if (placeName != "on")
    {
      throw RestException(ErrorResponse::InvalidRequest("place must be on, above or below.", request.Path));
    }

    const auto actionName = body.value("action", std::string());
    Qt::DropActions actions = Qt::IgnoreAction;

    if (actionName == "copy")
    {
      actions = Qt::CopyAction;
    }
    else if (actionName == "move")
    {
      actions = Qt::MoveAction;
    }
    else if (actionName == "link")
    {
      actions = Qt::LinkAction;
    }
    else if (!actionName.empty())
    {
      throw RestException(ErrorResponse::InvalidRequest("action must be copy, move or link.", request.Path));
    }

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.Drop(sourceId, item, targetId, targetItem, point, place, actions);
    });
  };
  routes.push_back(drop);

  RestRoute hover;
  hover.Method = "POST";
  hover.Path = "/gui/hover";
  hover.Summary = "Move the mouse onto a widget";
  hover.Description =
    "Body: {id, item?, leave?, timeout?}. Moves the mouse onto the widget without clicking, with item onto "
    "that item of a list, tree or table. Some controls only show while the mouse is over them, like the menu "
    "bars in the corners of a render window. leave: true moves the mouse out of the widget's window instead. "
    "For a position inside a widget, use POST /gui/gesture with press and release false. " + ReportDescription;
  hover.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const auto item = QString::fromStdString(body.value("item", std::string()));
    const auto leave = body.value("leave", false);

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.Hover(id, leave, item);
    });
  };
  routes.push_back(hover);

  RestRoute toolTip;
  toolTip.Method = "POST";
  toolTip.Path = "/gui/tooltip";
  toolTip.Summary = "Read the tool tip where the mouse rests";
  toolTip.Description =
    "Body: {id, item?, point?, timeout?}. Moves the mouse onto the widget, with item onto that item of a list, "
    "tree or table, with point [x, y] to that point of the widget's screenshot, and asks what is there for its "
    "tool tip as Qt does when the mouse rests, also a disabled control. note quotes the tool tip that shows, or "
    "says that none does; the tool tip is hidden again. For tool tips that a view computes while the mouse moves, "
    "like those of headers, plots and the level window; listings give the fixed ones already. " + ReportDescription;
  toolTip.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const auto item = QString::fromStdString(body.value("item", std::string()));

    const auto point = body.contains("point")
      ? std::optional<QPointF>(QPointF(body["point"].at(0).get<double>(), body["point"].at(1).get<double>()))
      : std::nullopt;

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.ShowToolTip(id, item, point);
    });
  };
  routes.push_back(toolTip);

  RestRoute scroll;
  scroll.Method = "POST";
  scroll.Path = "/gui/scroll";
  scroll.Summary = "Turn the mouse wheel over a widget";
  scroll.Description =
    "Body: {id, steps, modifiers?, timeout?}. steps is the number of notches; positive ones turn the wheel away "
    "from the user, which scrolls a list up. " + ReportDescription;
  scroll.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const auto steps = body.at("steps").get<int>();
    const auto modifiers = ParseModifiers(body, request.Path);

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.Scroll(id, steps, modifiers);
    });
  };
  routes.push_back(scroll);

  RestRoute foreground;
  foreground.Method = "POST";
  foreground.Path = "/gui/foreground";
  foreground.Summary = "Bring a window of the application to the foreground";
  foreground.Description =
    "Body: {id?, timeout?}. Asks the system to show the window of the widget in front of the windows of all "
    "applications and to give it the keyboard; without id, the dialog that waits for an answer, or else the "
    "main window. The other routes do not need it, their input arrives in any case, and it takes the keyboard "
    "from whatever the user of the computer works in. It is for what the system itself only does for the window "
    "in front. note says whether the system complied. " + ReportDescription;
  foreground.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.contains("id") ? std::optional<int>(body["id"].get<int>()) : std::nullopt;

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.BringToForeground(id);
    });
  };
  routes.push_back(foreground);

  RestRoute resize;
  resize.Method = "POST";
  resize.Path = "/gui/resize";
  resize.Summary = "Resize the window of a widget";
  resize.Description =
    "Body: {id, width, height, timeout?}. Gives the window of the widget (the main window, a dialog) a new size "
    "in pixels, as a user does by dragging its frame. The frame belongs to the system, so the size is set "
    "directly. A window keeps at least its minimum size; note names the size it has afterwards. " +
    ReportDescription;
  resize.Handler = [session](const RestRequest& request) {
    const auto body = request.GetJsonBody();
    const auto id = body.at("id").get<int>();
    const QSize size(body.at("width").get<int>(), body.at("height").get<int>());

    return session->Act(request, body, [=](QmitkGuiDriver& driver) {
      return driver.ResizeWindow(id, size);
    });
  };
  routes.push_back(resize);

  RestRoute wait;
  wait.Method = "POST";
  wait.Path = "/gui/wait";
  wait.Summary = "Wait until the application has settled";
  wait.Description =
    "Body: {timeout?}. Does nothing but wait, for example for a task that was still running when the wait of "
    "another route ran out. " + ReportDescription;
  wait.Handler = [session](const RestRequest& request) {
    return session->Act(request, request.GetJsonBody(), [](QmitkGuiDriver&) {
      return QString("Waited.");
    });
  };
  routes.push_back(wait);

  for (auto& route : routes)
    m_RouteIds.push_back(m_Server->AddRoute(std::move(route)));
}

mitk::GuiTestingRoutes::~GuiTestingRoutes()
{
  for (const auto id : m_RouteIds)
    m_Server->RemoveRoute(id);

  // Handlers that requests have reached already keep the session.
  m_Session->Close();
}
