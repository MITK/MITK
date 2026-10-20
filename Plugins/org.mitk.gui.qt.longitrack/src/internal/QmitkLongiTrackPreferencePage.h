/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackPreferencePage_h
#define QmitkLongiTrackPreferencePage_h

#include <berryIQtPreferencePage.h>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/** \brief The LongiTrack backend settings: where the backend runs, how to authenticate, which model and quality to use. */
class QmitkLongiTrackPreferencePage : public QObject, public berry::IQtPreferencePage
{
  Q_OBJECT
  Q_INTERFACES(berry::IPreferencePage)

public:
  QmitkLongiTrackPreferencePage();
  ~QmitkLongiTrackPreferencePage() override;

  void Init(berry::IWorkbench::Pointer workbench) override;
  void CreateQtControl(QWidget* parent) override;
  QWidget* GetQtControl() const override;
  bool PerformOk() override;
  void PerformCancel() override;
  void Update() override;

private:
  void OnBrowseKeyFile();

  QWidget* m_Control = nullptr;
  QLineEdit* m_Host = nullptr;
  QSpinBox* m_Port = nullptr;
  QLineEdit* m_KeyFile = nullptr;
  QLineEdit* m_ModelLocation = nullptr;
  QComboBox* m_Quality = nullptr;
  QPushButton* m_TestButton = nullptr;
};

#endif
