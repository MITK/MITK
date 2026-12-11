/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkClaudeCodeProcess.h>

#include <mitkLog.h>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QStandardPaths>

namespace
{
  constexpr qsizetype MaxErrorOutputSize = 8192;

  // Keeps the user's own settings, hooks and plugins away from the agent.
  const QString SettingSources = "--setting-sources=project";

  // What a parent Claude Code session sets for the programs it starts (as of
  // Claude Code 2.1.329, plus the port of a connected IDE). They would make
  // the agent's Claude Code act as part of that session. An exact list, as
  // users and administrators configure Claude Code through many other
  // CLAUDE_CODE_* variables.
  const QStringList ParentSessionVariables = {
    "CLAUDECODE",
    "CLAUDE_PID",
    "CLAUDE_EFFORT",
    "CLAUDE_CODE_ENTRYPOINT",
    "CLAUDE_CODE_EXECPATH",
    "CLAUDE_CODE_SESSION_ID",
    "CLAUDE_CODE_SESSION_ATTENDED",
    "CLAUDE_CODE_CHILD_SESSION",
    "CLAUDE_CODE_CHILD_NOTES_DIR",
    "CLAUDE_CODE_BRIDGE_SESSION_ID",
    "CLAUDE_CODE_MESSAGING_SOCKET",
    "CLAUDE_CODE_MESSAGING_TOKEN",
    "CLAUDE_CODE_SSE_PORT"
  };
}

QString QmitkClaudeCodeProcess::AuthStatus::Describe() const
{
  if (Method == "claude.ai")
  {
    return Subscription.isEmpty()
      ? QString("with a Claude subscription")
      : QString("with a Claude subscription (%1)").arg(Subscription);
  }

  if (Method == "api_key")
  {
    if (ApiKeySource == "ANTHROPIC_API_KEY")
      return "with the API key in ANTHROPIC_API_KEY, billed per token";

    // The key that "claude auth login --console" creates.
    if (ApiKeySource == "/login managed key")
      return "with an Anthropic Console account, billed per token";

    return "with an API key, billed per token";
  }

  if (Method == "oauth_token")
    return "with a token from the environment";

  if (Method == "third_party")
  {
    if (ApiProvider == "bedrock")
      return "through Amazon Bedrock";

    if (ApiProvider == "vertex")
      return "through Google Vertex AI";

    if (ApiProvider == "foundry")
      return "through Microsoft Foundry";

    return QString("through %1").arg(ApiProvider);
  }

  return QString("via %1").arg(Method);
}

bool QmitkClaudeCodeProcess::AuthStatus::IsBilledPerToken() const
{
  // "oauth_token" stands for a gateway's token as well as for a subscription's
  // token from "claude setup-token". A cost estimate for a subscription misleads
  // less than no cost at all for an account that pays per token.
  return Method != "claude.ai";
}

QmitkClaudeCodeProcess::QmitkClaudeCodeProcess(QObject* parent)
  : QObject(parent),
    m_Process(new QProcess(this)),
    m_RequestCounter(0)
{
  connect(m_Process, &QProcess::readyReadStandardOutput, this, &QmitkClaudeCodeProcess::OnReadyReadStandardOutput);
  connect(m_Process, &QProcess::readyReadStandardError, this, &QmitkClaudeCodeProcess::OnReadyReadStandardError);
  connect(m_Process, &QProcess::finished, this, &QmitkClaudeCodeProcess::OnFinished);
  connect(m_Process, &QProcess::errorOccurred, this, &QmitkClaudeCodeProcess::OnErrorOccurred);
}

QmitkClaudeCodeProcess::~QmitkClaudeCodeProcess()
{
  m_Process->disconnect(this);
  this->Kill();
}

QString QmitkClaudeCodeProcess::FindExecutable()
{
#ifdef Q_OS_WIN
  // With the extension, as the search would otherwise end at the .cmd
  // wrapper of an npm install that comes first on the PATH.
  const QString name = "claude.exe";
#else
  const QString name = "claude";
#endif

  const auto onPath = QStandardPaths::findExecutable(name);

  if (IsUsableExecutable(onPath))
    return onPath;

  // Where the native installer puts it, in case the PATH of the application
  // differs from the one of the user's shell.
  QStringList directories = { QDir::home().filePath(".local/bin") };

#ifdef Q_OS_MACOS
  // Applications started from the Finder get a minimal PATH without the
  // directories of Homebrew, where an npm install ends up.
  directories << "/opt/homebrew/bin" << "/usr/local/bin";
#endif

  for (const auto& directory : directories)
  {
    const auto installed = QDir(directory).filePath(name);

    if (IsUsableExecutable(installed))
      return installed;
  }

  return QString();
}

bool QmitkClaudeCodeProcess::IsUsableExecutable(const QString& path)
{
  if (path.isEmpty())
    return false;

  const QFileInfo info(path);

#ifdef Q_OS_WIN
  if (info.suffix().compare("exe", Qt::CaseInsensitive) != 0)
    return false;
#endif

  return info.isFile() && info.isExecutable();
}

