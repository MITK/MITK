/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitknnInteractiveToolGUI.h>
#include <ui_QmitknnInteractiveToolGUI.h>

#include <mitkCoreServices.h>
#include <mitkIPreferences.h>
#include <mitkIPreferencesService.h>
#include <mitkLabelSetImageConverter.h>
#include <mitkProgressTask.h>
#include <mitknnInteractiveInstall.h>
#include <mitknnInteractiveInteractor.h>
#include <mitknnInteractiveModel.h>
#include <mitknnInteractiveVersion.h>
#include <mitkPythonHelper.h>
#include <mitkPythonPackageUpdatePrompt.h>
#include <mitkToolManagerProvider.h>
#include <mitkTorchDevice.h>

#include <QmitkMultiLabelInspector.h>
#include <QmitknnInteractiveInstallModeDialog.h>
#include <QmitkPipInstallDialog.h>
#include <mitkPipPackageInfo.h>
#include <QmitkIconTheme.h>
#include <QmitkLinkHandler.h>

#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColor>
#include <QCoreApplication>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QScopeGuard>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <algorithm>
#include <string>
#include <utility>

MITK_TOOL_GUI_MACRO(MITKPYTHONSEGMENTATIONUI_EXPORT, QmitknnInteractiveToolGUI, "")

namespace
{
  constexpr auto LINE_HEIGHT_STYLE = "style='line-height: 1.25'";

  // Once-per-application-run guard for the network-backed model-switch prompt
  // in Install(). Set after the first attempt, successful or not, so a
  // permanently offline machine pays the failed network attempt only once per
  // run; a temporarily offline user gets the check again on the next
  // application start. Process-static on purpose: the tool GUI is recreated on
  // every tool activation and the answer does not change within one run.
  bool modelSwitchCheckDone = false;

  // Qt::Key_A..Qt::Key_Z are 0x41..0x5a and coincide with the ASCII codes
  // of the uppercase letters, so the same constant drives the QShortcut,
  // the tooltip hint, and the label suffix.
  constexpr Qt::Key RESET_KEY       = Qt::Key_R;
  constexpr Qt::Key UNDO_KEY        = Qt::Key_U;
  constexpr Qt::Key CONFIRM_KEY     = Qt::Key_C;
  constexpr Qt::Key PROMPT_TYPE_KEY = Qt::Key_T;
  constexpr Qt::Key POINT_KEY       = Qt::Key_P;
  constexpr Qt::Key BOX_KEY         = Qt::Key_B;
  constexpr Qt::Key SCRIBBLE_KEY    = Qt::Key_S;
  constexpr Qt::Key LASSO_KEY       = Qt::Key_L;
  constexpr Qt::Key VISIBILITY_KEY  = Qt::Key_V;

  QChar KeyChar(Qt::Key key)
  {
    return QChar(static_cast<int>(key));
  }

  QString LabelWithShortcut(const QString& baseText, Qt::Key key)
  {
    return QString("%1 (%2)").arg(baseText, KeyChar(key));
  }

  void BindShortcut(QWidget* parent, Qt::Key key, QPushButton* button,
                    const QString& tooltipTemplate)
  {
    button->setToolTip(tooltipTemplate.arg(KeyChar(key)));
    auto shortcut = new QShortcut(QKeySequence(key), parent);
    QObject::connect(shortcut, &QShortcut::activated, button, &QPushButton::click);
  }

  void SetIcon(QAbstractButton* button, const char* icon)
  {
    button->setIcon(QmitkIconTheme::GetIcon(QString(":/nnInteractive/%1").arg(icon)));
  }

  QCursor CreateCursor(const std::string& svg)
  {
    QPixmap pixmap;
    pixmap.loadFromData(QByteArray(svg.data(), svg.size()));
    return QCursor(pixmap, 0, 0);
  }

  QIcon ColorSwatchIcon(const mitk::Color& color)
  {
    // Keep the icon size fixed but draw a smaller centered square so the swatch
    // reads as a compact color chip rather than filling the whole icon area.
    constexpr int iconSize = 16;
    constexpr int swatchSize = 10;
    constexpr int offset = (iconSize - swatchSize) / 2;

    QPixmap pixmap(iconSize, iconSize);
    pixmap.fill(Qt::transparent);

    {
      QPainter painter(&pixmap);
      painter.fillRect(offset, offset, swatchSize, swatchSize, QColor(
        static_cast<int>(color.GetRed() * 255),
        static_cast<int>(color.GetGreen() * 255),
        static_cast<int>(color.GetBlue() * 255)));
    }

    return QIcon(pixmap);
  }

  mitk::TimeStepType GetCurrentTimeStep(const mitk::BaseData* data)
  {
    const auto* renderingManager = mitk::RenderingManager::GetInstance();
    const auto* timeNavigationController = renderingManager->GetTimeNavigationController();
    const auto timePoint = timeNavigationController->GetSelectedTimePoint();
    const auto geometry = data->GetTimeGeometry();

    return geometry->TimePointToTimeStep(timePoint);
  }

  // The modification time of the group image of the label, which changes with
  // the content of every label of the group.
  itk::ModifiedTimeType GetLabelContentTime(const mitk::MultiLabelSegmentation* segmentation,
    mitk::MultiLabelSegmentation::LabelValueType labelValue)
  {
    if (segmentation == nullptr || !segmentation->ExistLabel(labelValue))
      return 0;

    return segmentation->GetGroupImage(segmentation->GetGroupIndexOfLabel(labelValue))->GetMTime();
  }
}

QmitknnInteractiveToolGUI::QmitknnInteractiveToolGUI()
  : QmitkSegWithPreviewToolGUIBase(false, false),
    m_Ui(std::make_unique<Ui::QmitknnInteractiveToolGUI>()),
    m_PromptTypeButtonGroup(new QButtonGroup(this)),
    m_PromptType(PromptType::Positive)
{
  m_EnableConfirmSegBtnFnc = [this](bool enabled)
  {
    if (auto tool = this->GetTool(); tool != nullptr && !tool->HasResultToConfirm())
      return false;

    return enabled;
  };
}

QmitknnInteractiveToolGUI::~QmitknnInteractiveToolGUI()
{
  this->UncheckOtherInteractorButtons(nullptr); // Ensure override cursor restoration.

  // Note: unused-auto-label cleanup is handled on the tool's DeactivatedEvent
  // (deferred via QTimer::singleShot), not here. Running RemoveLabel in the
  // destructor is unsafe because Qt widgets and itk::Object observers may be
  // in a partially-destructed state during application shutdown, which
  // causes crashes when segmentation events fan out to dead observers.

  this->StopObservingTargetSegmentation();
  this->UnsubscribeFromTool(this->GetTool());

  if (m_Preferences != nullptr)
  {
    m_Preferences->OnPropertyChanged -=
      mitk::MessageDelegate1<QmitknnInteractiveToolGUI, const mitk::IPreferences::ChangeEvent&>(
        this, &QmitknnInteractiveToolGUI::OnPreferenceChangedEvent);
  }
}

