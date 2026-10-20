/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackPreferences_h
#define QmitkLongiTrackPreferences_h

#include <mitkCoreServices.h>
#include <mitkIPreferences.h>
#include <mitkIPreferencesService.h>

#include <mitkLongiTrackQuality.h>

/** \brief The LongiTrack preferences.
 *
 * They live in the view's node, never among the root keys of an editor's
 * node: the editor's display preference page resets those. The private key
 * itself is never stored, only the path of its file.
 */
namespace QmitkLongiTrackPreferences
{
  inline const std::string HostKey = "backend.host";
  inline const std::string PortKey = "backend.port";
  inline const std::string PrivateKeyFileKey = "backend.privateKeyFile";
  inline const std::string ModelLocationKey = "backend.modelLocation";
  inline const std::string QualityKey = "quality";

  inline constexpr int DefaultPort = 8765;

  inline mitk::IPreferences* Get()
  {
    return mitk::CoreServices::GetPreferencesService()->GetSystemPreferences()->Node("org.mitk.views.longitrack");
  }

  inline mitk::LongiTrack::Quality GetQuality()
  {
    try
    {
      return mitk::LongiTrack::QualityFromString(Get()->Get(QualityKey, mitk::LongiTrack::ToString(mitk::LongiTrack::Quality::Balanced)));
    }
    catch (const mitk::Exception&)
    {
      return mitk::LongiTrack::Quality::Balanced;
    }
  }

  inline void SetQuality(mitk::LongiTrack::Quality quality)
  {
    Get()->Put(QualityKey, mitk::LongiTrack::ToString(quality));
    Get()->Flush();
  }
}

#endif
