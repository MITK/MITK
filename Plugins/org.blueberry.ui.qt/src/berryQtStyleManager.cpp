/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "berryQtStyleManager.h"

#include <QApplication>
#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include <QStringList>
#include <QDirIterator>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleHints>

#include <berryLog.h>
#include "berryPlatformUI.h"
#include "berryQtPreferences.h"

#include "berryWorkbenchPlugin.h"

#include <mitkIPreferences.h>

#include <QmitkIconTheme.h>

namespace
{
  /* The color scheme is what Qt applies to title bars and native dialogs.
   * Only a theme that declares the Window color of its palette implies one;
   * Unknown lets both follow the operating system. */
  Qt::ColorScheme GetColorScheme(const QPalette &palette)
  {
    if (!palette.isBrushSet(QPalette::Active, QPalette::Window))
      return Qt::ColorScheme::Unknown;

    return palette.color(QPalette::Active, QPalette::Window).lightness() < 128
      ? Qt::ColorScheme::Dark
      : Qt::ColorScheme::Light;
  }
}

namespace berry
{
const QString QtStyleManager::DEFAULT_FONT = QStringLiteral("Roboto");
const int QtStyleManager::DEFAULT_FONT_SIZE = 10;

QtStyleManager::QtStyleManager()
  : m_currentFont(DEFAULT_FONT),
    m_currentFontSize(DEFAULT_FONT_SIZE),
    m_themedTitleBars(true),
    m_themeColorScheme(Qt::ColorScheme::Unknown)
{
  AddDefaultStyle();
  AddDefaultFonts();
  ReadPreferences();
}

void QtStyleManager::ReadPreferences()
{
  auto* stylePref = WorkbenchPlugin::GetDefault()->GetPreferences()->Node(QtPreferences::QT_STYLES_NODE);

  QString paths = QString::fromStdString(stylePref->Get(QtPreferences::QT_STYLE_SEARCHPATHS, ""));
  QStringList pathList = paths.split(";", Qt::SkipEmptyParts);
  QStringListIterator it(pathList);
  while (it.hasNext())
  {
    AddStyles(it.next());
  }

  m_themedTitleBars = stylePref->GetBool(QtPreferences::QT_THEMED_TITLE_BARS, true);

  QString styleName = QString::fromStdString(stylePref->Get(QtPreferences::QT_STYLE_NAME, ""));
  // if a style is contributed via the Qt resource mechanism, it may not be
  // registered yet.
  if (Contains(styleName))
    SetStyle(styleName);
  else
    SetDefaultStyle();
}

QtStyleManager::~QtStyleManager()
{
  for (FileNameToStyleMap::const_iterator i = styles.begin(); i != styles.end(); ++i)
  {
    delete i.value();
  }
}

void QtStyleManager::AddDefaultStyle()
{
  AddStyle(":/org.blueberry.ui.qt/darkstyle.qss", "Dark");
  AddStyle(":/org.blueberry.ui.qt/lightstyle.qss", "Light");
  defaultStyle = styles[":/org.blueberry.ui.qt/darkstyle.qss"];
}

void QtStyleManager::AddDefaultFonts()
{
  m_customFontNames.append(QString("<<system>>"));
  this->AddFontFamilies();
}

void QtStyleManager::AddFontFamilies()
{
  QDirIterator fontFamilyIt(":/org.blueberry.ui.qt/fonts", QDir::Dirs);

  while (fontFamilyIt.hasNext())
  {
    fontFamilyIt.next();
    QDirIterator fontIt(fontFamilyIt.filePath(), { "*.ttf" });

    while (fontIt.hasNext())
    {
      fontIt.next();
      QFontDatabase::addApplicationFont(fontIt.filePath());
    }

    m_customFontNames.push_back(fontFamilyIt.fileName());
  }
}

void QtStyleManager::ClearStyles()
{
  for (FileNameToStyleMap::iterator i = styles.begin(); i != styles.end(); )
  {
    if (!i.value()->fileName.startsWith(':'))
    {
      delete i.value();
      i = styles.erase(i);
    }
    else ++i;
  }
  SetDefaultStyle();
}

QtStyleManager::Style QtStyleManager::GetStyle() const
{
  return Style(currentStyle->name, currentStyle->fileName);
}

QString QtStyleManager::GetStylesheet() const
{
  return currentStyle->stylesheet;
}

QString QtStyleManager::GetActiveTabStylesheet() const
{
  return currentStyle->activeTabStylesheet;
}

QString QtStyleManager::GetTabStylesheet() const
{
  return currentStyle->tabStylesheet;
}

void QtStyleManager::AddStyle(const QString& styleFileName,
    const QString& styleName)
{
  auto newStyle = new ExtStyle();

  if (styleName.isEmpty())
  {
    QFileInfo info(styleFileName);
    newStyle->name = info.completeBaseName();
  }
  else
  {
    newStyle->name = styleName;
  }

  newStyle->fileName = styleFileName;

  styles.insert(newStyle->fileName, newStyle);
}

void QtStyleManager::GetFonts(QStringList& fontNames) const
{
  fontNames = m_customFontNames;
}

QString QtStyleManager::GetFont() const
{
  return m_currentFont;
}

void QtStyleManager::AddStyles(const QString& path)
{
  QDirIterator dirIt(path);
  while (dirIt.hasNext())
  {
    QString current = dirIt.next();
    QFileInfo info = dirIt.fileInfo();
    if (info.isFile() && info.isReadable())
    {
      QString fileName = info.fileName();
      if (fileName.endsWith("-tab.qss") || fileName.endsWith("-activetab.qss"))
        continue;

      if (fileName.endsWith(".qss"))
        AddStyle(current);
    }
  }
}

void QtStyleManager::ReadStyleData(ExtStyle* style)
{
  QString tabStyleFileName(style->fileName);
  QString activeTabStyleFileName(style->fileName);

  int index = style->fileName.lastIndexOf(".qss");
  tabStyleFileName.replace(index, 4, "-tab.qss");
  activeTabStyleFileName.replace(index, 4, "-activetab.qss");

  QFile styleFile(style->fileName);
  if (styleFile.open(QIODevice::ReadOnly))
  {
    QTextStream in(&styleFile);
    style->stylesheet = in.readAll();
  }
  else
  {
    BERRY_WARN << "Could not read " << style->fileName.toStdString();
  }

  QFile tabStyleFile(tabStyleFileName);
  if (tabStyleFile.open(QIODevice::ReadOnly))
  {
    QTextStream in(&tabStyleFile);
    style->tabStylesheet = in.readAll();
  }
  else
  {
    BERRY_WARN << "Could not read " << tabStyleFileName.toStdString();
  }

  QFile activeTabStyleFile(activeTabStyleFileName);
  if (activeTabStyleFile.open(QIODevice::ReadOnly))
  {
    QTextStream in(&activeTabStyleFile);
    style->activeTabStylesheet = in.readAll();
  }
  else
  {
    BERRY_WARN << "Could not read " << activeTabStyleFileName.toStdString();
  }
}

void QtStyleManager::RemoveStyle(const QString& styleFileName)
{
  if (currentStyle->fileName == styleFileName)
  {
    SetDefaultStyle();
  }

  delete styles.take(styleFileName);
}

void QtStyleManager::RemoveStyles(const QString& repo)
{
  if (repo.isEmpty())
  {
    ClearStyles();
    return;
  }

  for (FileNameToStyleMap::iterator i = styles.begin(); i != styles.end();)
  {
    ExtStyle* style = i.value();
    QFileInfo info(style->fileName);
    if (info.absolutePath() == repo)
    {
      if (style->name == currentStyle->name)
      {
        SetDefaultStyle();
      }

      i = styles.erase(i);
      delete style;
    }
    else
    {
      ++i;
    }
  }
}

void QtStyleManager::GetStyles(StyleList& styleNames) const
{
  for (FileNameToStyleMap::const_iterator i = styles.begin(); i != styles.end(); ++i)
    styleNames.push_back(Style(i.value()->name, i.value()->fileName));
}

void QtStyleManager::SetStyle(const QString& fileName)
{
  if (fileName.isEmpty())
  {
    SetDefaultStyle();
    return;
  }

  FileNameToStyleMap::const_iterator i = styles.find(fileName);

  ExtStyle* style = nullptr;
  if (i == styles.end())
  {
    BERRY_WARN << "Style " + fileName.toStdString() << " does not exist";
    style = defaultStyle;
  }
  else
  {
    style = i.value();
  }
  currentStyle = style;

  ReadStyleData(style);

  this->UpdateWorkbenchStyleSheet();

  if (PlatformUI::IsWorkbenchRunning())
    PlatformUI::GetWorkbench()->UpdateTheme();
}

void QtStyleManager::SetFont(const QString& fontName)
{
  m_currentFont = fontName.isEmpty()
    ? DEFAULT_FONT
    : fontName;
}

void QtStyleManager::SetFontSize(int fontSize)
{
  m_currentFontSize = fontSize <= 0
    ? DEFAULT_FONT_SIZE
    : fontSize;
}

void QtStyleManager::UpdateWorkbenchFont()
{
  this->UpdateWorkbenchStyleSheet();
  PlatformUI::GetWorkbench()->UpdateTheme();
}

void QtStyleManager::SetThemedTitleBars(bool themed)
{
  m_themedTitleBars = themed;
  this->UpdateColorScheme();
}

bool QtStyleManager::CanThemeTitleBars() const
{
  return m_themeColorScheme != Qt::ColorScheme::Unknown;
}

void QtStyleManager::UpdateColorScheme() const
{
  QGuiApplication::styleHints()->setColorScheme(m_themedTitleBars
    ? m_themeColorScheme
    : Qt::ColorScheme::Unknown);
}

void QtStyleManager::UpdateWorkbenchStyleSheet()
{
  auto fontFamily = m_currentFont;
  auto fontSize = m_currentFontSize;

  if (fontFamily == "<<system>>" || fontFamily.isEmpty())
  {
    auto systemFont = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    fontFamily = systemFont.family();
    fontSize = systemFont.pointSize();
  }

  auto sheet = QString("* {\n  font-family: \"%1\";\n  font-size: %2pt;\n}\n\n%3")
    .arg(fontFamily)
    .arg(fontSize)
    .arg(currentStyle->stylesheet);

  // The palette goes first, so that whatever reacts to the refresh below
  // already sees the palette of the new theme.
  const auto palette = QmitkIconTheme::ParsePalette(sheet);
  QApplication::setPalette(palette);
  m_themeColorScheme = GetColorScheme(palette);
  this->UpdateColorScheme();

  // The style sheet does not change the application font, which is the base of
  // every QFont created without a widget (item models, off-screen painting, text
  // documents, font metrics before a widget is polished).
  qApp->setFont(QFont(fontFamily, fontSize));
  qApp->setStyleSheet(sheet);
  QmitkIconTheme::Refresh();
}

QtStyleManager::Style QtStyleManager::GetDefaultStyle() const
{
  return Style(defaultStyle->name, defaultStyle->fileName);
}

void QtStyleManager::SetDefaultStyle()
{
  SetStyle(defaultStyle->fileName);
}

bool QtStyleManager::Contains(const QString& fileName) const
{
  return styles.contains(fileName);
}

}
