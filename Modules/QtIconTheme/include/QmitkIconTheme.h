/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkIconTheme_h
#define QmitkIconTheme_h

#include <MitkQtIconThemeExports.h>

#include <QByteArray>
#include <QIcon>
#include <QObject>
#include <QPalette>
#include <QString>

/**
 * \brief Theme-aware icon and color management.
 *
 * A theme declares its colors in lines of the form "name = #rrggbb",
 * conventionally in a comment at the top of its style sheet. Names are
 * case-insensitive, and the first declaration of a name counts.
 *
 * SVG icons are recolored by replacing the magic icon color \#00ff00 and the
 * magic accent color \#ff00ff, in six-digit or three-digit notation, with the
 * icon colors declared in the application style sheet. Icons created by
 * GetIcon() are rendered from the SVG at the size and device pixel ratio they
 * are displayed with, so they stay sharp at any scale, and they follow theme
 * switches at runtime: after Refresh() they re-render in the current colors
 * on their next repaint, so callers can store them like any other QIcon.
 * Consumers that derive and cache anything else from the theme colors connect
 * to Changed().
 *
 * \sa QmitkColoredNodeDescriptor
 */
class MITKQTICONTHEME_EXPORT QmitkIconTheme : public QObject
{
  Q_OBJECT

public:
  /**
   * \brief Returns the single instance, which exists to emit Changed().
   */
  static QmitkIconTheme *GetInstance();

  /**
   * \brief Creates a theme-colored icon from raw SVG data.
   * \param[in] originalSVG The original SVG content as a byte array.
   * \return A QIcon that renders in the icon colors of the current theme.
   */
  static QIcon GetIcon(const QByteArray &originalSVG);

  /**
   * \brief Creates an icon from raw SVG data with a custom icon color.
   *
   * The magic icon color is replaced by \p color instead of the icon color
   * of the current theme, while the magic accent color still follows the
   * theme.
   *
   * \param[in] originalSVG The original SVG content as a byte array.
   * \param[in] color A CSS-compatible color string (e.g., "#ff0000").
   * \return A QIcon that renders the SVG in the given icon color.
   */
  static QIcon GetIcon(const QByteArray &originalSVG, const QString &color);

  /**
   * \brief Creates a theme-colored icon from an SVG resource file.
   * \param[in] resourcePath The Qt resource path to the SVG file.
   * \return A QIcon that renders in the icon colors of the current theme,
   *         or a null icon if the resource cannot be read.
   */
  static QIcon GetIcon(const QString &resourcePath);

  /**
   * \brief Recolors raw SVG data like GetIcon(const QByteArray&, const QString&).
   *
   * For SVG that is not rendered as an icon, like illustrations in HTML
   * documents. Both notations of the magic colors are replaced, regardless
   * of case.
   *
   * \param[in] originalSVG The original SVG content as a byte array.
   * \param[in] color A CSS-compatible color string that replaces the magic
   *            icon color.
   * \return The SVG content with the magic icon color replaced by \p color
   *         and the magic accent color by the accent color of the current theme.
   */
  static QByteArray GetThemedSVG(const QByteArray &originalSVG, const QString &color);

  /**
   * \brief Returns the primary icon color for the current theme.
   * \return A CSS-compatible color string (e.g., "#ffffff").
   */
  static QString GetColor();

  /**
   * \brief Returns the accent icon color for the current theme.
   * \return A CSS-compatible color string.
   */
  static QString GetAccentColor();

  /**
   * \brief Returns the color the current theme marks selected items with, as
   *        declared by its "selectionColor" line.
   *
   * A theme may style selections only through item-view rules, which widgets
   * painting their own selection cannot read back; the declared line gives
   * them the same color. Empty when the theme declares none, in which case
   * the palette's highlight color is the one in use.
   */
  static QString GetSelectionColor();

  /**
   * \brief Returns the text color of the current theme's warnings, as its
   *        "font.warning" rule declares it for rich text. Widgets that cannot
   *        use that rule (a plain label does not inherit it) read it here,
   *        as "#rrggbb" whatever notation the rule uses. Empty when the theme
   *        declares none or the declared value is not a valid color.
   * \sa GetWarningColor()
   */
  static QString GetWarningTextColor();

  /**
   * \brief Returns the icon color for errors in the current theme.
   *
   * Pass it to GetIcon(const QByteArray&, const QString&) for an error icon
   * that stands out in either theme.
   *
   * \return A CSS-compatible color string.
   */
  static QString GetErrorColor();

  /**
   * \brief Returns the icon color for warnings in the current theme.
   * \return A CSS-compatible color string.
   * \sa GetErrorColor(), GetWarningTextColor()
   */
  static QString GetWarningColor();

  /**
   * \brief Returns the medium grey the current theme draws subdued lines and
   *        outlines with, as declared by its "midColor" line.
   *
   * Unlike the palette's mid color, it is available for themes that do not
   * declare a palette (see ParsePalette()), whose palette colors follow the
   * operating system rather than the theme. "#a0a0a0" when the theme
   * declares none.
   *
   * \return A CSS-compatible color string.
   */
  static QString GetMidColor();

  /**
   * \brief Returns whether the current theme is dark, judged by its icon color.
   *
   * Code that styles widgets itself can pick colors with this. It also works
   * for themes that do not declare a palette, whose palette() colors do not
   * tell a dark theme apart.
   */
  static bool IsDarkTheme();

  /**
   * \brief Returns the application palette that \p styleSheet declares.
   *
   * "palette.<Role> = #rrggbb" sets a role in all color groups,
   * "palette.<Group>.<Role> = #rrggbb" sets it in one group and takes
   * precedence. Roles and groups are named as in QPalette. Roles that are
   * not declared stay unresolved, so they follow the platform palette when
   * the palette is applied; without any palette lines, no role is resolved.
   * Unknown names are reported as warnings and ignored.
   */
  static QPalette ParsePalette(const QString &styleSheet);

  /**
   * \brief Re-reads the theme colors from the application style sheet.
   *
   * If the colors changed, all icons created by GetIcon() re-render in the
   * new colors on their next repaint, and Changed() is emitted. Call this
   * right after QApplication::setStyleSheet().
   */
  static void Refresh();

Q_SIGNALS:
  /**
   * \brief Emitted by Refresh() when any of the theme colors (icon, accent,
   *        selection, warning, error or mid) has changed.
   */
  void Changed();

private:
  QmitkIconTheme();
  ~QmitkIconTheme() override;
};

#endif