void QmitknnInteractiveToolGUI::InitializeUI(QBoxLayout* mainLayout)
{
  m_Panel = new QWidget(this);
  mainLayout->addWidget(m_Panel);
  m_Ui->setupUi(m_Panel);

  SetIcon(m_Ui->settingsButton, "Gear");
  SetIcon(m_Ui->resetButton, "Reset");
  SetIcon(m_Ui->undoButton, "Undo");
  SetIcon(m_Ui->positiveButton, "Positive");
  SetIcon(m_Ui->negativeButton, "Negative");

  connect(m_Ui->initializeButton, &QPushButton::toggled, this, &Self::OnInitializeButtonToggled);
  connect(m_Ui->settingsButton, &QPushButton::clicked, this, &Self::OnSettingsButtonClicked);
  connect(m_Ui->resetButton, &QPushButton::clicked, this, &Self::OnResetInteractionsButtonClicked);
  connect(m_Ui->undoButton, &QPushButton::clicked, this, &Self::OnUndoButtonClicked);

  this->InitializePromptType();
  this->InitializeInteractorButtons();

  m_Ui->autoRefineCheckBox->setChecked(this->GetTool()->GetAutoRefine());
  connect(m_Ui->autoRefineCheckBox, &QCheckBox::toggled, this, &Self::OnAutoRefineCheckBoxToggled);

  m_Ui->autoZoomCheckBox->setChecked(this->GetTool()->GetAutoZoom());
  connect(m_Ui->autoZoomCheckBox, &QCheckBox::toggled, this, &Self::OnAutoZoomCheckBoxToggled);

  this->UpdateModelLicenseDisplay(std::nullopt);

  Superclass::InitializeUI(mainLayout);

  // TODO: Once we agree on a common shortcut concept, the confirm binding
  // should be moved to the base class.

  auto confirmButton = this->GetConfirmSegmentationButton();

  // Tells the confirms of this GUI from those of other callers, see
  // OnConfirmCleanUp().
  disconnect(confirmButton, SIGNAL(clicked()), this, SLOT(OnAcceptPreview()));
  connect(confirmButton, &QPushButton::clicked, this, [this]() {
    m_ConfirmingFromPanel = true;

    // A confirmation that updates the preview first transfers after this
    // returns, see BusyStateChanged().
    const auto restore = qScopeGuard([this] {
      if (const auto* tool = this->GetTool(); tool == nullptr || !tool->IsUpdating())
        m_ConfirmingFromPanel = false;
    });

    this->OnAcceptPreview();
  });

  BindShortcut(this, RESET_KEY, m_Ui->resetButton, "Press %1 to reset all interactions");
  BindShortcut(this, UNDO_KEY, m_Ui->undoButton, "Press %1 to undo the last interaction");
  BindShortcut(this, CONFIRM_KEY, confirmButton, "Press %1 to confirm a segmentation");

  // The preview-visibility checkbox is text-less, so BindShortcut (which clicks
  // a button and sets its tooltip) does not apply; toggle the base-class
  // checkbox directly, mirroring the prompt-type toggle.
  this->GetPreviewVisibilityCheckBox()->setToolTip(
    QString("Press %1 to toggle the preview visibility").arg(KeyChar(VISIBILITY_KEY)));

  auto toggleVisibility = new QShortcut(QKeySequence(VISIBILITY_KEY), this);
  connect(toggleVisibility, &QShortcut::activated, this,
          [this]() { this->GetPreviewVisibilityCheckBox()->click(); });

  // Cache the base label of each shortcut-bound widget as seen from the
  // .ui file. The cache is the single source of truth for ApplyShortcutLabels,
  // so repeated invocations never accumulate suffixes. The confirm button is
  // handled separately by UpdateConfirmButtonLabel, whose text also reflects
  // the active target label.

  m_ShortcutLabels = {
    { m_Ui->resetButton,    RESET_KEY,    m_Ui->resetButton->text() },
    { m_Ui->undoButton,     UNDO_KEY,     m_Ui->undoButton->text() },
    { m_Ui->pointButton,    POINT_KEY,    m_Ui->pointButton->text() },
    { m_Ui->boxButton,      BOX_KEY,      m_Ui->boxButton->text() },
    { m_Ui->scribbleButton, SCRIBBLE_KEY, m_Ui->scribbleButton->text() },
    { m_Ui->lassoButton,    LASSO_KEY,    m_Ui->lassoButton->text() },
  };
  m_PromptTypeBaseTitle = m_Ui->promptTypeGroupBox->title();
  m_PreviewLabelBaseText = this->GetPreviewLabel()->text();

  auto prefService = mitk::CoreServices::GetPreferencesService();
  m_Preferences = prefService->GetSystemPreferences()->Node("org.mitk.views.segmentation");
  m_Preferences->OnPropertyChanged +=
    mitk::MessageDelegate1<QmitknnInteractiveToolGUI, const mitk::IPreferences::ChangeEvent&>(
      this, &QmitknnInteractiveToolGUI::OnPreferenceChangedEvent);

  this->ApplyShortcutLabels();
  this->UpdateConfirmButtonLabel();
  this->UpdateInitializeButtonText();
}

void QmitknnInteractiveToolGUI::EnableInitializeButtons(bool enabled)
{
  m_Ui->initializeButton->setEnabled(enabled);
  m_Ui->settingsButton->setEnabled(enabled);
}

void QmitknnInteractiveToolGUI::OnAutoRefineCheckBoxToggled(bool checked)
{
  this->GetTool()->SetAutoRefine(checked);
}

void QmitknnInteractiveToolGUI::OnAutoZoomCheckBoxToggled(bool checked)
{
  this->GetTool()->SetAutoZoom(checked);
}

void QmitknnInteractiveToolGUI::InitializePromptType()
{
  m_PromptType = m_Ui->positiveButton->isChecked()
    ? PromptType::Positive
    : PromptType::Negative;

  m_PromptTypeButtonGroup->addButton(m_Ui->positiveButton);
  m_PromptTypeButtonGroup->setId(m_Ui->positiveButton, static_cast<int>(PromptType::Positive));

  m_PromptTypeButtonGroup->addButton(m_Ui->negativeButton);
  m_PromptTypeButtonGroup->setId(m_Ui->negativeButton, static_cast<int>(PromptType::Negative));

  connect(m_PromptTypeButtonGroup, &QButtonGroup::idClicked, [this](int id) {
    if (id != static_cast<int>(m_PromptType))
    {
      m_PromptType = static_cast<PromptType>(id);
      this->OnPromptTypeChanged();
    }
  });

  // Set shortcut to toggle the prompt type.

  const QString toolTip = QString("Press %1 to switch the prompt types").arg(KeyChar(PROMPT_TYPE_KEY));
  m_Ui->positiveButton->setToolTip(toolTip);
  m_Ui->negativeButton->setToolTip(toolTip);

  auto togglePromptType = new QShortcut(QKeySequence(PROMPT_TYPE_KEY), this);

  connect(togglePromptType, &QShortcut::activated, this, [this]() {
    if (m_Ui->positiveButton->isChecked())
    {
      m_PromptTypeButtonGroup->button(static_cast<int>(PromptType::Negative))->click();
    }
    else
    {
      m_PromptTypeButtonGroup->button(static_cast<int>(PromptType::Positive))->click();
    }
  });
}

void QmitknnInteractiveToolGUI::InitializeInteractorButtons()
{
  // Set shortcuts to toggle interactor buttons.

  BindShortcut(this, POINT_KEY,    m_Ui->pointButton,    "Press %1 to toggle the point interaction");
  BindShortcut(this, BOX_KEY,      m_Ui->boxButton,      "Press %1 to toggle the box interaction");
  BindShortcut(this, SCRIBBLE_KEY, m_Ui->scribbleButton, "Press %1 to toggle the scribble interaction");
  BindShortcut(this, LASSO_KEY,    m_Ui->lassoButton,    "Press %1 to toggle the lasso interaction");

  m_InteractorButtons[InteractionType::Point] = m_Ui->pointButton;
  m_InteractorButtons[InteractionType::Box] = m_Ui->boxButton;
  m_InteractorButtons[InteractionType::Scribble] = m_Ui->scribbleButton;
  m_InteractorButtons[InteractionType::Lasso] = m_Ui->lassoButton;

  for (const auto& [interactionType, button] : m_InteractorButtons)
  {
    auto interactor = this->GetTool()->GetInteractor(interactionType);
    auto icon = interactor->GetIcon();

    if (!icon.empty())
      button->setIcon(QmitkIconTheme::GetIcon(QByteArray(icon.data(), icon.size())));

    connect(button, &QPushButton::toggled, [this, interactionType](bool checked) {
      this->OnInteractorToggled(interactionType, checked);
    });
  }
}

