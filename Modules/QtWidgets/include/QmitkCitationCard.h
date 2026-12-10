/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkCitationCard_h
#define QmitkCitationCard_h

#include <QmitkInfoCard.h>

#include <vector>

/**
 * \ingroup QmitkModule
 * \brief A closable hint that asks to cite a method in publications and to follow MITK's citation guidelines.
 *
 * A card the user closed stays closed for the rest of the application session: for its key, the factories return no
 * card until the application starts again. A link in the card opens through QDesktopServices.
 */
class MITKQTWIDGETS_EXPORT QmitkCitationCard : public QmitkInfoCard
{
  Q_OBJECT

public:
  /** \brief A publication that users of a method are asked to cite. */
  struct Citation
  {
    /** \brief Short form of the reference, like "Isensee et al., 2025". */
    QString Reference;

    /** \brief Where the publication is found, preferably a DOI URL. */
    QString URL;
  };

  /**
   * \brief Asks to cite the given publications in a publication that uses the named method.
   *
   * \param key Identifies the card for the application session, for example the class of a tool.
   * \param name The method's name, plain text.
   * \param citations The publications to cite, numbered in this order.
   * \param parent The parent widget, which owns the card. Without a parent, the caller owns the card.
   * \return The card, or nullptr if the user closed the card of this key before.
   * \throw mitk::Exception if no citation is given.
   */
  static QmitkCitationCard* Create(const QString& key, const QString& name, const std::vector<Citation>& citations,
    QWidget* parent = nullptr);

  /**
   * \brief Asks to cite as the given request says, for requirements that a list of publications cannot express.
   *
   * \param key Identifies the card for the application session, for example the class of a tool.
   * \param request A complete sentence in rich text, like "If you use the tool in a publication, please ...".
   * \param parent The parent widget, which owns the card. Without a parent, the caller owns the card.
   * \return The card, or nullptr if the user closed the card of this key before.
   * \throw mitk::Exception if the request is empty.
   */
  static QmitkCitationCard* CreateWithRequest(const QString& key, const QString& request, QWidget* parent = nullptr);

private:
  QmitkCitationCard(const QString& key, const QString& request, QWidget* parent);
};

#endif
