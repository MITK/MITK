/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMapPropertyDelegate_h
#define QmitkMapPropertyDelegate_h

#include <QStyledItemDelegate>

// MITK
#include <MitkMatchPointRegistrationUIExports.h>

/**
 * \class QmitkMapPropertyDelegate
 * \brief Item delegate for the value column of MatchPoint algorithm parameters
 *        (QmitkMAPAlgorithmModel), which edits floating-point values without loss.
 *
 * A double or float value is edited as text in the locale of the editor, also in scientific
 * notation, and shown with the shortest text that reads back as the same value. Confirming
 * the editor without a change leaves the value unchanged. Text that does not parse in that
 * locale is not written. Values of all other types use the editors of QStyledItemDelegate.
 *
 * \sa QmitkMAPAlgorithmModel, QmitkAlgorithmSettingsConfig
 */
class MITKMATCHPOINTREGISTRATIONUI_EXPORT QmitkMapPropertyDelegate /** \cond */ : public QStyledItemDelegate /** \endcond */
{
  Q_OBJECT

public:
  explicit QmitkMapPropertyDelegate(QObject* parent = nullptr);

  QString displayText(const QVariant& value, const QLocale& locale) const override;
  QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  void setEditorData(QWidget* editor, const QModelIndex& index) const override;
  void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override;
};

#endif
