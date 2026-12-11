/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkRestApiWorkbenchRoutes.h"

#include <mitkActionOriginScope.h>
#include <mitkCoreServices.h>
#include <mitkDataNodeSelection.h>
#include <mitkDataStorageEditorInput.h>
#include <mitkErrorResponse.h>
#include <mitkIDataStorageService.h>
#include <mitkIProgressService.h>
#include <mitkIRestServerService.h>
#include <mitkRestGuiThread.h>
#include <mitkRestHelpers.h>
#include <mitkRestWorkbench.h>
#include <mitkRenderingManager.h>
#include <mitkUndoController.h>
#include <mitkVerboseLimitedLinearUndo.h>

#include <berryIEditorDescriptor.h>
#include <berryIEditorReference.h>
#include <berryIEditorRegistry.h>
#include <berryIIntroManager.h>
#include <berryIViewDescriptor.h>
#include <berryIViewPart.h>
#include <berryIViewRegistry.h>
#include <berryIWorkbench.h>
#include <berryIWorkbenchPage.h>
#include <berryIWorkbenchWindow.h>
#include <berryPlatformUI.h>
#include <berryQtSelectionProvider.h>

#include <QmitkPartLock.h>

#include <QApplication>
#include <QDrag>
#include <QItemSelectionModel>
#include <QThread>

#include <algorithm>
#include <optional>

namespace
{
  const QString DataManagerViewId = "org.mitk.views.datamanager";

  /** The editor in which BlueBerry shows the Welcome page, its intro. */
  const QString IntroEditorId = "org.blueberry.ui.internal.introeditor";

  /**
   * The editors that clients may open and close. Others hold what closing
   * would lose, like a report, or need an input of their own.
   */
  const QStringList ManagedEditorIds = {
    "org.mitk.editors.stdmultiwidget",
    "org.mitk.editors.mxnmultiwidget",
    IntroEditorId
  };