bool QmitknnInteractiveToolGUI::Install()
{
  const auto venvName = this->GetTool()->GetVirtualEnvName();

  // If the venv already exists with nnInteractive installed, skip the install
  // dialog: reconcile the recorded install mode, run the version check, and offer
  // an in-place update if one is needed.
  if (mitk::PythonHelper::VirtualEnvExists(venvName))
  {
    bool isInstalled = false;
    bool localAvailable = false;

    try
    {
      mitk::PythonPackage::PackageProbe probe(venvName);
      isInstalled = probe.HasModule("nnInteractive");

      if (isInstalled)
      {
        // The full distribution provides local inference, the client-only one
        // shares its import name. Reconcile the recorded install mode with what
        // is actually installed (e.g. a venv built by a different MITK version)
        // so the GUI and preferences adapt correctly.
        localAvailable = probe.HasDistribution("nnInteractive");
        const std::string installMode = localAvailable ? "full" : "client";

        if (m_Preferences->Get("nnInteractive/installMode", "full") != installMode)
          m_Preferences->Put("nnInteractive/installMode", installMode);

        // Client-only can only run remote sessions; keep the inference mode consistent.
        if (!localAvailable && m_Preferences->Get("nnInteractive/inferenceMode", "local") != "remote")
          m_Preferences->Put("nnInteractive/inferenceMode", "remote");

        const std::string distributionName = localAvailable ? "nnInteractive" : "nninteractive-client";

        // A reused virtual environment can hold an nnInteractive that predates this
        // MITK build (the venv survives MITK upgrades).
        const auto outcome = mitk::PythonPackage::CheckVersionAndOfferUpdate(this->window(), probe,
          "nnInteractive", distributionName, mitk::nnInteractive::SupportedVersions(), mitk::nnInteractive::BuildUpgradeSpec(venvName, !localAvailable));

        if (outcome == mitk::PythonPackage::VersionCheckOutcome::Aborted)
          return false;
      }
    }
    catch (const mitk::Exception& e)
    {
      mitk::PythonPackage::ShowInitializationError(this->window(), "nnInteractive", e);
      return false;
    }

    if (isInstalled)
    {
      // Offer to adopt a newer recommended model checkpoint (full + local only).
      this->MaybePromptModelSwitch(localAvailable);
      return true;
    }
  }

  // Fresh install: let the user choose between a full and a client-only install.
  QmitknnInteractiveInstallModeDialog modeDialog(this->window());

  if (modeDialog.exec() != QDialog::Accepted)
    return false;

  const bool clientOnly =
    modeDialog.SelectedMode() == QmitknnInteractiveInstallModeDialog::Mode::ClientOnly;

  auto spec = mitk::nnInteractive::BuildInstallSpec(m_Preferences, venvName, clientOnly);

  QmitkPipInstallDialog dialog(spec, this->window());

  if (dialog.exec() != QDialog::Accepted)
    return false;

  // Record the chosen mode so the GUI and preferences adapt; a client-only install
  // can only run remote sessions, so force the inference mode accordingly.
  m_Preferences->Put("nnInteractive/installMode", clientOnly ? "client" : "full");

  if (clientOnly)
  {
    m_Preferences->Put("nnInteractive/inferenceMode", "remote");

    // Client-only runs inference on a remote server. If none is configured yet
    // (the common case right after a first install), guide the user to set one now
    // rather than letting StartSession() fail with a bare "no server URL" error.
    if (m_Preferences->Get("nnInteractive/serverUrl", "").empty())
    {
      QMessageBox::information(this->window(), "nnInteractive",
        QString(
          "<h3 %1>Configure a server</h3>"
          "<p %1>Client-only mode runs nnInteractive on a remote server. Set the "
          "server URL (and an API key, if the server requires one) to continue.</p>")
          .arg(LINE_HEIGHT_STYLE));

      // Opens the nnInteractive preference page modally; the user can set the
      // server URL here.
      this->OnSettingsButtonClicked();

      // Still unset: stop before starting a session that would only fail. The user
      // can configure the server and click Initialize again.
      if (m_Preferences->Get("nnInteractive/serverUrl", "").empty())
        return false;
    }
  }

  return true;
}

void QmitknnInteractiveToolGUI::MaybePromptModelSwitch(bool localAvailable)
{
  if (!localAvailable || m_Preferences == nullptr)
    return;

  // Only relevant for local inference with the managed (Hugging Face) model source;
  // a remote server and a local checkpoint folder both pick their own model.
  if (m_Preferences->Get("nnInteractive/inferenceMode", "local") == "remote")
    return;

  if (m_Preferences->Get("nnInteractive/modelSource", "huggingface") == "local")
    return;

  // The manifest refresh hits the network behind a visible progress dialog, so
  // check at most once per application run.
  if (modelSwitchCheckDone)
    return;

  const auto selectedId = m_Preferences->Get("nnInteractive/modelCheckpoint", "");

  // CheckModelUpdate spins up a subprocess and refreshes the manifest over the
  // network; it drives that behind a modal progress dialog so the Workbench
  // stays responsive and the user can cancel.
  const auto check = mitk::nnInteractive::CheckModelUpdate(this->GetTool()->GetVirtualEnvName(), selectedId, this->window());

  // Attempt-based: even an Unknown result (offline without a cached manifest,
  // or the user cancelled the progress dialog) counts, so the dialog does not
  // reappear on every initialize of this run.
  modelSwitchCheckDone = true;

  if (check.Status != mitk::nnInteractive::ModelUpdateStatus::UpdateAvailable)
    return;

  const auto current = check.CurrentId.empty()
    ? QStringLiteral("the default")
    : QString::fromStdString(check.CurrentId);

  QMessageBox messageBox(QMessageBox::Information, "nnInteractive",
    QString(
      "<h3 %1>A newer model checkpoint is available</h3>"
      "<p %1>nnInteractive now recommends the model <em>%2</em>; you are using <em>%3</em>.</p>"
      "<p %1>Switch to the recommended model? It will be downloaded during "
      "initialization if it is not already available.</p>")
      .arg(LINE_HEIGHT_STYLE)
      .arg(QString::fromStdString(check.RecommendedId))
      .arg(current),
    QMessageBox::NoButton, this->window());
  auto* switchButton = messageBox.addButton("Switch", QMessageBox::AcceptRole);
  messageBox.addButton("Keep current", QMessageBox::RejectRole);
  messageBox.setDefaultButton(switchButton);
  messageBox.exec();

  if (messageBox.clickedButton() == switchButton)
  {
    // No session is running yet (this runs in Install(), before StartSession), so
    // the session-defining-preference observer is a harmless no-op here.
    m_Preferences->Put("nnInteractive/modelCheckpoint", check.RecommendedId);
  }
}

void QmitknnInteractiveToolGUI::OnInitializeButtonToggled(bool checked)
{
  if (!checked)
  {
    // The button is a toggle: unchecking it uninitializes. AbortSession() ends the
    // session and also clears the interaction prompts and preview and refreshes the
    // views (a bare EndSession() would leave them on screen), then fires
    // SessionEndedEvent -> OnSessionEnded(), which reverts the session-dependent
    // controls and the button label. No confirmation prompt, matching Reset and
    // tool deactivation, which also discard unconfirmed work silently.
    this->GetTool()->AbortSession();
    return;
  }

  this->EnableInitializeButtons(false);

  if (!Install())
  {
    this->EnableInitializeButtons(true);
    this->UncheckInitializeButton();
    return;
  }

#if defined(__APPLE__) && !defined(__aarch64__)
  // Intel Macs have no local PyTorch/GPU support, but a client-only or remote
  // session offloads inference to a server, so only block when a local session
  // would actually run. This runs after Install(), which is where the install
  // mode is chosen (fresh install) or reconciled with what is actually present
  // (reused venv); only then do the preferences reliably reflect the real mode.
  {
    const bool clientOnly = m_Preferences->Get("nnInteractive/installMode", "full") == "client";
    const bool remote = clientOnly || m_Preferences->Get("nnInteractive/inferenceMode", "local") == "remote";

    if (!remote)
    {
      QMessageBox::information(
        this->window(),
        "nnInteractive",
        QString(
          "<h3 %1>Unsupported platform</h3>"
          "<p %1>Local nnInteractive inference requires an Apple Silicon Mac and is "
          "not available on Intel-based Macs.</p>"
          "<p %1>You can still use a remote nnInteractive server: select "
          "<em>Remote server</em> in the nnInteractive preferences under "
          "<em>Inference</em>.</p>")
          .arg(LINE_HEIGHT_STYLE),
        QMessageBox::Ok);

      // No session was started; release the toggle without re-entering this slot.
      this->EnableInitializeButtons(true);
      this->UncheckInitializeButton();
      return;
    }
  }
#endif

  const auto initMessage = QString(
    "<h3 %1>Initializing nnInteractive</h3>"
    "<p %1>Please wait while nnInteractive is initialized. If a model checkpoint "
    "still needs to be downloaded, this can take a few minutes. You can cancel "
    "it in its progress notification.</p>").arg(LINE_HEIGHT_STYLE);

  QPointer<QMessageBox> messageBox = new QMessageBox(QMessageBox::Information, "nnInteractive", initMessage, QMessageBox::NoButton, this->window());
  messageBox->setStandardButtons(QMessageBox::NoButton);
  messageBox->setAttribute(Qt::WA_DeleteOnClose);

  // A message box is modal by default, which would block the cancel button of
  // the progress notification in the main window.
  messageBox->setWindowModality(Qt::NonModal);
  messageBox->show();
  qApp->processEvents();

  QTimer::singleShot(100, this, [=, this]() {
    // The session starts off the GUI thread, during which a tool change can
    // delete this GUI.
    QPointer<QmitknnInteractiveToolGUI> self(this);
    mitk::nnInteractiveTool::Pointer tool = this->GetTool();
    auto task = std::make_shared<mitk::ProgressTask>("Initializing nnInteractive", mitk::ProgressTask::Indeterminate, true);

    // The start configures the session with it, and its end would overwrite a
    // change made meanwhile. OnSessionStarted() disables it again for the CPU.
    m_Ui->autoZoomCheckBox->setEnabled(false);

    tool->StartSession(task, [self, messageBox, task](std::exception_ptr error) {
      if (!messageBox.isNull())
        messageBox->accept();

      if (self.isNull())
        return;

      self->m_Ui->autoZoomCheckBox->setEnabled(true);

      const bool abortedBySettings = std::exchange(self->m_StartAbortedBySettings, false);

      if (error != nullptr)
      {
        // Neither a cancellation nor a changed setting is an error to report.
        if (!task->IsCancelRequested() && !abortedBySettings)
        {
          try
          {
            std::rethrow_exception(error);
          }
          catch (const mitk::Exception& e)
          {
            mitk::PythonPackage::ShowInitializationError(self->window(), "nnInteractive", e);
          }
          catch (const std::exception& e)
          {
            QMessageBox::warning(self->window(), "nnInteractive", QString::fromLocal8Bit(e.what()));
          }

          if (self.isNull())
            return;
        }

        self->EnableInitializeButtons(true);
        self->UncheckInitializeButton();
        return;
      }

      task->Finish();

      // After SessionStartedEvent, which sets up the controls whoever
      // started the session. Only a start of this GUI waits for the user.
      QTimer::singleShot(0, self, [self]() {
        if (!self.isNull())
          self->WarnAboutCpuBackend();
      });
    });
  });
}

