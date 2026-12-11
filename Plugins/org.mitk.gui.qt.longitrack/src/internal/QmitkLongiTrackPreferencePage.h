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

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/** \brief The LongiTrack settings: where the backend runs, how to authenticate, which model and default quality to use,
 *  whether to connect on opening, the window of new timepoints, and the decision plate. */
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

  /** \brief Creates a key with the client's tooling and puts its private key file into the key field. */
  void OnCreateKey();

  /** \brief Asks for the name of a new key; empty if the user cancels. */
  QString AskKeyName() const;

  /** \brief Puts the public key next to the key file on the clipboard, if it is an Ed25519 key. */
  void OnCopyPublicKey();

  void OnShowKeyFolder() const;

  /** \brief Enables the hand-over buttons for the files the key field names. */
  void RefreshKeyButtons();

  void ShowResult(const QString& text);

  void OnInitialWindowSelected();

  /** \brief Connects with the settings on the page, without saving them, and ends the session again. */
  void OnTestConnection();

  /** \brief Compares the installed client with the versions this build uses, and offers an update. */
  void OnCheckForUpdates();

  void OnUninstall();

  /** \brief Enables what needs the client, and says whether it is installed. */
  void RefreshState();

  QWidget* m_Control = nullptr;
  QLineEdit* m_Host = nullptr;
  QSpinBox* m_Port = nullptr;
  QLineEdit* m_KeyFile = nullptr;
  QPushButton* m_CreateKeyButton = nullptr;
  QPushButton* m_CopyPublicKeyButton = nullptr;
  QPushButton* m_ShowKeyFolderButton = nullptr;
  QLineEdit* m_ModelLocation = nullptr;
  QComboBox* m_Quality = nullptr;
  QCheckBox* m_AutoConnect = nullptr;
  QPushButton* m_TestButton = nullptr;
  QLabel* m_TestResult = nullptr;
  QPushButton* m_CheckForUpdatesButton = nullptr;
  QPushButton* m_UninstallButton = nullptr;
  QLabel* m_StatusLabel = nullptr;
  QSpinBox* m_PlateGhostOpacity = nullptr;
  QFormLayout* m_WindowForm = nullptr;
  QComboBox* m_InitialWindow = nullptr;
  QDoubleSpinBox* m_WindowWidth = nullptr;
  QDoubleSpinBox* m_WindowLevel = nullptr;
};

#endif
