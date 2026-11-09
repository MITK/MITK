/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMatchPointBrowser_h
#define QmitkMatchPointBrowser_h

#include <QmitkAbstractView.h>

#include <berryISelectionListener.h>

//QT
#include <QSortFilterProxyModel>

// MatchPoint
#include <mapDeploymentDLLHandle.h>
#include <mapRegistrationAlgorithmBase.h>
#include <mapMetaPropertyAlgorithmInterface.h>

#include <QmitkMAPAlgorithmModel.h>
#include <QmitkAlgorithmListModel.h>
#include "mitkAlgorithmInfoSelectionProvider.h"
#include <mitkMAPAlgorithmCatalog.h>
#include <memory>

namespace Ui
{
  class MatchPointBrowserControls;
}

/*!
\brief MatchPoint

\warning  This class is not yet documented. Use "git blame" and ask the author to provide basic documentation.

\ingroup ${plugin_target}_internal
*/
class QmitkMatchPointBrowser : public QmitkAbstractView
{
    // this is needed for all Qt objects that should have a Qt meta-object
    // (everything that derives from QObject and wants to have signal/slots)
    Q_OBJECT

public:

    static const std::string VIEW_ID;

    /**
    * Creates smartpointer typedefs
    */
    berryObjectMacro(QmitkMatchPointBrowser);

        QmitkMatchPointBrowser();
    ~QmitkMatchPointBrowser() override;

    /**
    * \brief Rescans the algorithm catalogue and shows its algorithms; the framework also calls
    *        this once when the view is created, which fills the list.
    * \param prefs not used; MAPAlgorithmCatalog::Scan() reads the preferences itself.
    */
    void OnPreferencesChanged(const mitk::IPreferences* prefs) override;

    protected slots:

    /**
    * @brief Connect all GUI elements to its corresponding slots
    */
    virtual void CreateConnections();

    /** \brief Called when the user clicks the GUI button. */

    void OnSearchFolderButtonPushed();

    void OnAlgoListSelectionChanged(const QModelIndex&);

    void OnSearchChanged(const QString&);

protected:
    void CreateQtPartControl(QWidget* parent) override;
    void SetFocus() override;

    std::unique_ptr<Ui::MatchPointBrowserControls> m_Controls;

    //! [Qt Selection Provider]
    /** @brief this pointer holds the selection provider*/
    mitk::AlgorithmInfoSelectionProvider::Pointer m_SelectionProvider;
    //! [Qt Selection Provider]

private:
    void SetSelectionProvider() override;

    QWidget* m_Parent;

    mitk::MAPAlgorithmCatalog::DLLInfoListType m_DLLInfoList;

    QmitkAlgorithmListModel* m_algModel;
    QSortFilterProxyModel* m_filterProxy;

    ::map::deployment::DLLHandle::Pointer m_LoadedDLLHandle;
    ::map::algorithm::RegistrationAlgorithmBase::Pointer m_LoadedAlgorithm;
};

#endif