void QmitknnInteractiveToolGUI::OnSessionStarted()
{
  m_SessionLabelValue.reset();

  // The session may have been started by another caller than the Initialize
  // button, like the REST API, so the button is checked here, without
  // re-entering OnInitializeButtonToggled().
  {
    QSignalBlocker blocker(m_Ui->initializeButton);
    m_Ui->initializeButton->setChecked(true);
  }

  // Keep the Initialize button enabled so a second click uninitializes the
  // session; its label flips to "Uninitialize" while a session is running
  // (see UpdateInitializeButtonText). Re-enable the settings button too so the
  // user can adjust preferences that apply mid-session (e.g. interaction mode).
  m_Ui->initializeButton->setEnabled(true);
  this->UpdateInitializeButtonText();
  m_Ui->settingsButton->setEnabled(true);

  m_Ui->resetButton->setEnabled(true);
  m_Ui->promptTypeGroupBox->setEnabled(true);
  m_Ui->interactionToolsGroupBox->setEnabled(true);

  this->ApplyCapabilityGating();

  // Surface the model's license terms now that a session is bound.
  this->UpdateModelLicenseDisplay(this->GetTool()->GetModelLicense());

  // While the session runs, selecting a non-empty label in the host's label
  // inspector seeds the session from that label's mask. Connect once
  // (Qt::UniqueConnection prevents repeated initializations from stacking
  // duplicate connections); Qt drops it when this GUI is destroyed on tool
  // deactivation. The inspector is null when hosted outside a segmentation view.
  if (auto* inspector = this->GetMultiLabelInspector(); inspector != nullptr)
  {
    connect(inspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
            this, &Self::OnActiveLabelChanged, Qt::UniqueConnection);
  }

  this->ObserveTargetSegmentation();

  // Seed from the already-selected label at init time. Route it through the
  // same handler as a running-session selection change so both entry points
  // resolve and apply the label identically (set active label, seed the mask,
  // refresh the Confirm button). No inspector signal is pending here, so the
  // segmentation's active label is already authoritative.
  if (const auto* segmentation = this->GetTool()->GetTargetSegmentation(); segmentation != nullptr)
  {
    if (const auto* activeLabel = segmentation->GetActiveLabel(); activeLabel != nullptr)
      this->OnActiveLabelChanged({ activeLabel->GetValue() });
  }

  m_Ui->autoZoomCheckBox->setEnabled(this->GetTool()->IsAutoZoomAvailable());
  this->OnToolOptionsChanged();
}

void QmitknnInteractiveToolGUI::WarnAboutCpuBackend()
{
  const auto* tool = this->GetTool();

  if (tool == nullptr || !tool->IsSessionRunning())
    return;

  const auto backend = tool->GetBackend();

  if (!backend.has_value() || backend == mitk::nnInteractive::Backend::CUDA)
    return;

  // Somebody who chose the CPU knows what to expect.
  if (m_Preferences->Get("nnInteractive/backend", "auto") == "cpu")
    return;

  // Shown again, it would tell nothing new.
  static bool warned = false;

  if (warned)
    return;

  warned = true;

  const QString chooseCpuHint = QString(
    "<p %1>To not see this message again, select <em>CPU</em> under <em>Computation backend</em> "
    "in the nnInteractive preferences.</p>")
    .arg(LINE_HEIGHT_STYLE);

#if defined(__APPLE__)
  // On macOS nnInteractive has no GPU acceleration and always runs on the CPU,
  // so the NVIDIA-specific guidance in the non-Apple branch does not apply.
  // Point users at remote mode, which offloads inference to a server GPU.
  const QString macCpuBackendMessage = QString(
    "<h3 %1>Running on CPU</h3>"
    "<p %1>nnInteractive has no GPU acceleration on macOS and runs on the CPU, "
    "which is <em>significantly slower</em>.</p>"
    "<p %1>For fast response times, run inference on a remote nnInteractive server "
    "with a GPU. Enable it in the nnInteractive preferences under <em>Inference</em> "
    "by selecting <em>Remote server</em>.</p>")
    .arg(LINE_HEIGHT_STYLE);

  QMessageBox::warning(this->window(), "nnInteractive", macCpuBackendMessage + chooseCpuHint);
#else
  // The minimum follows mitk::Torch::MinimumComputeCapability().
  const QString cpuBackendMessage = QString(
    "<h3 %1>No compatible CUDA device detected</h3>"
    "<p %1>Falling back to CPU processing, which is <em>significantly slower</em>.</p>"
    "<p %1>For smooth performance and fast response times, a compatible NVIDIA GPU with at "
    "least 6 GB VRAM is required:</p>"
    "<ul %1>"
    "<li %1>Minimum: Turing architecture (e.g., GeForce RTX 2060)</li>"
    "<li %1>Better: Ampere architecture (e.g., GeForce RTX 3070)</li>"
    "<li %1>Best: Ada Lovelace or newer (e.g., GeForce RTX 4080)</li>"
    "</ul>"
    "<p %1>6 GB VRAM is the absolute minimum; 12 GB or more is recommended for optimal results.</p>"
    "<p %1>Alternatively, you can run inference on a remote nnInteractive server with a GPU. "
    "Enable it in the nnInteractive preferences under <em>Inference</em> by selecting "
    "<em>Remote server</em>.</p>")
    .arg(LINE_HEIGHT_STYLE);

  QMessageBox::warning(this->window(), "nnInteractive", cpuBackendMessage + chooseCpuHint);
#endif
}

void QmitknnInteractiveToolGUI::OnSettingsButtonClicked()
{
  QmitkLinkHandler::Open(QUrl("mitk:preferences/org.mitk.gui.qt.application.nnInteractionPreferencePage"));
}

bool QmitknnInteractiveToolGUI::event(QEvent* event)
{
  // Closing the preferences, where nnInteractive can be installed or
  // uninstalled, activates the window again. An uninstallation fires no
  // preference event if the recorded install mode does not change.
  if (event->type() == QEvent::WindowActivate)
    this->UpdateInitializeButtonText();

  return Superclass::event(event);
}

void QmitknnInteractiveToolGUI::OnResetInteractionsButtonClicked()
{
  // An explicit reset invalidates any pending auto-created-label tracking
  // so the empty label survives (the user chose to reset, not confirm).
  this->InvalidateAutoCreatedLabel();

  // Uncheck any interactor button.
  for (const auto& [interactor, button] : m_InteractorButtons)
    button->setChecked(false);

  // Reset any interactions.
  this->GetTool()->ResetInteractions();

  // Switch to positive prompt type.
  m_Ui->positiveButton->click();
}

void QmitknnInteractiveToolGUI::OnUndoButtonClicked()
{
  auto* tool = this->GetTool();

  if (tool == nullptr)
    return;

  tool->UndoLastInteraction();
}

void QmitknnInteractiveToolGUI::UpdateUndoButtonState()
{
  auto* tool = this->GetTool();
  m_Ui->undoButton->setEnabled(m_SupportsUndo && tool != nullptr && tool->CanUndo());
}

void QmitknnInteractiveToolGUI::UpdateConfirmButtonLabel()
{
  auto* confirmButton = this->GetConfirmSegmentationButton();

  if (confirmButton == nullptr)
    return;

  QString text = "Confirm Segmentation";
  QIcon icon;

  // While a session runs, name the target label the next Confirm writes into
  // and show its color as a swatch.
  auto* tool = this->GetTool();

  if (tool != nullptr && tool->IsSessionRunning())
  {
    if (auto* segmentation = tool->GetTargetSegmentation(); segmentation != nullptr)
    {
      if (const auto* activeLabel = segmentation->GetActiveLabel(); activeLabel != nullptr)
      {
        text = QString("Confirm %1").arg(QString::fromStdString(activeLabel->GetName()));
        icon = ColorSwatchIcon(activeLabel->GetColor());
      }
    }
  }

  if (this->AreShortcutsShownInLabels())
    text = LabelWithShortcut(text, CONFIRM_KEY);

  confirmButton->setIcon(icon);
  confirmButton->setText(text);
}

