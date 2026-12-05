/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkIconTheme.h>

#include <mitkLog.h>

#include <QApplication>
#include <QColor>
#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QImage>
#include <QMetaEnum>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QRegularExpression>
#include <QStyle>
#include <QStyleOption>
#include <QSvgRenderer>

#include <algorithm>
#include <memory>
#include <optional>

namespace
{
  /* Icons are rendered on the GUI thread only, so plain statics suffice. The
   * generation counter starts at 1 because 0 marks an engine that never
   * themed its SVG.
   */
  unsigned s_Generation = 1;
  bool s_Parsed = false;
  QString s_Color;
  QString s_AccentColor;
  QString s_SelectionColor;
  QString s_WarningTextColor;
  QString s_ErrorColor;
  QString s_WarningColor;
  QString s_MidColor;

  /* Returns the declared colors keyed by their lower-case names. The pattern
   * also picks up CSS declarations such as "color: #ffffff", which no lookup
   * asks for. */
  QHash<QString, QString> ParseDeclarations(const QString &styleSheet)
  {
    static const QRegularExpression declaration(QStringLiteral(R"(([\w.]+)\s*[=:]\s*(#[0-9a-f]{6}))"),
      QRegularExpression::CaseInsensitiveOption);

    QHash<QString, QString> declarations;

    for (auto it = declaration.globalMatch(styleSheet); it.hasNext();)
    {
      const auto match = it.next();
      const auto name = match.captured(1).toLower();

      if (!declarations.contains(name))
        declarations.insert(name, match.captured(2));
    }

    return declarations;
  }

  int KeyToValue(const QMetaEnum &metaEnum, QStringView key)
  {
    for (int i = 0; i < metaEnum.keyCount(); ++i)
    {
      if (key.compare(QLatin1StringView(metaEnum.key(i)), Qt::CaseInsensitive) == 0)
        return metaEnum.value(i);
    }

    return -1;
  }

  void EnsureParsed()
  {
    if (s_Parsed)
      return;

    const auto styleSheet = qApp != nullptr
      ? qApp->styleSheet()
      : QString();

    const auto declarations = ParseDeclarations(styleSheet);

    auto declared = [&declarations](const QString &name, const QString &fallback) {
      return declarations.value(name.toLower(), fallback);
    };

    s_Color = declared(QStringLiteral("iconColor"), QStringLiteral("#000000"));
    s_AccentColor = declared(QStringLiteral("iconAccentColor"), QStringLiteral("#ffffff"));
    s_SelectionColor = declared(QStringLiteral("selectionColor"), QString());
    s_ErrorColor = declared(QStringLiteral("iconErrorColor"), QStringLiteral("#c62828"));
    s_WarningColor = declared(QStringLiteral("iconWarningColor"), QStringLiteral("#b26a00"));
    s_MidColor = declared(QStringLiteral("midColor"), QStringLiteral("#a0a0a0"));

    // Warnings already have a rule of their own, for rich text; reading it
    // keeps the theme from stating the colour twice. The rule may use any CSS
    // colour notation, so the value is normalized to the "#rrggbb" form the
    // other theme colours have; the lookbehind keeps properties such as
    // background-color from being taken for the text colour.
    static const QRegularExpression warningRule(
      QStringLiteral("font\\.warning\\s*\\{[^}]*?(?<![-\\w])color\\s*:\\s*([^;}\\s]+)"),
      QRegularExpression::CaseInsensitiveOption);
    const auto warning = warningRule.match(styleSheet);
    const auto warningColor = warning.hasMatch() ? QColor::fromString(warning.captured(1)) : QColor();
    s_WarningTextColor = warningColor.isValid() ? warningColor.name() : QString();
    s_Parsed = true;
  }

  /* SVG allows both the six-digit and the equivalent three-digit notation of a
   * hexadecimal color code, hence both spellings of a magic color must be
   * replaced. The negative lookahead keeps the three-digit notation from
   * matching the leading half of an unrelated six-digit color code.
   */
  QString ReplaceMagicColor(const QString &svg, const QString &magicColors, const QString &themeColor)
  {
    const QRegularExpression re(QString("#(?:%1)(?![0-9a-f])").arg(magicColors),
      QRegularExpression::CaseInsensitiveOption);

    return QString(svg).replace(re, themeColor);
  }