  /** The window the user works in, also while another application is active. */
  berry::IWorkbenchWindow::Pointer GetWindow(const std::string& path)
  {
    auto* workbench = berry::PlatformUI::GetWorkbench();
    auto window = workbench->GetActiveWorkbenchWindow();

    if (window.IsNull() && !workbench->GetWorkbenchWindows().isEmpty())
      window = workbench->GetWorkbenchWindows().front();

    if (window.IsNull() || window->GetActivePage().IsNull())
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("WORKBENCH_NOT_AVAILABLE", "Service Unavailable",
        "The Workbench has no window.", 503, path));
    }

    return window;
  }

  nlohmann::json ToJson(const berry::IViewDescriptor::Pointer& view, const berry::IWorkbenchPage::Pointer& page)
  {
    const auto reference = page->FindViewReference(view->GetId());
    const auto part = reference.IsNotNull() ? reference->GetPart(false) : berry::IWorkbenchPart::Pointer();

    return {
      { "id", view->GetId().toStdString() },
      { "label", view->GetLabel().toStdString() },
      { "category", view->GetCategoryPath().join('/').toStdString() },
      { "description", view->GetDescription().toStdString() },
      { "open", reference.IsNotNull() },
      { "visible", part.IsNotNull() && page->IsPartVisible(part) }
    };
  }

  berry::IViewDescriptor::Pointer FindView(const mitk::RestRequest& request)
  {
    const auto id = QString::fromStdString(request.PathParams.at("id"));
    auto view = berry::PlatformUI::GetWorkbench()->GetViewRegistry()->Find(id);

    if (view.IsNull() || view->IsInternal())
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("VIEW_NOT_FOUND", "Not Found",
        "There is no view " + id.toStdString() + ". GET /api/v1/workbench/views lists them.", 404, request.Path));
    }

    return view;
  }

  /** The managed editors that this Workbench has, see ManagedEditorIds. */
  QList<berry::IEditorDescriptor::Pointer> GetManagedEditors()
  {
    auto* workbench = berry::PlatformUI::GetWorkbench();
    QList<berry::IEditorDescriptor::Pointer> editors;

    for (const auto& id : ManagedEditorIds)
    {
      if (id == IntroEditorId && !workbench->GetIntroManager()->HasIntro())
        continue;

      if (const auto editor = workbench->GetEditorRegistry()->FindEditor(id); editor.IsNotNull())
        editors.push_back(editor);
    }

    return editors;
  }

  berry::IEditorDescriptor::Pointer FindEditor(const mitk::RestRequest& request)
  {
    const auto id = QString::fromStdString(request.PathParams.at("id"));
    const auto editors = GetManagedEditors();

    const auto editor = std::find_if(editors.begin(), editors.end(), [&id](const berry::IEditorDescriptor::Pointer& editor) {
      return editor->GetId() == id;
    });

    if (editor == editors.end())
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("EDITOR_NOT_FOUND", "Not Found",
        "There is no editor " + id.toStdString() + " to open or close. GET /api/v1/workbench/editors lists them.", 404, request.Path));
    }

    return *editor;
  }

  QList<berry::IEditorReference::Pointer> FindOpenEditors(const berry::IWorkbenchPage::Pointer& page, const QString& id)
  {
    return page->FindEditors(berry::IEditorInput::Pointer(), id, berry::IWorkbenchPage::MATCH_ID);
  }

  nlohmann::json ToJson(const berry::IEditorDescriptor::Pointer& editor, const berry::IWorkbenchPage::Pointer& page)
  {
    const auto references = FindOpenEditors(page, editor->GetId());

    const bool visible = std::any_of(references.begin(), references.end(), [&page](const berry::IEditorReference::Pointer& reference) {
      const auto part = reference->GetPart(false);
      return part.IsNotNull() && page->IsPartVisible(part);
    });

    return {
      { "id", editor->GetId().toStdString() },
      { "label", editor->GetLabel().toStdString() },
      { "open", !references.isEmpty() },
      { "visible", visible }
    };
  }

  /**
   * Opens a managed editor, or brings it to the top. The keyboard focus stays
   * in a view that has it; an editor that the managed one covers passes it on.
   */
  void OpenManagedEditor(const QString& id, const berry::IWorkbenchPage::Pointer& page, const std::string& path)
  {
    if (id == IntroEditorId)
    {
      // Only the intro manager creates the Welcome page, and it activates it.
      // Activating an editor again would bring it to the top of its stack,
      // over the Welcome page that usually shares that stack.
      const auto activePart = page->GetActivePart();
      berry::PlatformUI::GetWorkbench()->GetIntroManager()->ShowIntro(page->GetWorkbenchWindow(), false);

      if (activePart.Cast<berry::IViewPart>().IsNotNull())
        page->Activate(activePart);

      return;
    }

    // The displays show the active data storage, as when the user opens them from the menu.
    const mitk::CoreServicePointer<mitk::IDataStorageService> service(mitk::CoreServices::GetDataStorageService());

    if (!service)
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("WORKBENCH_NOT_AVAILABLE", "Service Unavailable",
        "The Workbench has no data storage to display.", 503, path));
    }

    const berry::IEditorInput::Pointer input(new mitk::DataStorageEditorInput(service->GetActiveDataStorageReference()));
    page->OpenEditor(input, id, false, berry::IWorkbenchPage::MATCH_ID);
  }

  /**
   * Whether a drag runs. Its QDrag is a child of the widget it started from
   * until the drag has ended. On Windows the drag runs a native loop, which
   * neither raises the loop level nor shows a modal widget.
   */
  bool IsDragRunning()
  {
    const auto widgets = QApplication::topLevelWidgets();

    return std::any_of(widgets.begin(), widgets.end(), [](const QWidget* widget) {
      return widget->findChild<QDrag*>() != nullptr;
    });
  }

  /** Refuses to close a view or an editor while a dialog, a menu or a drag runs. In the GUI thread. */
  void ThrowIfPartMayNotClose(const std::string& path)
  {
    // The event loop of a dialog, of a menu or of a drag, in which this runs,
    // would go on with a part that is gone. A menu's exec() runs one without a
    // modal widget; the Workbench's own loop is the first one.
    if (QApplication::activeModalWidget() != nullptr || QThread::currentThread()->loopLevel() > 1 || IsDragRunning())
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("DIALOG_OPEN", "Conflict",
        "A dialog or a menu of the Workbench is open, or a drag runs. Views and editors can be closed once it has "
        "ended.", 409, path));
    }
  }

  /** Refuses to close a view that something still runs in. In the GUI thread. */
  void ThrowIfViewMayNotClose(const QString& id, const std::string& path)
  {
    ThrowIfPartMayNotClose(path);

    // The program that operates the Workbench works through its own view, and
    // its calls, this one among them, would wait for themselves.
    const auto* lock = QmitkPartLock::GetInstance();

    if (lock->IsLocked() && lock->GetExemptPartId() == id)
    {
      throw mitk::RestException(mitk::ErrorResponse::Create("VIEW_IN_USE", "Conflict",
        "The view " + id.toStdString() + " cannot be closed while the program that works through it operates "
        "the Workbench (" + lock->GetReason().toStdString() + ").", 409, path));
    }
  }

  std::vector<mitk::DataNode::Pointer> GetDataManagerSelection(const std::string& path)
  {
    const auto selection = GetWindow(path)->GetSelectionService()->GetSelection(DataManagerViewId);
    const auto nodeSelection = selection.Cast<const mitk::DataNodeSelection>();

    if (nodeSelection.IsNull())
      return {};

    const auto nodes = nodeSelection->GetSelectedDataNodes();
    return { nodes.begin(), nodes.end() };
  }

  /** For nodes that leave a call in the GUI thread. */
  std::vector<mitk::DataNodeHandle> HoldNodes(const mitk::IRestServerService& server, const std::vector<mitk::DataNode::Pointer>& nodes)
  {
    std::vector<mitk::DataNodeHandle> handles;

    for (const auto& node : nodes)
    {
      if (node.IsNotNull())
        handles.push_back(server.HoldNode(node));
    }

    return handles;
  }

  nlohmann::json ToJson(const std::vector<mitk::DataNodeHandle>& nodes, const mitk::IRestServerService* server)
  {
    auto json = nlohmann::json::array();

    for (const auto& node : nodes)
      json.push_back({ { "uid", server->GetNodeUid(node.get()) }, { "name", node->GetName() } });

    return json;
  }

  mitk::VerboseLimitedLinearUndo* GetHistoryModel()
  {
    return dynamic_cast<mitk::VerboseLimitedLinearUndo*>(mitk::UndoController::GetCurrentUndoModel());
  }

  /** Runs the undo or the redo of the application's Edit menu, if the step on top is the client's own. */
  mitk::RestResponse Step(const mitk::IRestServerService& server, const mitk::RestRequest& request, bool undo)
  {
    return mitk::CallInGuiThread(server, [&request, undo]() {
      return mitk::TakeRestStep(mitk::UndoController::GetCurrentUndoModel(), undo, request.Path);
    });
  }
}