void QmitknnInteractiveToolGUI::OnPromptTypeChanged()
{
  for (const auto& [interactionType, interactor] : this->GetTool()->GetInteractors())
  {
    if (m_InteractorButtons[interactionType]->isChecked())
    {
      // If any interactor is already enabled, reenable it with the new prompt type.
      this->GetTool()->EnableInteractor(interactionType, m_PromptType);

      // Update the interactor cursor to reflect the changed prompt type.
      auto svg = this->GetTool()->GetInteractor(interactionType)->GetCursor(m_PromptType);
      QApplication::changeOverrideCursor(CreateCursor(svg));
      break;
    }
  }
}

void QmitknnInteractiveToolGUI::OnInteractorToggled(InteractionType interactionType, bool checked)
{
  if (checked)
  {
    if (!m_ExclusiveInteractionClaim.IsActive())
    {
      m_ExclusiveInteractionClaim = mitk::ExclusiveInteraction::Acquire([this]() {
        this->UncheckOtherInteractorButtons(nullptr);
        return true;
      });

      // The armed tool of another view keeps the exclusive interaction.
      if (!m_ExclusiveInteractionClaim.IsActive())
      {
        const QSignalBlocker blocker(m_InteractorButtons[interactionType]);
        m_InteractorButtons[interactionType]->setChecked(false);
        return;
      }
    }

    // Ensure that only a single interactor is enabled at any time.
    this->UncheckOtherInteractorButtons(m_InteractorButtons[interactionType]);
    this->GetTool()->EnableInteractor(interactionType, m_PromptType);

    // Remember this button so automation can re-enable it after an auto-confirm.
    m_LastInteractorButton = m_InteractorButtons[interactionType];

    // Set the cursor to the interactor's cursor.
    auto svg = this->GetTool()->GetInteractor(interactionType)->GetCursor(m_PromptType);
    QApplication::setOverrideCursor(CreateCursor(svg));
  }
  else
  {
    // Disable the currently enabled interactor and restore the cursor.
    QApplication::restoreOverrideCursor();
    this->GetTool()->DisableInteractor(interactionType);

    const bool isAnyInteractorChecked = std::any_of(m_InteractorButtons.begin(), m_InteractorButtons.end(),
      [](const auto& entry) { return entry.second->isChecked(); });

    if (!isAnyInteractorChecked)
      m_ExclusiveInteractionClaim.Reset();
  }
}

void QmitknnInteractiveToolGUI::UncheckOtherInteractorButtons(QPushButton* interactorButton)
{
  for (const auto& [interactor, button] : m_InteractorButtons)
  {
    if (button != interactorButton)
      button->setChecked(false);
  }
}

mitk::nnInteractiveTool* QmitknnInteractiveToolGUI::GetTool()
{
  return this->GetConnectedToolAs<mitk::nnInteractiveTool>();
}

void QmitknnInteractiveToolGUI::ConnectNewTool(mitk::SegWithPreviewTool* newTool)
{
  Superclass::ConnectNewTool(newTool);

  if (auto* tool = dynamic_cast<mitk::nnInteractiveTool*>(newTool); tool != nullptr)
  {
    tool->ConfirmCleanUpEvent += mitk::MessageDelegate1<QmitknnInteractiveToolGUI, bool>(
      this, &QmitknnInteractiveToolGUI::OnConfirmCleanUp);

    tool->PreviewUpdatedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnPreviewUpdated);

    tool->InteractionsChangedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnInteractionsChanged);

    tool->OptionsChangedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnToolOptionsChanged);

    tool->DeactivatedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnToolDeactivated);

    tool->SessionStartedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnSessionStarted);

    tool->SessionEndedEvent += mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
      this, &QmitknnInteractiveToolGUI::OnSessionEnded);

    tool->SessionLostEvent += mitk::MessageDelegate1<QmitknnInteractiveToolGUI, const mitk::nnInteractiveTool::SessionLoss&>(
      this, &QmitknnInteractiveToolGUI::OnSessionLost);
  }
}

void QmitknnInteractiveToolGUI::DisconnectOldTool(mitk::SegWithPreviewTool* oldTool)
{
  this->UnsubscribeFromTool(dynamic_cast<mitk::nnInteractiveTool*>(oldTool));

  Superclass::DisconnectOldTool(oldTool);
}

void QmitknnInteractiveToolGUI::UnsubscribeFromTool(mitk::nnInteractiveTool* tool)
{
  if (tool == nullptr)
    return;

  tool->DeactivatedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnToolDeactivated);

  tool->SessionStartedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnSessionStarted);

  tool->SessionEndedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnSessionEnded);

  tool->SessionLostEvent -= mitk::MessageDelegate1<QmitknnInteractiveToolGUI, const mitk::nnInteractiveTool::SessionLoss&>(
    this, &QmitknnInteractiveToolGUI::OnSessionLost);

  tool->PreviewUpdatedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnPreviewUpdated);

  tool->InteractionsChangedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnInteractionsChanged);

  tool->OptionsChangedEvent -= mitk::MessageDelegate<QmitknnInteractiveToolGUI>(
    this, &QmitknnInteractiveToolGUI::OnToolOptionsChanged);

  tool->ConfirmCleanUpEvent -= mitk::MessageDelegate1<QmitknnInteractiveToolGUI, bool>(
    this, &QmitknnInteractiveToolGUI::OnConfirmCleanUp);
}

void QmitknnInteractiveToolGUI::OnActiveLabelChanged(const mitk::MultiLabelSegmentation::LabelValueVectorType& labels)
{
  // AutoCreateAndSelectNewLabel() drives the inspector's selection itself and
  // sets up the new-label state directly; ignore the selection signals it emits
  // so they do not reset or re-seed the just-confirmed session mid-confirm.
  if (m_SuppressActiveLabelChanged)
    return;

  // Only a single-label selection drives the active target label. Use the value
  // from the signal payload: the segmentation's active label is not guaranteed
  // to be updated yet when this slot runs (the host view sets it later in the
  // CurrentSelectionChanged chain).
  if (labels.size() != 1)
    return;

  auto* tool = this->GetTool();

  if (tool == nullptr)
    return;

  // Make the payload label the single source of truth up front, so every later
  // read of the active label (the tool's preview color in DoUpdatePreview, the
  // Confirm button below, and the mask seeding) resolves the new label rather
  // than the stale one. SetActiveLabel only marks the segmentation modified (no
  // CurrentSelectionChanged is re-emitted), so this does not re-enter this slot.
  if (auto* segmentation = tool->GetTargetSegmentation(); segmentation != nullptr)
  {
    const auto* activeLabel = segmentation->GetActiveLabel();
    if (activeLabel == nullptr || activeLabel->GetValue() != labels.front())
      segmentation->SetActiveLabel(labels.front());
  }

  // The session takes the reset and the mask once the prompt that computes has
  // ended, see BusyStateChanged().
  if (tool->IsUpdating())
  {
    m_PendingActiveLabel = labels.front();
  }
  else
  {
    this->MaybeInitializeWithLabelMask(labels.front());
  }

  this->UpdateConfirmButtonLabel();
}

void QmitknnInteractiveToolGUI::MaybeInitializeWithLabelMask(mitk::MultiLabelSegmentation::LabelValueType labelValue)
{
  auto* tool = this->GetTool();

  // Outside a running session a selection change is a no-op.
  if (tool == nullptr || !tool->IsSessionRunning())
    return;

  if (m_SessionLabelValue == labelValue)
    return;

  auto* segmentation = tool->GetTargetSegmentation();

  if (segmentation == nullptr)
    return;

  auto label = segmentation->GetLabel(labelValue);

  if (label.IsNull())
    return;

  m_SessionLabelValue = labelValue;
  this->RecordSessionLabelContentTime();

  // Switching the target label discards the previous label's interactions and
  // preview, so the new label starts from a clean slate; in particular a stale
  // preview from the previous label must never linger and then be committed into
  // this one. This runs regardless of mask support, so models that cannot rebase
  // from a mask still get a clean slate on the new target. No confirmation: the
  // selection has already changed, so the next Confirm would write into the new
  // label anyway.
  this->OnResetInteractionsButtonClicked();

  // Seed from the label's existing content, but only if the model can take an
  // initial mask; otherwise the (re)selected label just starts fresh. The mask
  // capability is a session round-trip, so only consult it once there is actually
  // content to seed.
  if (!segmentation->IsEmpty(label, GetCurrentTimeStep(segmentation)) &&
      tool->GetSupportedInteractions().Mask)
    tool->InitializeSessionWithMask(mitk::CreateLabelMask(segmentation, labelValue));
}