  /* The accent color goes first, so that a custom icon color equal to the
   * magic accent color is not themed away again.
   */
  QByteArray ThemeSVG(const QByteArray &originalSVG, const std::optional<QString> &color)
  {
    auto themedSVG = ReplaceMagicColor(QString(originalSVG), QStringLiteral("ff00ff|f0f"), QmitkIconTheme::GetAccentColor());
    themedSVG = ReplaceMagicColor(themedSVG, QStringLiteral("00ff00|0f0"), color.value_or(QmitkIconTheme::GetColor()));

    return themedSVG.toUtf8();
  }

  /* Renders the themed SVG at the size and device pixel ratio it is displayed
   * with, so icons stay sharp on high-DPI screens and no icon is rasterized at
   * the arbitrary size declared in its file. Rendered pixmaps are shared
   * through QPixmapCache under a key derived from the themed SVG content, so a
   * theme switch simply leads to new keys and needs no invalidation.
   */
  class ThemedIconEngine : public QIconEngine
  {
  public:
    ThemedIconEngine(const QByteArray &originalSVG, const std::optional<QString> &color)
      // Deep copy: callers may pass a QByteArray::fromRawData() view over a
      // buffer that is gone by the time the icon is first painted.
      : m_SVG(originalSVG.constData(), originalSVG.size()),
        m_Color(color)
    {
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
      const auto *device = painter->device();
      const auto scale = device != nullptr
        ? device->devicePixelRatio()
        : qApp->devicePixelRatio();

      painter->drawPixmap(rect, this->scaledPixmap(rect.size(), mode, state, scale));
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
      return this->scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
      this->EnsureCurrent();

      if (!m_Renderer->isValid())
        return QPixmap();

      const auto ratio = scale > 0.0 ? scale : 1.0;
      const auto deviceSize = (QSizeF(this->actualSize(size, mode, state)) * ratio).toSize();

      if (deviceSize.isEmpty())
        return QPixmap();

      // The disabled variant is derived from the palette, hence the key includes it.
      const auto key = QStringLiteral("%1/%2x%3@%4/%5/%6")
        .arg(m_CacheKeyPrefix)
        .arg(deviceSize.width())
        .arg(deviceSize.height())
        .arg(qRound(ratio * 1000))
        .arg(static_cast<int>(mode))
        .arg(QApplication::palette().cacheKey());

      QPixmap pixmap;

      if (!QPixmapCache::find(key, &pixmap))
      {
        pixmap = this->Render(deviceSize);

        if (mode != QIcon::Normal)
        {
          QStyleOption option;
          option.palette = QApplication::palette();
          pixmap = QApplication::style()->generatedIconPixmap(mode, pixmap, &option);
        }

        pixmap.setDevicePixelRatio(ratio);
        QPixmapCache::insert(key, pixmap);
      }

      return pixmap;
    }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override
    {
      this->EnsureCurrent();

      // Only the aspect ratio of the declared size matters for a vector icon.
      return m_Renderer->defaultSize().scaled(size, Qt::KeepAspectRatio);
    }

    bool isNull() override
    {
      this->EnsureCurrent();
      return !m_Renderer->isValid();
    }

    QIconEngine *clone() const override
    {
      return new ThemedIconEngine(m_SVG, m_Color);
    }

  private:
    void EnsureCurrent()
    {
      if (m_Generation == s_Generation)
        return;

      const auto themedSVG = ThemeSVG(m_SVG, m_Color);

      m_Renderer = std::make_unique<QSvgRenderer>(themedSVG);
      m_Renderer->setAspectRatioMode(Qt::KeepAspectRatio);

      m_CacheKeyPrefix = QStringLiteral("QmitkIconTheme/")
        + QString::fromLatin1(QCryptographicHash::hash(themedSVG, QCryptographicHash::Md5).toHex());

      m_Generation = s_Generation;
    }

    QPixmap Render(const QSize &deviceSize) const
    {
      QImage image(deviceSize, QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);

      {
        QPainter painter(&image);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        m_Renderer->render(&painter);
      }

      return QPixmap::fromImage(image);
    }

    QByteArray m_SVG;
    std::optional<QString> m_Color;
    std::unique_ptr<QSvgRenderer> m_Renderer;
    QString m_CacheKeyPrefix;
    unsigned m_Generation = 0;
  };
}

QmitkIconTheme::QmitkIconTheme() = default;

QmitkIconTheme::~QmitkIconTheme() = default;

QmitkIconTheme *QmitkIconTheme::GetInstance()
{
  static QmitkIconTheme instance;
  return &instance;
}

