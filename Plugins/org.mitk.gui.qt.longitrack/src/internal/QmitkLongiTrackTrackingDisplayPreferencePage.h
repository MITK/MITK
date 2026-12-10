/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackTrackingDisplayPreferencePage_h
#define QmitkLongiTrackTrackingDisplayPreferencePage_h

#include <berryIExecutableExtension.h>
#include <berryIQtPreferencePage.h>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;

/** \brief The tracking display settings: what the cells of each column show and whether confirmed points show under
 *  masks, above the viewer settings of the tracking editor.
 *
 * The viewer settings are a page of their own, declared as the "viewerPage"
 * child of this page's element in plugin.xml and embedded here, so that the
 * tracking display has one page.
 */
class QmitkLongiTrackTrackingDisplayPreferencePage : public QObject,
                                                     public berry::IQtPreferencePage,
                                                     public berry::IExecutableExtension
{
  Q_OBJECT
  Q_INTERFACES(berry::IPreferencePage berry::IExecutableExtension)

public:
  QmitkLongiTrackTrackingDisplayPreferencePage();
  ~QmitkLongiTrackTrackingDisplayPreferencePage() override;

  /** Creates the embedded viewer page. Never throws: the preferences dialog has no error handling for page creation;
   *  a failure shows on the page instead. */
  void SetInitializationData(const berry::IConfigurationElement::Pointer& config, const QString& propertyName,
    const berry::Object::Pointer& data) override;

  void Init(berry::IWorkbench::Pointer workbench) override;
  void CreateQtControl(QWidget* parent) override;
  QWidget* GetQtControl() const override;
  bool PerformOk() override;
  void PerformCancel() override;
  void Update() override;

private:
  /** Names the lower cells' choices after the primary plane: the planes themselves if it is chosen, relative
   *  names with an explanation if it is automatic. */
  void UpdateCellChoices();

  /** Shows, for an automatic primary plane, what the lower cells show for each plane a scan can be stored in. */
  void UpdateAutomaticNote();

  QWidget* m_Control = nullptr;
  QComboBox* m_PrimaryPlane = nullptr;
  QComboBox* m_FirstSubCell = nullptr;
  QComboBox* m_SecondSubCell = nullptr;
  QLabel* m_AutomaticNote = nullptr;
  QFormLayout* m_CellsForm = nullptr;
  QCheckBox* m_VolumeRendering = nullptr;
  QCheckBox* m_ShowPointsUnderMasks = nullptr;

  berry::IPreferencePage::Pointer m_ViewerPage;
  QString m_ViewerPageError;
};

#endif
