/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkCitationCard.h>

#include <mitkExceptionMacro.h>

#include <QDesktopServices>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QUrl>

namespace
{
  // Shared by all cards, so that a closed card stays closed wherever it would
  // be created again in this application session.
  QSet<QString>& GetClosedKeys()
  {
    static QSet<QString> keys;
    return keys;
  }

  QString GetLink(const QString& url, const QString& toolTip, const QString& text)
  {
    return QStringLiteral("<a href=\"%1\" title=\"%2\">%3</a>").arg(url.toHtmlEscaped(), toolTip.toHtmlEscaped(), text);
  }

  QString GetShownURL(const QString& url)
  {
    return QString(url).remove(QRegularExpression(QStringLiteral("^https?://")));
  }

  QString GetCitationRequest(const QString& name, const std::vector<QmitkCitationCard::Citation>& citations)
  {
    QStringList links;

    for (std::size_t i = 0; i < citations.size(); ++i)
    {
      const auto toolTip = QStringLiteral("%1: %2").arg(citations[i].Reference, GetShownURL(citations[i].URL));
      links << GetLink(citations[i].URL, toolTip, QStringLiteral("[%1]").arg(i + 1));
    }

    QString citedLinks = links.front();

    if (links.size() > 1)
    {
      const auto last = links.takeLast();
      citedLinks = QStringLiteral("%1%2 and %3").arg(links.join(", "), links.size() > 1 ? "," : "", last);
    }

    return QStringLiteral("If you use %1 in a publication, please cite %2.").arg(name.toHtmlEscaped(), citedLinks);
  }

  QString GetCitationMessage(const QString& request)
  {
    return QStringLiteral(
      "<p style=\"margin: 0;\">%1</p>"
      "<p style=\"margin: 6px 0 0 0;\">Also, please follow MITK's %2.</p>")
      .arg(request,
        GetLink(QStringLiteral("mitk:welcome/contribute"), QStringLiteral("Feedback & Contribution tab of the Welcome screen"),
          QStringLiteral("citation guidelines")));
  }
}

QmitkCitationCard* QmitkCitationCard::Create(const QString& key, const QString& name, const std::vector<Citation>& citations,
  QWidget* parent)
{
  if (citations.empty())
    mitkThrow() << "A citation card for " << name.toStdString() << " needs at least one citation.";

  return CreateWithRequest(key, GetCitationRequest(name, citations), parent);
}

QmitkCitationCard* QmitkCitationCard::CreateWithRequest(const QString& key, const QString& request, QWidget* parent)
{
  if (request.isEmpty())
    mitkThrow() << "The citation card " << key.toStdString() << " needs a request.";

  if (GetClosedKeys().contains(key))
    return nullptr;

  return new QmitkCitationCard(key, request, parent);
}

QmitkCitationCard::QmitkCitationCard(const QString& key, const QString& request, QWidget* parent)
  : QmitkInfoCard(parent)
{
  this->SetMessage(GetCitationMessage(request), Severity::Hint);
  this->SetClosable(true);

  connect(this, &QmitkInfoCard::LinkActivated, this, [](const QString& link) {
    QDesktopServices::openUrl(QUrl(link));
  });

  connect(this, &QmitkInfoCard::Closed, this, [key]() {
    GetClosedKeys().insert(key);
  });
}