QIcon QmitkIconTheme::GetIcon(const QByteArray &originalSVG)
{
  return QIcon(new ThemedIconEngine(originalSVG, std::nullopt));
}

QIcon QmitkIconTheme::GetIcon(const QByteArray &originalSVG, const QString &color)
{
  return QIcon(new ThemedIconEngine(originalSVG, color));
}

QIcon QmitkIconTheme::GetIcon(const QString &resourcePath)
{
  QFile resourceFile(resourcePath);

  if (resourceFile.open(QIODevice::ReadOnly))
  {
    auto originalSVG = resourceFile.readAll();
    return GetIcon(originalSVG);
  }

  MITK_WARN << "Could not read " << resourcePath.toStdString();
  return QIcon();
}

QByteArray QmitkIconTheme::GetThemedSVG(const QByteArray &originalSVG, const QString &color)
{
  return ThemeSVG(originalSVG, color);
}

QString QmitkIconTheme::GetColor()
{
  EnsureParsed();
  return s_Color;
}

QString QmitkIconTheme::GetAccentColor()
{
  EnsureParsed();
  return s_AccentColor;
}

QString QmitkIconTheme::GetSelectionColor()
{
  EnsureParsed();
  return s_SelectionColor;
}

QString QmitkIconTheme::GetWarningTextColor()
{
  EnsureParsed();
  return s_WarningTextColor;
}

QString QmitkIconTheme::GetErrorColor()
{
  EnsureParsed();
  return s_ErrorColor;
}

QString QmitkIconTheme::GetWarningColor()
{
  EnsureParsed();
  return s_WarningColor;
}

QString QmitkIconTheme::GetMidColor()
{
  EnsureParsed();
  return s_MidColor;
}

bool QmitkIconTheme::IsDarkTheme()
{
  // Icons are light in the dark theme and vice versa.
  return QColor(GetColor()).lightness() > 127;
}

QPalette QmitkIconTheme::ParsePalette(const QString &styleSheet)
{
  static const QString prefix = QStringLiteral("palette.");

  const auto declarations = ParseDeclarations(styleSheet);
  const auto roles = QMetaEnum::fromType<QPalette::ColorRole>();
  const auto groups = QMetaEnum::fromType<QPalette::ColorGroup>();

  struct Entry
  {
    QPalette::ColorGroup Group;
    QPalette::ColorRole Role;
    QColor Color;
  };

  QList<Entry> entries;

  for (auto it = declarations.cbegin(); it != declarations.cend(); ++it)
  {
    if (!it.key().startsWith(prefix))
      continue;

    const auto parts = QStringView(it.key()).mid(prefix.size()).split(QLatin1Char('.'));
    const auto role = parts.size() <= 2 ? KeyToValue(roles, parts.back()) : -1;
    const auto group = parts.size() == 2 ? KeyToValue(groups, parts.front()) : static_cast<int>(QPalette::All);
    const auto validGroup = group == QPalette::All || (group >= 0 && group < QPalette::NColorGroups);

    if (role < 0 || role >= QPalette::NColorRoles || !validGroup)
    {
      MITK_WARN << "The style sheet declares the unknown palette color " << it.key().toStdString();
      continue;
    }

    entries.append({static_cast<QPalette::ColorGroup>(group), static_cast<QPalette::ColorRole>(role), QColor(it.value())});
  }

  // Declarations for all groups go first, so that group-specific ones override them.
  std::stable_partition(entries.begin(), entries.end(), [](const Entry &entry) { return entry.Group == QPalette::All; });

  QPalette palette;

  for (const auto &entry : entries)
    palette.setColor(entry.Group, entry.Role, entry.Color);

  return palette;
}

void QmitkIconTheme::Refresh()
{
  const auto color = s_Color;
  const auto accentColor = s_AccentColor;
  const auto selectionColor = s_SelectionColor;
  const auto warningTextColor = s_WarningTextColor;
  const auto errorColor = s_ErrorColor;
  const auto warningColor = s_WarningColor;
  const auto midColor = s_MidColor;

  s_Parsed = false;
  EnsureParsed();

  if (color == s_Color && accentColor == s_AccentColor && selectionColor == s_SelectionColor
      && warningTextColor == s_WarningTextColor && errorColor == s_ErrorColor && warningColor == s_WarningColor
      && midColor == s_MidColor)
    return;

  ++s_Generation;

  emit GetInstance()->Changed();
}