std::vector<mitk::RestRoute> mitk::CreateWorkbenchRoutes(const IRestServerService* server)
{
  std::vector<RestRoute> routes;

  RestRoute views;
  views.Method = "GET";
  views.Path = "/workbench/views";
  views.Summary = "List the views of the Workbench";
  views.Description =
    "Query parameter: open=true (optional) lists only open views. Returns {data: [{id, label, category, "
    "description, open, visible}]}; visible means the view is open and not covered by another one.";
  views.Handler = [server](const RestRequest& request) {
    const auto open = request.GetQueryParam("open").value_or("false");

    if (open != "true" && open != "false")
      throw RestException(ErrorResponse::InvalidRequest("open must be true or false.", request.Path));

    const bool onlyOpen = open == "true";

    return RestResponse::FromData(CallInGuiThread(*server, [&request, onlyOpen]() {
      const auto page = GetWindow(request.Path)->GetActivePage();
      auto json = nlohmann::json::array();

      for (const auto& view : berry::PlatformUI::GetWorkbench()->GetViewRegistry()->GetViews())
      {
        if (view->IsInternal())
          continue;

        auto entry = ToJson(view, page);

        if (!onlyOpen || entry["open"].get<bool>())
          json.push_back(std::move(entry));
      }

      return json;
    }));
  };
  routes.push_back(views);

  RestRoute view;
  view.Method = "GET";
  view.Path = "/workbench/views/:id";
  view.Summary = "Get a view of the Workbench";
  view.Description = "Returns {data: {id, label, category, description, open, visible}}.";
  view.Handler = [server](const RestRequest& request) {
    return RestResponse::FromData(CallInGuiThread(*server, [&request]() {
      return ToJson(FindView(request), GetWindow(request.Path)->GetActivePage());
    }));
  };
  routes.push_back(view);

  RestRoute openView;
  openView.Method = "PATCH";
  openView.Path = "/workbench/views/:id";
  openView.Summary = "Open or close a view of the Workbench";
  openView.Description =
    "Body: {open: true|false}. Opening shows the view in front of the others of its tab group, without "
    "taking the keyboard focus from the user; but if the active view is in that tab group, the active view "
    "stays in front and visible stays false. Closing answers 409 DIALOG_OPEN while a dialog or a menu of the "
    "Workbench is open or a drag runs, and 409 VIEW_IN_USE for the view of a program that operates the Workbench while it does, like "
    "the Agent view while the agent works. Returns {data: view}, as GET does.";
  openView.Handler = [server](const RestRequest& request) {
    const auto body = request.GetJsonBody();

    if (!body.contains("open") || !body["open"].is_boolean())
      throw RestException(ErrorResponse::InvalidRequest("The body needs \"open\": true or false.", request.Path));

    const bool open = body["open"].get<bool>();

    return RestResponse::FromData(CallInGuiThread(*server, [&request, open]() {
      const auto descriptor = FindView(request);
      const auto page = GetWindow(request.Path)->GetActivePage();

      if (open)
      {
        page->ShowView(descriptor->GetId(), QString(), berry::IWorkbenchPage::VIEW_VISIBLE);
      }
      else if (const auto reference = page->FindViewReference(descriptor->GetId()); reference.IsNotNull())
      {
        ThrowIfViewMayNotClose(descriptor->GetId(), request.Path);
        page->HideView(reference);
      }

      return ToJson(descriptor, page);
    }));
  };
  routes.push_back(openView);

  RestRoute editors;
  editors.Method = "GET";
  editors.Path = "/workbench/editors";
  editors.Summary = "List the editors of the Workbench that can be opened and closed";
  editors.Description =
    "The standard display, the MxN display and the Welcome page, as far as the Workbench has them. Other "
    "editors, like those of reports, are not listed. Returns {data: [{id, label, open, visible}]}; visible means "
    "the editor is open and in front of the others.";
  editors.Handler = [server](const RestRequest& request) {
    return RestResponse::FromData(CallInGuiThread(*server, [&request]() {
      const auto page = GetWindow(request.Path)->GetActivePage();
      auto json = nlohmann::json::array();

      for (const auto& editor : GetManagedEditors())
        json.push_back(ToJson(editor, page));

      return json;
    }));
  };
  routes.push_back(editors);

  RestRoute openEditor;
  openEditor.Method = "PATCH";
  openEditor.Path = "/workbench/editors/:id";
  openEditor.Summary = "Open or close an editor of the Workbench";
  openEditor.Description =
    "Body: {open: true|false}. Opening shows the editor in front of the others, also if it is open already. "
    "The keyboard focus stays in a view that has it; an editor that the opened one covers passes it on. "
    "Closing answers 409 DIALOG_OPEN while a dialog or a menu "
    "of the Workbench is open or a drag runs. 404 EDITOR_NOT_FOUND for an editor that GET "
    "/api/v1/workbench/editors does not list. Returns {data: editor}, as GET /api/v1/workbench/editors lists it.";
  openEditor.Handler = [server](const RestRequest& request) {
    const auto body = request.GetJsonBody();

    if (!body.contains("open") || !body["open"].is_boolean())
      throw RestException(ErrorResponse::InvalidRequest("The body needs \"open\": true or false.", request.Path));

    const bool open = body["open"].get<bool>();

    return RestResponse::FromData(CallInGuiThread(*server, [&request, open]() {
      const auto descriptor = FindEditor(request);
      const auto page = GetWindow(request.Path)->GetActivePage();

      if (open)
      {
        OpenManagedEditor(descriptor->GetId(), page, request.Path);
      }
      else if (const auto references = FindOpenEditors(page, descriptor->GetId()); !references.isEmpty())
      {
        ThrowIfPartMayNotClose(request.Path);
        page->CloseEditors(references, false);
      }

      return ToJson(descriptor, page);
    }));
  };
  routes.push_back(openEditor);

  RestRoute selection;
  selection.Method = "GET";
  selection.Path = "/workbench/selection";
  selection.Summary = "Get the data selected in the Data Manager";
  selection.Description =
    "Many views work on the data selected in the Data Manager. Returns {data: [{uid, name}]}.";
  selection.Handler = [server](const RestRequest& request) {
    const auto nodes = CallInGuiThread(*server, [&request, server]() { return HoldNodes(*server, GetDataManagerSelection(request.Path)); });
    return RestResponse::FromData(ToJson(nodes, server));
  };
  routes.push_back(selection);

  RestRoute select;
  select.Method = "PUT";
  select.Path = "/workbench/selection";
  select.Summary = "Select data in the Data Manager";
  select.Description =
    "Body: {uids: [uid, ...]}; an empty list clears the selection. Needs the Data Manager to be open. The Data "
    "Manager shows the selection; other views that follow the selection pick it up once the Data Manager becomes "
    "the active part, for example when the user clicks into it. Returns {data: [{uid, name}]}, as GET does.";
  select.Handler = [server](const RestRequest& request) {
    const auto body = request.GetJsonBody();

    if (!body.contains("uids") || !body["uids"].is_array())
      throw RestException(ErrorResponse::InvalidRequest("The body needs \"uids\", a list of node UIDs.", request.Path));

    std::vector<DataNodeHandle> nodes;

    for (const auto& uid : body["uids"])
    {
      if (!uid.is_string())
        throw RestException(ErrorResponse::InvalidRequest("Each entry of \"uids\" must be a node UID, a string.", request.Path));

      nodes.push_back(FindRestNode(*server, uid.get<std::string>(), request.Path));
    }

    const auto selected = CallInGuiThread(*server, [&request, &nodes, server]() {
      const auto dataManager = GetWindow(request.Path)->GetActivePage()->FindView(DataManagerViewId);

      if (dataManager.IsNull())
      {
        throw RestException(ErrorResponse::Create("VIEW_NOT_OPEN", "Conflict",
          "The Data Manager is not open. Open it with PATCH /api/v1/workbench/views/" +
          DataManagerViewId.toStdString() + ".", 409, request.Path));
      }

      const auto provider = dataManager->GetSite()->GetSelectionProvider().Cast<berry::QtSelectionProvider>();

      if (provider.IsNull())
        throw RestException(ErrorResponse::InternalError("The Data Manager has no selection to set.", request.Path));

      std::vector<DataNode::Pointer> toSelect;

      for (const auto& node : nodes)
        toSelect.emplace_back(node.get());

      provider->SetSelection(mitk::DataNodeSelection::ConstPointer(new mitk::DataNodeSelection(toSelect)), QItemSelectionModel::ClearAndSelect);

      // The Data Manager derives the "selected" properties from the
      // selection service, which lags behind when the selection is set from
      // outside, so they are set again afterwards, for the nodes it took.
      const auto taken = GetDataManagerSelection(request.Path);

      for (const auto& node : taken)
      {
        if (node.IsNotNull())
          node->SetSelected(true);
      }

      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
      return HoldNodes(*server, taken);
    });

    return RestResponse::FromData(ToJson(selected, server));
  };
  routes.push_back(select);

  RestRoute history;
  history.Method = "GET";
  history.Path = "/workbench/history";
  history.Summary = "List what undo and redo would revert or repeat";
  history.Description =
    "The history of the application's Edit menu, which covers changes of segmentations, but not adding or "
    "removing data. Returns {data: {undo: [{description, own}], redo: [{description, own}]}}, most recent first. "
    "own tells whether you made the step; undo and redo take only your own steps, the steps of the user and of "
    "other clients stay for them.";
  history.Handler = [server](const RestRequest&) {
    return RestResponse::FromData(CallInGuiThread(*server, []() { return DescribeRestHistory(GetHistoryModel()); }));
  };
  routes.push_back(history);

  RestRoute undo;
  undo.Method = "POST";
  undo.Path = "/workbench/undo";
  undo.Summary = "Undo the last change, as Edit > Undo does";
  undo.Description =
    "Returns {data: {undone, undo, redo}}: undone is the description of the step that was undone, undo and redo "
    "are the history as GET /api/v1/workbench/history lists it afterwards. Takes the step on top of the history "
    "only if it is your own. 409 NOTHING_TO_UNDO if there is nothing to undo, 409 NOT_YOUR_STEP if the step on top "
    "was made by the user or by another client: ask the user to undo it.";
  undo.Handler = [server](const RestRequest& request) { return Step(*server, request, true); };
  routes.push_back(undo);

  RestRoute redo;
  redo.Method = "POST";
  redo.Path = "/workbench/redo";
  redo.Summary = "Redo the last undone change, as Edit > Redo does";
  redo.Description =
    "Returns {data: {redone, undo, redo}}: redone is the description of the step that was redone, undo and redo "
    "are the history as GET /api/v1/workbench/history lists it afterwards. Takes the step on top of the history "
    "only if it is your own. 409 NOTHING_TO_REDO if there is nothing to redo, 409 NOT_YOUR_STEP if the step on top "
    "was made by the user or by another client: ask the user to redo it.";
  redo.Handler = [server](const RestRequest& request) { return Step(*server, request, false); };
  routes.push_back(redo);

  RestRoute tasks;
  tasks.Method = "GET";
  tasks.Path = "/workbench/tasks";
  tasks.Summary = "List the tasks that run, as the progress notifications show them";
  tasks.Description =
    "Downloads, loading models and computations, whether the user started them or a request did. Returns "
    "{data: [{id, name, progress (0 to 1, or null if unknown), seconds, own, cancelable, cancel_requested}]}: own "
    "tells whether you started the task. While a task runs, the Workbench may answer slowly; wait for it before relying on its results.";
  tasks.Handler = [](const RestRequest&) {
    auto json = nlohmann::json::array();

    for (const auto& task : CoreServices::GetProgressService()->GetActiveTasks())
    {
      if (!task.Finished)
        json.push_back(ToRestJson(task));
    }

    return RestResponse::FromData(json);
  };
  routes.push_back(tasks);

  RestRoute cancelTask;
  cancelTask.Method = "DELETE";
  cancelTask.Path = "/workbench/tasks/:id";
  cancelTask.Summary = "Cancel a task, as the cancel button of its progress notification does";
  cancelTask.Description =
    "Cancels only a task that you started. Returns {data: task}, or 409 NOT_YOUR_TASK if the user or another "
    "client started the task: ask the user to cancel it. 409 TASK_NOT_CANCELABLE if the task cannot be canceled.";
  cancelTask.Handler = [](const RestRequest& request) {
    const auto task = FindRestTask(*CoreServices::GetProgressService(), request.PathParams.at("id"), request.Path);

    if (!task.has_value())
    {
      throw RestException(ErrorResponse::Create("TASK_NOT_FOUND", "Not Found",
        "There is no running task " + request.PathParams.at("id") + ".", 404, request.Path));
    }

    if (task->Origin != ActionOriginScope::GetCurrent())
    {
      throw RestException(ErrorResponse::Create("NOT_YOUR_TASK", "Conflict",
        "The task \"" + task->Name + "\" is not yours. Ask the user to cancel it.", 409, request.Path));
    }

    if (!task->Cancelable)
      throw RestException(ErrorResponse::Create("TASK_NOT_CANCELABLE", "Conflict", "The task cannot be canceled.", 409, request.Path));

    CoreServices::GetProgressService()->RequestCancel(task->Id);

    auto json = ToRestJson(*task);
    json["cancel_requested"] = true;
    return RestResponse::FromData(json);
  };
  routes.push_back(cancelTask);

  return routes;
}
