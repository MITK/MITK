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

#include <algorithm>
#include <optional>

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

  /** Connect when the LongiTrack view opens, if a host is set. */
  inline const std::string AutoConnectKey = "backend.autoConnect";

  /** The decision plate's opacity while Shift is held, in percent; 0 hides it. */
  inline const std::string PlateShiftOpacityKey = "display.plateShiftOpacity";

  inline constexpr int DefaultPort = 8765;
  inline constexpr int DefaultPlateShiftOpacity = 15;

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

  inline double GetPlateShiftOpacity()
  {
    return std::clamp(Get()->GetInt(PlateShiftOpacityKey, DefaultPlateShiftOpacity), 0, 100) / 100.0;
  }

  inline void SetQuality(mitk::LongiTrack::Quality quality)
  {
    Get()->Put(QualityKey, mitk::LongiTrack::ToString(quality));
    Get()->Flush();
  }

  /** \brief The window a timepoint image gets when it joins a case. */
  enum class InitialWindow
  {
    /** The window the image was loaded with: its DICOM window, or MITK's automatic one. */
    AsLoaded,
    /** Width 200 and level 50 HU, -50 to 150 HU: high contrast in soft tissue, where most tracked lesions lie. */
    CTSoftTissueLesion,
    Custom
  };

  inline const std::string InitialWindowKey = "display.initialWindow";
  inline const std::string InitialWindowWidthKey = "display.initialWindowWidth";
  inline const std::string InitialWindowLevelKey = "display.initialWindowLevel";
  inline constexpr double SoftTissueLesionWidth = 200.0;
  inline constexpr double SoftTissueLesionLevel = 50.0;

  inline std::string ToString(InitialWindow window)
  {
    switch (window)
    {
      case InitialWindow::AsLoaded:
        return "as loaded";
      case InitialWindow::Custom:
        return "custom";
      default:
        return "CT soft-tissue lesion";
    }
  }

  /** \brief The stored choice; an unknown value counts as the default. */
  inline InitialWindow GetInitialWindow()
  {
    const auto stored = Get()->Get(InitialWindowKey, ToString(InitialWindow::CTSoftTissueLesion));
    for (const auto window : { InitialWindow::AsLoaded, InitialWindow::CTSoftTissueLesion, InitialWindow::Custom })
    {
      if (ToString(window) == stored)
        return window;
    }

    return InitialWindow::CTSoftTissueLesion;
  }

  struct WindowSetting
  {
    double Width;
    double Level;
  };

  /** \brief The window for a new timepoint, or none to keep the image's own. */
  inline std::optional<WindowSetting> GetNewTimepointWindow()
  {
    switch (GetInitialWindow())
    {
      case InitialWindow::AsLoaded:
        return std::nullopt;
      case InitialWindow::Custom:
        return WindowSetting{ Get()->GetDouble(InitialWindowWidthKey, SoftTissueLesionWidth),
          Get()->GetDouble(InitialWindowLevelKey, SoftTissueLesionLevel) };
      default:
        return WindowSetting{ SoftTissueLesionWidth, SoftTissueLesionLevel };
    }
  }
}

#endif