void QmitknnInteractiveToolGUI::ObserveTargetSegmentation()
{
  this->StopObservingTargetSegmentation();

  auto* tool = this->GetTool();
  auto* segmentation = tool != nullptr ? tool->GetTargetSegmentation() : nullptr;

  if (segmentation == nullptr)
    return;

  // The label and group events are modified events as well.
  m_SegmentationModifiedTag = segmentation->AddObserver(itk::ModifiedEvent(),
    [this](const itk::EventObject&) { this->OnTargetSegmentationModified(); });

  m_ObservedSegmentation = segmentation;
}

void QmitknnInteractiveToolGUI::StopObservingTargetSegmentation()
{
  if (auto segmentation = m_ObservedSegmentation.Lock(); segmentation.IsNotNull())
    segmentation->RemoveObserver(m_SegmentationModifiedTag);

  m_ObservedSegmentation = nullptr;
}

void QmitknnInteractiveToolGUI::OnTargetSegmentationModified()
{
  // A change sends several events.
  if (m_SessionLabelCheckPending)
    return;

  m_SessionLabelCheckPending = true;

  // An Undo that removes the selected label changes the selection as well,
  // which rebases the session on its own.
  QTimer::singleShot(0, this, [this]() {
    m_SessionLabelCheckPending = false;
    this->RebaseIfSessionLabelChanged();
  });
}

void QmitknnInteractiveToolGUI::RebaseIfSessionLabelChanged()
{
  auto* tool = this->GetTool();

  if (tool == nullptr || !tool->IsSessionRunning() || tool->IsUpdating() || m_SuppressActiveLabelChanged ||
      !m_SessionLabelValue.has_value())
    return;

  const auto* segmentation = tool->GetTargetSegmentation();
  const auto labelValue = *m_SessionLabelValue;

  // A removed label is no longer selected, which rebases the session.
  if (segmentation == nullptr || !segmentation->ExistLabel(labelValue))
    return;

  if (GetLabelContentTime(segmentation, labelValue) == m_SessionLabelContentTime)
    return;

  m_SessionLabelValue.reset();
  this->MaybeInitializeWithLabelMask(labelValue);
}

void QmitknnInteractiveToolGUI::RecordSessionLabelContentTime()
{
  auto* tool = this->GetTool();

  m_SessionLabelContentTime = tool != nullptr && m_SessionLabelValue.has_value()
    ? GetLabelContentTime(tool->GetTargetSegmentation(), *m_SessionLabelValue)
    : 0;
}

void QmitknnInteractiveToolGUI::OnConfirmCleanUp(bool isConfirmed)
{
  if (!isConfirmed)
    return;

  // What the confirmation wrote is no change to rebase on. Recorded first, as
  // the naming dialog of a new label runs an event loop.
  this->RecordSessionLabelContentTime();

  // Read flags fresh so a mid-session preference change takes effect
  // on the next Confirm without requiring tool reactivation.
  const bool autoCreate = m_ConfirmingFromPanel && this->IsAutoCreateNextLabelEnabled();
  const bool autoConfirm = m_ConfirmingFromPanel && this->IsAutoConfirmEnabled();

  this->OnResetInteractionsButtonClicked();

  bool createdNewLabel = false;
  if (autoCreate)
    createdNewLabel = this->AutoCreateAndSelectNewLabel();

  // The session works on the new label then, which may be in a new group.
  if (createdNewLabel)
    this->RecordSessionLabelContentTime();

  // Re-enable the last interactor so either automation can continue without
  // the user having to re-select Point/Box/Scribble/Lasso after every Confirm.
  // Skip this if auto-create was attempted but failed (e.g. user canceled the
  // rename dialog), so the next interaction doesn't extend the just-confirmed
  // label instead of starting a fresh one.
  if (autoConfirm || createdNewLabel)
    this->ReEnableLastInteractor();

  // The active label may have changed (auto-create-next-label); reflect it.
  this->UpdateConfirmButtonLabel();
}

void QmitknnInteractiveToolGUI::OnToolDeactivated()
{
  if (!m_AutoCreatedLabelValue.has_value())
    return;

  // Capture state locally and clear our tracking. Lock() returns a
  // SmartPointer that keeps the segmentation alive for the deferred call.
  auto segmentationPtr = m_AutoCreatedLabelSegmentation.Lock();
  const auto value = *m_AutoCreatedLabelValue;
  const auto previousActive = m_PreviousActiveLabelValue;

  // The inspector belongs to the host view, not to this GUI, and the deferred
  // call below outlives both: closing the Segmentation View deactivates the tool
  // (which gets us here) and then destroys the view's widget tree, so a raw
  // pointer would dangle by the time the lambda runs.
  const QPointer<QmitkMultiLabelInspector> inspector = this->GetMultiLabelInspector();

  this->InvalidateAutoCreatedLabel();

  if (segmentationPtr.IsNull())
    return;

  // Defer the destructive part to the next event-loop tick.
  //
  // - Normal user-initiated tool switch: the Qt event loop is alive, so the
  //   lambda fires a tick later, after any synchronous BlueBerry chatter
  //   from the tool-switch path has settled.
  //
  // - Workbench close: BlueBerry's Workbench::Close() runs synchronously and
  //   tears down views/widgets in a sequence that leaves some segmentation
  //   observers (renderer mappers, etc.) dangling. When it eventually quits
  //   the Qt event loop, pending single-shot timers are discarded, so our
  //   lambda never fires and RemoveLabel is never called. Harmless: the
  //   unused label vanishes with the application anyway.
  QTimer::singleShot(0, qApp, [segmentationPtr, value, previousActive, inspector]() {
    if (QCoreApplication::closingDown())
      return;

    auto* segmentation = segmentationPtr.GetPointer();

    if (segmentation == nullptr || !segmentation->ExistLabel(value))
      return;

    if (!segmentation->IsEmpty(value, 0))
      return;

    const auto* activeLabel = segmentation->GetActiveLabel();
    if (activeLabel != nullptr && activeLabel->GetValue() == value)
    {
      mitk::MultiLabelSegmentation::LabelValueType fallback = 0;
      bool haveFallback = false;

      if (previousActive.has_value() && *previousActive != value && segmentation->ExistLabel(*previousActive))
      {
        fallback = *previousActive;
        haveFallback = true;
      }
      else
      {
        for (const auto& label : segmentation->GetLabels())
        {
          if (label.IsNotNull() && label->GetValue() != value)
          {
            fallback = label->GetValue();
            haveFallback = true;
            break;
          }
        }
      }

      if (haveFallback)
      {
        segmentation->SetActiveLabel(fallback);

        if (!inspector.isNull())
          inspector->SetSelectedLabel(fallback);
      }
    }

    segmentation->RemoveLabel(value);
  });
}

void QmitknnInteractiveToolGUI::OnSessionEnded()
{
  // Teardown is complete; re-arm the loss handler for a future session.
  m_SessionLossHandled = false;
  m_SessionLabelValue.reset();
  this->StopObservingTargetSegmentation();

  // Clear the model license now that no session is bound.
  this->UpdateModelLicenseDisplay(std::nullopt);

  // Restore cursor and uncheck any active interactor button. The tool has
  // already disabled its interactor; this just keeps the GUI's check state in
  // sync.
  this->UncheckOtherInteractorButtons(nullptr);

  m_Ui->resetButton->setEnabled(false);
  m_Ui->undoButton->setEnabled(false);
  m_Ui->programPromptLabel->setVisible(false);
  m_SupportsUndo = false;
  m_Ui->promptTypeGroupBox->setEnabled(false);
  m_Ui->interactionToolsGroupBox->setEnabled(false);

  // A session on the CPU has disabled and unchecked it.
  m_Ui->autoZoomCheckBox->setEnabled(true);
  this->OnToolOptionsChanged();

  // Re-enable Initialize and uncheck it without re-triggering
  // OnInitializeButtonToggled; unchecking also restores the idle label now
  // that no session is running (the session has already been torn down when
  // this fires).
  this->UncheckInitializeButton();
  m_Ui->initializeButton->setEnabled(true);
  m_Ui->settingsButton->setEnabled(true);

  // No session is running now; revert the Confirm button to its base label.
  this->UpdateConfirmButtonLabel();

  // The teardown clears the preview without updating it, so no busy state
  // change disables Confirm. Left enabled, it would transfer the empty
  // preview into the active label.
  if (auto* tool = this->GetTool(); tool != nullptr)
    this->EnableWidgets(!tool->IsUpdating());
}

