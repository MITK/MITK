/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackDisplays.h"

#include <QmitkAbstractMultiWidgetEditor.h>
#include <QmitkMxNMultiWidget.h>

#include <berryIWorkbenchPage.h>
#include <berryUIException.h>

#include <mitkCoreServices.h>
#include <mitkDataStorageEditorInput.h>
#include <mitkExceptionMacro.h>
#include <mitkIDataStorageService.h>

namespace
{
  berry::IEditorReference::Pointer FindReference(berry::IWorkbenchPage* page, const QString& editorId)
  {
    const auto editors = page->FindEditors(berry::IEditorInput::Pointer(), editorId, berry::IWorkbenchPage::MATCH_ID);
    return editors.isEmpty() ? berry::IEditorReference::Pointer() : editors.front();
  }
}

QmitkMxNMultiWidget* QmitkLongiTrackDisplays::Find(berry::IWorkbenchPage* page, const QString& editorId)
{
  const auto reference = FindReference(page, editorId);
  if (reference.IsNull())
    return nullptr;

  // An editor showing its error panel has no multi widget.
  const auto* editor = dynamic_cast<QmitkAbstractMultiWidgetEditor*>(reference->GetEditor(false).GetPointer());
  return nullptr != editor ? dynamic_cast<QmitkMxNMultiWidget*>(editor->GetMultiWidget()) : nullptr;
}

QmitkMxNMultiWidget* QmitkLongiTrackDisplays::Show(berry::IWorkbenchPage* page, const QString& editorId)
{
  mitk::CoreServicePointer<mitk::IDataStorageService> storageService(mitk::CoreServices::GetDataStorageService());
  if (!storageService)
    mitkThrow() << "No data storage service is available.";

  berry::IEditorInput::Pointer input(new mitk::DataStorageEditorInput(storageService->GetActiveDataStorageReference()));

  try
  {
    // MATCH_ID: the data storage alone would also match the other MxN editors.
    // Without activation, an open editor is only brought to the front.
    if (page->OpenEditor(input, editorId, false, berry::IWorkbenchPage::MATCH_ID).IsNull())
      mitkThrow() << "The editor could not be opened; see the log.";
  }
  catch (const berry::PartInitException& e)
  {
    mitkThrow() << e.what();
  }

  return Find(page, editorId);
}

bool QmitkLongiTrackDisplays::IsShown(berry::IWorkbenchPage* page, const QString& editorId)
{
  const auto reference = FindReference(page, editorId);
  const auto part = reference.IsNotNull() ? reference->GetPart(false) : berry::IWorkbenchPart::Pointer();
  return part.IsNotNull() && page->IsPartVisible(part);
}