QmitkClaudeCodeProcess::AuthStatus QmitkClaudeCodeProcess::QueryAuthStatus(const Options& options)
{
  AuthStatus status;

  QProcess process;
  SetUpAuthCommand(process, options, { "status" });
  process.start();

  if (!process.waitForFinished(10000))
  {
    process.kill();
    status.Error = "Claude Code did not report its authentication status.";
    return status;
  }

  const auto document = QJsonDocument::fromJson(process.readAllStandardOutput());

  if (!document.isObject())
  {
    status.Error = "Claude Code reported its authentication status in an unknown format.";
    return status;
  }

  const auto object = document.object();
  status.LoggedIn = object.value("loggedIn").toBool();
  status.Method = object.value("authMethod").toString();
  status.Subscription = object.value("subscriptionType").toString();
  status.ApiKeySource = object.value("apiKeySource").toString();
  status.ApiProvider = object.value("apiProvider").toString();

  return status;
}

QProcessEnvironment QmitkClaudeCodeProcess::GetEnvironment(const Options& options)
{
  auto environment = QProcessEnvironment::systemEnvironment();

  if (options.IgnoreApiKeyVariable)
    environment.remove("ANTHROPIC_API_KEY");

  // An npm install is a script with "#!/usr/bin/env node", which must find
  // the node that sits next to it, also when the application's PATH lacks it.
  if (!options.Executable.isEmpty())
  {
    const auto directory = QDir::toNativeSeparators(QFileInfo(options.Executable).absolutePath());
    const auto path = environment.value("PATH");
    environment.insert("PATH", path.isEmpty() ? directory : directory + QDir::listSeparator() + path);
  }

  // Claude Code refuses a certificate that no authority it knows has signed.
  if (!options.TrustedCertificateFile.isEmpty() && !environment.contains("NODE_EXTRA_CA_CERTS"))
    environment.insert("NODE_EXTRA_CA_CERTS", QDir::toNativeSeparators(options.TrustedCertificateFile));

  for (const auto& name : ParentSessionVariables)
    environment.remove(name);

  // The MCP server listens on this computer, which a configured HTTP proxy
  // would look for on its own host. Which spelling Claude Code reads first
  // is not known, so both get the combined list.
  QStringList exempt;

  for (const auto& name : { QString("no_proxy"), QString("NO_PROXY") })
  {
    // One variable on Windows, where names ignore the case.
    if (const auto value = environment.value(name); !value.isEmpty() && !exempt.contains(value))
      exempt << value;
  }

  exempt << "127.0.0.1" << "localhost" << "::1";

  if (!options.DirectHost.isEmpty() && !exempt.contains(options.DirectHost))
    exempt << options.DirectHost;

  const auto noProxy = exempt.join(',');
  environment.insert("no_proxy", noProxy);
  environment.insert("NO_PROXY", noProxy);

  return environment;
}

void QmitkClaudeCodeProcess::SetUpAuthCommand(QProcess& process, const Options& options, const QStringList& arguments)
{
  process.setProgram(options.Executable);
  process.setArguments(QStringList{ SettingSources, "auth" } + arguments);
  process.setWorkingDirectory(options.WorkingDirectory);
  process.setProcessEnvironment(GetEnvironment(options));
}

void QmitkClaudeCodeProcess::Start(const Options& options)
{
  if (this->IsRunning())
  {
    emit ErrorOccurred("Claude Code is already running.");
    return;
  }

  QStringList arguments = {
    "-p",
    "--input-format", "stream-json",
    "--output-format", "stream-json",
    "--verbose",
    "--include-partial-messages",
    "--tools", "",
    "--strict-mcp-config",
    "--mcp-config", options.McpConfigFile,
    "--permission-mode", "dontAsk",
    SettingSources,
    // Claude Code's own memory would ask the agent to write files with the
    // built-in tools, which are removed.
    "--settings", R"({"disableClaudeAiConnectors": true, "autoMemoryEnabled": false})"
  };

  if (!options.AllowedTools.isEmpty())
    arguments << "--allowedTools" << options.AllowedTools.join(',');

  if (!options.AppendSystemPromptFile.isEmpty())
    arguments << "--append-system-prompt-file" << options.AppendSystemPromptFile;

  if (!options.Model.isEmpty())
    arguments << "--model" << options.Model;

  if (!options.Effort.isEmpty())
    arguments << "--effort" << options.Effort;

  // The equals form keeps a value starting with a dash from being parsed as a flag.
  if (!options.ResumeSessionId.isEmpty())
    arguments << QString("--resume=%1").arg(options.ResumeSessionId);

  m_OutputBuffer.clear();
  m_ErrorOutput.clear();

  m_Process->setProgram(options.Executable);
  m_Process->setArguments(arguments);
  m_Process->setWorkingDirectory(options.WorkingDirectory);
  m_Process->setProcessEnvironment(GetEnvironment(options));
  m_Process->start();

  if (!m_Process->waitForStarted(10000))
    return; // OnErrorOccurred() reported it.

  // Like the Agent SDK, open the control channel before the first message.
  m_InitializeRequestId = this->SendControlRequest({ { "subtype", "initialize" }, { "hooks", QJsonValue::Null } });

  // The settings name the effort Claude Code applies, which is its default
  // only if none was passed.
  m_SettingsRequestId = options.Effort.isEmpty()
    ? this->SendControlRequest({ { "subtype", "get_settings" } })
    : QString();
}