void QmitknnInteractiveToolGUI::UpdateModelLicenseDisplay(const std::optional<std::string>& license)
{
  auto* label = m_Ui->modelLicenseLabel;

  // Render as plain text: the license comes from the model checkpoint (for a
  // remote session, mirrored from the server's capabilities), so it must never
  // be interpreted as HTML markup that could hide or distort the terms.
  label->setTextFormat(Qt::PlainText);

  if (!license.has_value() || license->empty())
  {
    label->clear();
    label->setStyleSheet(QString());
    label->setVisible(false);
    return;
  }

  const auto text = QString::fromStdString(*license).trimmed();

  if (text == "!!MISSING!!")
  {
    // Mirror the napari plugin: an unknown license is a warning, not an error,
    // but it must stand out so the user does not assume unrestricted use.
    label->setText("Model license: UNKNOWN (warning!)");
    label->setStyleSheet("color: #d9534f; font-weight: bold;");
  }
  else
  {
    label->setText(QString("Model license: %1").arg(text));
    label->setStyleSheet(QString());
  }

  label->setVisible(true);
}

void QmitknnInteractiveToolGUI::OnSessionLost(const mitk::nnInteractiveTool::SessionLoss& loss)
{
  // Handle only the first loss: a second event arriving before the deferred
  // teardown below runs would stack a second identical dialog. The flag is
  // cleared in OnSessionEnded, so a later loss of a new session still fires.
  if (m_SessionLossHandled)
    return;

  m_SessionLossHandled = true;

  using Cause = mitk::nnInteractiveTool::SessionLoss::Cause;

  const auto cause = loss.Reason;
  const auto details = QString::fromStdString(loss.Details);
  const bool cancelledByProgram = cause == Cause::Cancelled && loss.ByProgram;

  // Tear the session down on the next event-loop tick rather than now: this
  // fires from within an interactor's event handling, where disabling and
  // resetting interactors inline is unsafe. AbortSession() ends the session,
  // clears all prompts and the preview, and -- via SessionEndedEvent ->
  // OnSessionEnded -- reverts the widget to its pre-init state, so the user just
  // clicks Initialize to start over.
  QTimer::singleShot(0, this, [this, cause, details, cancelledByProgram]() {
    if (QCoreApplication::closingDown())
      return;

    if (auto* tool = this->GetTool())
      tool->AbortSession();

    // Whoever cancelled the prompt of a program is not the user at this panel.
    if (cancelledByProgram)
      return;

    QString message;

    switch (cause)
    {
      case Cause::WorkerExited:
        message = QString(
          "<h3 %1>nnInteractive stopped unexpectedly</h3>"
          "<p %1>The process that ran nnInteractive ended. MITK is not affected, "
          "but your interactions were cleared. Click <em>Initialize</em> to start a "
          "new session.</p>").arg(LINE_HEIGHT_STYLE);
        break;

      case Cause::Cancelled:
        message = QString(
          "<h3 %1>Session ended</h3>"
          "<p %1>Cancelling the prompt stopped nnInteractive, and your interactions "
          "were cleared. Click <em>Initialize</em> to start a new session.</p>").arg(LINE_HEIGHT_STYLE);
        break;

      default:
        message = QString(
          "<h3 %1>Remote session ended</h3>"
          "<p %1>The connection to the nnInteractive server was lost or the session "
          "expired (idle timeout, server restart, or the server is at capacity).</p>"
          "<p %1>Your interactions were cleared. Click <em>Initialize</em> to start a "
          "new session.</p>").arg(LINE_HEIGHT_STYLE);
        break;
    }

    const auto icon = cause == Cause::Cancelled
      ? QMessageBox::Information
      : QMessageBox::Warning;

    QMessageBox messageBox(icon, "nnInteractive", message, QMessageBox::Ok, this->window());

    if (cause == Cause::WorkerExited)
      messageBox.setDetailedText(details);

    messageBox.exec();
  });
}

void QmitknnInteractiveToolGUI::BusyStateChanged(bool isBusy)
{
  Superclass::BusyStateChanged(isBusy);

  // A prompt computes off the GUI thread, and the session takes no other
  // request meanwhile.
  if (m_Panel != nullptr)
    m_Panel->setEnabled(!isBusy);

  if (isBusy)
    return;

  // After the transfer of a confirmation that followed this update, which
  // runs right after the tool reported the end of it.
  if (m_ConfirmingFromPanel)
    QTimer::singleShot(0, this, [this]() { m_ConfirmingFromPanel = false; });

  // An initial mask is undoable as well, but sends no PreviewUpdatedEvent.
  this->UpdateUndoButtonState();

  if (!m_PendingActiveLabel.has_value())
  {
    // The label may have changed while the prompt computed, like by an Undo.
    this->OnTargetSegmentationModified();
    return;
  }

  const auto label = *m_PendingActiveLabel;
  m_PendingActiveLabel.reset();

  // After the tool has told everyone that the prompt ended, as a confirmation
  // can follow it right away.
  QTimer::singleShot(0, this, [this, label]() {
    this->MaybeInitializeWithLabelMask(label);
  });
}

void QmitknnInteractiveToolGUI::ApplyCapabilityGating()
{
  auto* tool = this->GetTool();
  if (tool == nullptr)
    return;

  const auto caps = tool->GetSupportedInteractions();

  m_Ui->pointButton->setEnabled(caps.Point);
  m_Ui->boxButton->setEnabled(caps.Box);
  m_Ui->scribbleButton->setEnabled(caps.Scribble);
  m_Ui->lassoButton->setEnabled(caps.Lasso);

  // Cache whether this session supports single-level undo (nnInteractive
  // >= 2.3.3). The Undo button stays disabled until the first interaction.
  m_SupportsUndo = tool->SupportsUndo();
  this->UpdateUndoButtonState();

  // A checkpoint that advertises no interactions at all would leave the user with
  // an initialized session and no usable controls. Say so, rather than presenting
  // a silently dead panel.
  if (!caps.Point && !caps.Box && !caps.Scribble && !caps.Lasso && !caps.Mask)
  {
    QMessageBox::warning(this->window(), "nnInteractive",
      QString("<p %1>The connected nnInteractive model reports no supported "
              "interactions, so there is nothing to interact with. This usually "
              "indicates a misconfigured server or model checkpoint.</p>")
        .arg(LINE_HEIGHT_STYLE));
  }
}

void QmitknnInteractiveToolGUI::OnPreviewUpdated()
{
  if (m_AutoConfirmInProgress)
    return;

  // The label changed while the prompt computed, so its result is about to be
  // discarded instead of confirmed into the new label, see BusyStateChanged().
  if (m_PendingActiveLabel.has_value())
    return;

  if (!this->IsAutoConfirmEnabled())
    return;

  auto tool = this->GetTool();
  if (tool == nullptr || !tool->HasInteractions() || tool->GetLastProgramPrompt().has_value())
    return;

  // The label changed while the prompt computed, like by an Undo, so the
  // session is about to be rebased on it instead, see BusyStateChanged().
  if (m_SessionLabelValue.has_value() &&
      GetLabelContentTime(tool->GetTargetSegmentation(), *m_SessionLabelValue) != m_SessionLabelContentTime)
    return;

  auto confirmButton = this->GetConfirmSegmentationButton();
  if (confirmButton == nullptr)
    return;

  m_AutoConfirmInProgress = true;

  // Defer the click to the next event-loop tick so the current
  // DoUpdatePreview call can fully unwind before Confirm fires.
  QTimer::singleShot(0, this, [this, confirmButton]() {
    confirmButton->click();
    m_AutoConfirmInProgress = false;
  });
}

void QmitknnInteractiveToolGUI::OnInteractionsChanged()
{
  this->UpdateUndoButtonState();

  auto* tool = this->GetTool();

  // The tool disables the interactor on a reset, also on one by a program.
  if (tool != nullptr)
  {
    for (const auto& [interactionType, button] : m_InteractorButtons)
    {
      if (button->isChecked() && !tool->GetInteractor(interactionType)->IsEnabled())
        button->setChecked(false);
    }
  }

  const auto prompt = tool != nullptr ? tool->GetLastProgramPrompt() : std::nullopt;

  if (prompt.has_value())
  {
    m_Ui->programPromptLabel->setText(QString("Last prompt by a program: %1 %2")
      .arg(QString::fromStdString(mitk::nnInteractive::GetPromptTypeAsString(prompt->PromptType)).toLower())
      .arg(QString::fromStdString(mitk::nnInteractive::GetInteractionTypeAsString(prompt->InteractionType)).toLower()));
  }

  m_Ui->programPromptLabel->setVisible(prompt.has_value());
}

