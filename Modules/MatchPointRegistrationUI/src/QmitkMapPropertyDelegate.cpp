/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMapPropertyDelegate.h>

#include <QDoubleValidator>
#include <QLineEdit>
#include <QLocale>

namespace
{
  bool IsFloatingPoint(const QVariant& value)
  {
    return QMetaType::Double == value.typeId() || QMetaType::Float == value.typeId();
  }

  /** Neither writes nor reads group separators, so that no text is read as another number. */
  QLocale GetNumberLocale(QLocale locale)
  {
    locale.setNumberOptions(locale.numberOptions() | QLocale::OmitGroupSeparator | QLocale::RejectGroupSeparator);
    return locale;
  }

  /** The shortest text that the locale reads back as the same value. */
  QString ToText(const QVariant& value, const QLocale& locale)
  {
    if (QMetaType::Float == value.typeId())
    {
      // QLocale::toString(float) prints the float as double, 0.1f as 0.10000000149011612.
      const float number = value.toFloat();
      QString text;

      for (int precision = 1; precision <= 9; ++precision)
      {
        text = locale.toString(static_cast<double>(number), 'g', precision);

        if (locale.toFloat(text) == number)
          break;
      }

      return text;
    }

    return locale.toString(value.toDouble(), 'g', QLocale::FloatingPointShortest);
  }
}

QmitkMapPropertyDelegate::QmitkMapPropertyDelegate(QObject* parent)
  : QStyledItemDelegate(parent)
{
}

QString QmitkMapPropertyDelegate::displayText(const QVariant& value, const QLocale& locale) const
{
  if (IsFloatingPoint(value))
    return ToText(value, GetNumberLocale(locale));

  return QStyledItemDelegate::displayText(value, locale);
}

QWidget* QmitkMapPropertyDelegate::createEditor(QWidget* parent,
                                                const QStyleOptionViewItem& option,
                                                const QModelIndex& index) const
{
  if (!IsFloatingPoint(index.data(Qt::EditRole)))
    return QStyledItemDelegate::createEditor(parent, option, index);

  auto* editor = new QLineEdit(parent);
  editor->setFrame(false);

  auto* validator = new QDoubleValidator(editor);
  validator->setNotation(QDoubleValidator::ScientificNotation);
  // A validator reads numbers in the default locale, not in the one of its editor.
  validator->setLocale(GetNumberLocale(editor->locale()));
  editor->setValidator(validator);

  return editor;
}

void QmitkMapPropertyDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const
{
  const auto value = index.data(Qt::EditRole);
  auto* lineEdit = qobject_cast<QLineEdit*>(editor);

  if (nullptr == lineEdit || !IsFloatingPoint(value))
  {
    QStyledItemDelegate::setEditorData(editor, index);
    return;
  }

  lineEdit->setText(ToText(value, GetNumberLocale(lineEdit->locale())));
}

void QmitkMapPropertyDelegate::setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const
{
  const auto value = index.data(Qt::EditRole);
  const auto* lineEdit = qobject_cast<const QLineEdit*>(editor);

  if (nullptr == lineEdit || !IsFloatingPoint(value))
  {
    QStyledItemDelegate::setModelData(editor, model, index);
    return;
  }

  const auto locale = GetNumberLocale(lineEdit->locale());
  bool ok = false;

  if (QMetaType::Float == value.typeId())
  {
    const auto number = locale.toFloat(lineEdit->text(), &ok);

    if (ok)
      model->setData(index, QVariant(number), Qt::EditRole);
  }
  else
  {
    const auto number = locale.toDouble(lineEdit->text(), &ok);

    if (ok)
      model->setData(index, QVariant(number), Qt::EditRole);
  }
}