bool QmitkClaudeCodeProcess::IsRunning() const
{
  return m_Process->state() != QProcess::NotRunning;
}

void QmitkClaudeCodeProcess::SendUserMessage(const QString& text)
{
  // Claude Code takes a message that starts with a slash for one of its
  // commands, also as a list of content blocks. Anything in front of the
  // slash makes it text for the model.
  const QJsonObject message = {
    { "role", "user" },
    { "content", text.startsWith('/') ? ' ' + text : text }
  };

  this->WriteLine({
    { "type", "user" },
    { "message", message },
    { "parent_tool_use_id", QJsonValue::Null },
    { "session_id", "default" }
  });
}

void QmitkClaudeCodeProcess::Interrupt()
{
  this->SendControlRequest({ { "subtype", "interrupt" } });
}

void QmitkClaudeCodeProcess::Kill()
{
  if (!this->IsRunning())
    return;

  m_Process->kill();
  m_Process->waitForFinished(3000);
}

void QmitkClaudeCodeProcess::WriteLine(const QJsonObject& object)
{
  if (!this->IsRunning())
  {
    emit ErrorOccurred("Claude Code is not running.");
    return;
  }

  m_Process->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
}

QString QmitkClaudeCodeProcess::SendControlRequest(const QJsonObject& request)
{
  const auto requestId = QString("req_%1_%2")
    .arg(++m_RequestCounter)
    .arg(QRandomGenerator::global()->generate(), 8, 16, QChar('0'));

  this->WriteLine({
    { "type", "control_request" },
    { "request_id", requestId },
    { "request", request }
  });

  return requestId;
}

void QmitkClaudeCodeProcess::OnControlResponse(const QJsonObject& message)
{
  const auto response = message.value("response").toObject();
  const auto requestId = response.value("request_id").toString();

  // An older Claude Code answers this request with an error.
  if (!m_SettingsRequestId.isEmpty() && requestId == m_SettingsRequestId)
  {
    const auto applied = response.value("response").toObject().value("applied").toObject();
    const auto model = applied.value("model").toString();
    const auto effort = applied.value("effort").toString();

    if (response.value("subtype").toString() == "success" && !model.isEmpty() && !effort.isEmpty())
      emit DefaultEffortReported(model, effort);

    return;
  }

  if (requestId != m_InitializeRequestId || response.value("subtype").toString() != "success")
    return;

  QList<ModelInfo> models;

  for (const auto& entry : response.value("response").toObject().value("models").toArray())
  {
    const auto object = entry.toObject();

    ModelInfo model;
    model.Value = object.value("value").toString();
    model.ResolvedModel = object.value("resolvedModel").toString();
    model.DisplayName = object.value("displayName").toString();
    model.Description = object.value("description").toString();

    if (object.value("supportsEffort").toBool())
    {
      for (const auto& level : object.value("supportedEffortLevels").toArray())
        model.EffortLevels << level.toString();
    }

    if (!model.Value.isEmpty())
      models << model;
  }

  // Listeners take the list for what the account can use and would drop the
  // user's choice of a model over an answer that could not be read.
  if (models.isEmpty())
  {
    MITK_WARN << "Claude Code did not list any models.";
    return;
  }

  emit Initialized(models);
}

void QmitkClaudeCodeProcess::OnReadyReadStandardOutput()
{
  m_OutputBuffer += m_Process->readAllStandardOutput();

  qsizetype lineEnd;

  while ((lineEnd = m_OutputBuffer.indexOf('\n')) >= 0)
  {
    const auto line = m_OutputBuffer.left(lineEnd).trimmed();
    m_OutputBuffer.remove(0, lineEnd + 1);

    if (line.isEmpty())
      continue;

    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(line, &error);

    if (document.isObject())
    {
      const auto object = document.object();

      if (object.value("type").toString() == "control_response")
        this->OnControlResponse(object);

      emit MessageReceived(object);
    }
    else
    {
      MITK_WARN << "Unexpected output of Claude Code: " << line.left(200).toStdString();
    }
  }
}

void QmitkClaudeCodeProcess::OnReadyReadStandardError()
{
  m_ErrorOutput += m_Process->readAllStandardError();

  if (m_ErrorOutput.size() > MaxErrorOutputSize)
    m_ErrorOutput = m_ErrorOutput.right(MaxErrorOutputSize);
}

void QmitkClaudeCodeProcess::OnFinished(int exitCode, QProcess::ExitStatus)
{
  this->OnReadyReadStandardOutput();
  this->OnReadyReadStandardError();

  emit Finished(exitCode, QString::fromUtf8(m_ErrorOutput).trimmed());
}

void QmitkClaudeCodeProcess::OnErrorOccurred(QProcess::ProcessError error)
{
  if (error == QProcess::FailedToStart)
    emit ErrorOccurred(QString("Cannot start Claude Code (%1): %2").arg(m_Process->program(), m_Process->errorString()));
}