void QmitknnInteractiveToolGUI::OnToolOptionsChanged()
{
  auto* tool = this->GetTool();

  if (tool == nullptr)
    return;

  const QSignalBlocker autoRefineBlocker(m_Ui->autoRefineCheckBox);
  m_Ui->autoRefineCheckBox->setChecked(tool->GetAutoRefine());

  // A session on the CPU runs without auto-zoom but keeps the option.
  const QSignalBlocker autoZoomBlocker(m_Ui->autoZoomCheckBox);
  m_Ui->autoZoomCheckBox->setChecked(tool->GetAutoZoom() && tool->IsAutoZoomAvailable());
}

bool QmitknnInteractiveToolGUI::IsAutoCreateNextLabelEnabled() const
{
  return m_Preferences->GetBool("nnInteractive/autoCreateNextLabel", true);
}

bool QmitknnInteractiveToolGUI::AreShortcutsShownInLabels() const
{
  return m_Preferences->GetBool("nnInteractive/showShortcutsInLabels", true);
}

void QmitknnInteractiveToolGUI::ApplyShortcutLabels()
{
  const bool show = this->AreShortcutsShownInLabels();

  for (const auto& entry : m_ShortcutLabels)
  {
    entry.button->setText(show
      ? LabelWithShortcut(entry.baseText, entry.key)
      : entry.baseText);
  }

  m_Ui->promptTypeGroupBox->setTitle(show
    ? LabelWithShortcut(m_PromptTypeBaseTitle, PROMPT_TYPE_KEY)
    : m_PromptTypeBaseTitle);

  this->GetPreviewLabel()->setText(show
    ? LabelWithShortcut(m_PreviewLabelBaseText, VISIBILITY_KEY)
    : m_PreviewLabelBaseText);
}

void QmitknnInteractiveToolGUI::OnPreferenceChangedEvent(const mitk::IPreferences::ChangeEvent& event)
{
  const auto& property = event.GetProperty();

  // A change to a setting baked into the session at initialization (inference
  // mode, server, model, backend, storage) makes a running session stale, so tear
  // it down; the user then re-initializes with the new settings. AbortSession()
  // (rather than the bare EndSession()) also clears the now-orphaned interaction
  // prompts and preview and refreshes the views, so the canvas does not keep
  // showing a result that no longer has a session behind it. SetProperty fires
  // this only on an actual value change, so clicking OK without edits is a no-op.
  // It is idempotent when several such keys change in one OK: the first
  // AbortSession() tears the session down, the rest see no running session.
  // A start read the settings when it began, so it is aborted as well and ends
  // once its work has stopped.
  const auto& sessionDefiningKeys = mitk::nnInteractiveTool::GetSessionDefiningPreferences();

  if (std::any_of(sessionDefiningKeys.begin(), sessionDefiningKeys.end(), [&property](const auto& entry) { return entry.first == property; }))
  {
    if (auto* tool = this->GetTool(); tool != nullptr)
    {
      if (tool->IsSessionStarting())
      {
        m_StartAbortedBySettings = true;
        tool->AbortSession();
      }
      else if (tool->IsSessionRunning())
      {
        tool->AbortSession();
      }
    }
  }

  if (property == "nnInteractive/showShortcutsInLabels")
  {
    this->ApplyShortcutLabels();
    this->UpdateConfirmButtonLabel();
  }
  else if (property == "nnInteractive/inferenceMode" || property == "nnInteractive/installMode")
    this->UpdateInitializeButtonText();
}

void QmitknnInteractiveToolGUI::UpdateInitializeButtonText()
{
  // While a session is running the button uninitializes, so it reads
  // "Uninitialize". Otherwise it shows what the next click will do: install
  // first if nnInteractive is missing, or initialize according to the
  // configured inference mode. This is the single source of truth and is
  // also called on inference-mode preference changes, so the running-session
  // guard keeps it from clobbering "Uninitialize" mid-session.
  auto* tool = this->GetTool();
  if (tool != nullptr && tool->IsSessionRunning())
  {
    m_Ui->initializeButton->setText("Uninitialize");
    return;
  }

  // Without the virtual environment, the next click installs first. The venv
  // check is a plain filesystem probe (no Python context involved), cheap
  // enough to run on every label update, and matches the first gate in
  // Install(), so the label predicts what the click will actually do.
  if (tool != nullptr && !mitk::PythonHelper::VirtualEnvExists(tool->GetVirtualEnvName()))
  {
    m_Ui->initializeButton->setText("Install nnInteractive");
    return;
  }

  // A client-only install can only run remote sessions, so the button always
  // reflects remote initialization regardless of the stored inference mode.
  const bool clientOnly = m_Preferences->Get("nnInteractive/installMode", "full") == "client";
  const bool remote = clientOnly || m_Preferences->Get("nnInteractive/inferenceMode", "local") == "remote";
  m_Ui->initializeButton->setText(remote ? "Initialize (remote server)" : "Initialize");
}

void QmitknnInteractiveToolGUI::UncheckInitializeButton()
{
  // Revert the toggle without re-entering OnInitializeButtonToggled, which would
  // immediately start or end a session against the user's intent.
  {
    QSignalBlocker blocker(m_Ui->initializeButton);
    m_Ui->initializeButton->setChecked(false);
  }

  // Every path that reverts the toggle may have changed the install state just
  // before (install cancelled, or completed without a session start), so
  // re-evaluate the label here.
  this->UpdateInitializeButtonText();
}

bool QmitknnInteractiveToolGUI::IsAutoConfirmEnabled() const
{
  return m_Preferences->GetBool("nnInteractive/autoConfirm", false);
}

bool QmitknnInteractiveToolGUI::IsNamingPromptSkippedOnAutoCreate() const
{
  return m_Preferences->GetBool("nnInteractive/autoCreateNextLabelSkipNamingPrompt", true);
}

bool QmitknnInteractiveToolGUI::AutoCreateAndSelectNewLabel()
{
  // Delegate to the host's QmitkMultiLabelInspector so the "default label
  // naming" and "enforce suggestions" preferences are honored (including the
  // naming/color dialog), matching the behavior of the "New label" button in
  // the Segmentation plugin.
  auto* inspector = this->GetMultiLabelInspector();
  if (inspector == nullptr)
    return false;

  auto toolManager = mitk::ToolManagerProvider::GetInstance()->GetToolManager();
  if (toolManager == nullptr)
    return false;

  auto workingNode = toolManager->GetWorkingData(0);
  if (workingNode == nullptr)
    return false;

  auto segmentation = workingNode->GetDataAs<mitk::MultiLabelSegmentation>();
  if (segmentation == nullptr)
    return false;

  const auto* activeLabel = segmentation->GetActiveLabel();
  if (activeLabel == nullptr)
    return false;

  const auto previousActiveValue = activeLabel->GetValue();

  // Driving the inspector's selection emits CurrentSelectionChanged
  // synchronously, which would re-enter OnActiveLabelChanged and tear down or
  // re-seed the just-confirmed session. Suppress our slot until the selection
  // settles on the new label; the scope guard restores it even if AddNewLabel
  // throws.
  m_SuppressActiveLabelChanged = true;
  auto restoreSuppression = qScopeGuard([this] { m_SuppressActiveLabelChanged = false; });

  // Align the inspector's selection with the active label so that
  // AddNewLabel() derives the correct group for the new label.
  inspector->SetSelectedLabel(previousActiveValue);
  auto* addedLabel = inspector->AddNewLabel(this->IsNamingPromptSkippedOnAutoCreate());

  // Dialog canceled or creation failed; keep the previous label active.
  if (addedLabel == nullptr)
    return false;

  m_AutoCreatedLabelValue = addedLabel->GetValue();
  m_SessionLabelValue = addedLabel->GetValue();
  m_PreviousActiveLabelValue = previousActiveValue;
  m_AutoCreatedLabelSegmentation = segmentation;
  m_AutoCreatedLabelSegmentation.SetDeleteEventCallback(
    [this] { this->OnAutoCreatedSegmentationDeleted(); });

  return true;
}

void QmitknnInteractiveToolGUI::InvalidateAutoCreatedLabel()
{
  m_AutoCreatedLabelValue.reset();
  m_PreviousActiveLabelValue.reset();
  m_AutoCreatedLabelSegmentation = nullptr;
}

void QmitknnInteractiveToolGUI::OnAutoCreatedSegmentationDeleted()
{
  // Delegate to keep a single canonical clearing path. Reassigning the
  // WeakPointer to nullptr inside its own delete callback is safe: the
  // raw pointer was already cleared before this callback was invoked,
  // so RemoveDeleteEventObserver early-outs.
  this->InvalidateAutoCreatedLabel();
}

void QmitknnInteractiveToolGUI::ReEnableLastInteractor()
{
  if (m_LastInteractorButton != nullptr)
    m_LastInteractorButton->setChecked(true);
}
