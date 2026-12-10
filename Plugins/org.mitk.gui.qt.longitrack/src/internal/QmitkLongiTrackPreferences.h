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

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackQuality.h>
#include <mitkLongiTrackWorkerBackend.h>

#include <QString>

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

  /** The default quality, which the active case starts from when it is created; see GetDefaultQuality(). */
  inline const std::string QualityKey = "quality";

  /** Connect when the LongiTrack view opens, if a host is set. */
  inline const std::string AutoConnectKey = "backend.autoConnect";

  /** The decision plate's opacity as a ghost, while Shift is held or the point is dragged, in percent; 0 hides it. */
  inline const std::string PlateGhostOpacityKey = "display.plateGhostOpacity";

  inline constexpr int DefaultPort = 8765;
  inline constexpr int DefaultPlateGhostOpacity = 20;

  inline mitk::IPreferences* Get()
  {
    return mitk::CoreServices::GetPreferencesService()->GetSystemPreferences()->Node("org.mitk.views.longitrack");
  }

  inline mitk::LongiTrack::ConnectionSettings GetConnectionSettings()
  {
    const auto* preferences = Get();

    // Stored as UTF-8.
    const auto keyFile = QString::fromStdString(preferences->Get(PrivateKeyFileKey, ""));
    return { preferences->Get(HostKey, ""), preferences->GetInt(PortKey, DefaultPort), fs::path(keyFile.toStdU16String()) };
  }

  /** \brief Empty means the backend's default. */
  inline std::string GetModelLocation()
  {
    return Get()->Get(ModelLocationKey, "");
  }

  /** \brief LongiTrack connects on its own, when the view opens and after the backend settings changed. */
  inline bool ConnectsOnItsOwn()
  {
    return Get()->GetBool(AutoConnectKey, true) && !Get()->Get(HostKey, "").empty();
  }

  /** \brief The quality the active case starts from when it is created; an unknown value counts as Balanced. The
   *  quality of later backend calls is the active case's, see QmitkLongiTrackActiveCase::GetQuality(). */
  inline mitk::LongiTrack::Quality GetDefaultQuality()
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

  inline double GetPlateGhostOpacity()
  {
    return std::clamp(Get()->GetInt(PlateGhostOpacityKey, DefaultPlateGhostOpacity), 0, 100) / 100.0;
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

  /** \brief The plane of the tracking columns' primary cell. */
  enum class PrimaryPlane
  {
    /** The plane of the case's first image as it is stored, see mitk::LongiTrack::GetSliceView(). */
    Automatic,
    Axial,
    Sagittal,
    Coronal
  };

  /** \brief What a lower cell of a tracking column shows, relative to the primary plane.
   *
   * The other planes are the two other than the primary one, in the order
   * axial, sagittal, coronal (mitk::LongiTrack::GetOtherPlanes()). Relative
   * choices keep their meaning when the primary plane changes, also with an
   * automatic one.
   */
  enum class SubCell
  {
    FirstOtherPlane,
    SecondOtherPlane,
    ThreeD
  };

  inline const std::string PrimaryPlaneKey = "display.primaryPlane";
  inline const std::string FirstSubCellKey = "display.firstSubCell";
  inline const std::string SecondSubCellKey = "display.secondSubCell";

  /** Off by default: a large image makes every crosshair move cost a full ray cast per 3D cell. */
  inline const std::string VolumeRenderingKey = "display.volumeRendering";

  /** Off by default: a current mask shows the lesion, so a confirmed point under it is hidden. */
  inline const std::string ShowPointsUnderMasksKey = "display.showPointsUnderMasks";

  inline bool ShowsPointsUnderMasks()
  {
    return Get()->GetBool(ShowPointsUnderMasksKey, false);
  }

  inline std::string ToString(PrimaryPlane plane)
  {
    switch (plane)
    {
      case PrimaryPlane::Axial:
        return "axial";
      case PrimaryPlane::Sagittal:
        return "sagittal";
      case PrimaryPlane::Coronal:
        return "coronal";
      default:
        return "automatic";
    }
  }

  inline std::string ToString(SubCell cell)
  {
    switch (cell)
    {
      case SubCell::FirstOtherPlane:
        return "first other plane";
      case SubCell::SecondOtherPlane:
        return "second other plane";
      default:
        return "3d";
    }
  }

  /** \brief The stored choice; an unknown value counts as the default. */
  inline PrimaryPlane GetPrimaryPlane()
  {
    const auto stored = Get()->Get(PrimaryPlaneKey, ToString(PrimaryPlane::Automatic));
    for (const auto plane : { PrimaryPlane::Axial, PrimaryPlane::Sagittal, PrimaryPlane::Coronal })
    {
      if (ToString(plane) == stored)
        return plane;
    }

    return PrimaryPlane::Automatic;
  }

  /** \brief The default of a lower cell's key: the first other plane on the left, the second on the right. */
  inline SubCell GetDefaultSubCell(const std::string& key)
  {
    return SecondSubCellKey == key ? SubCell::SecondOtherPlane : SubCell::FirstOtherPlane;
  }

  /** \brief The stored choice for a lower cell's key; an unknown value counts as the default. */
  inline SubCell GetSubCell(const std::string& key)
  {
    const auto stored = Get()->Get(key, ToString(GetDefaultSubCell(key)));
    for (const auto cell : { SubCell::FirstOtherPlane, SubCell::SecondOtherPlane, SubCell::ThreeD })
    {
      if (ToString(cell) == stored)
        return cell;
    }

    return GetDefaultSubCell(key);
  }

  /** \brief The view of an explicitly chosen primary plane; none for Automatic. */
  inline std::optional<mitk::LongiTrack::CellView> GetView(PrimaryPlane plane)
  {
    using mitk::LongiTrack::CellView;

    switch (plane)
    {
      case PrimaryPlane::Axial:
        return CellView::Axial;
      case PrimaryPlane::Sagittal:
        return CellView::Sagittal;
      case PrimaryPlane::Coronal:
        return CellView::Coronal;
      default:
        return std::nullopt;
    }
  }

  /** \brief What a lower cell shows under the given primary plane. */
  inline mitk::LongiTrack::CellView GetView(SubCell cell, mitk::LongiTrack::CellView primary)
  {
    if (SubCell::ThreeD == cell)
      return mitk::LongiTrack::CellView::ThreeD;

    const auto others = mitk::LongiTrack::GetOtherPlanes(primary);
    return SubCell::FirstOtherPlane == cell ? others[0] : others[1];
  }

  /** \brief What the tracking columns show for the case, or for none. */
  inline mitk::LongiTrack::TrackingArrangement GetTrackingArrangement(const mitk::LongiTrack::Case* aCase)
  {
    mitk::LongiTrack::TrackingArrangement arrangement;

    const auto chosen = GetView(GetPrimaryPlane());
    if (chosen.has_value())
      arrangement.Primary = *chosen;
    else if (nullptr != aCase)
      arrangement.Primary = mitk::LongiTrack::GetSliceView(*aCase->GetImage(0)->GetGeometry());

    arrangement.FirstSub = GetView(GetSubCell(FirstSubCellKey), arrangement.Primary);
    arrangement.SecondSub = GetView(GetSubCell(SecondSubCellKey), arrangement.Primary);
    arrangement.VolumeRendering = Get()->GetBool(VolumeRenderingKey, false);
    return arrangement;
  }

  /** \brief The window the choice sets for a new timepoint, or none to keep the image's own. */
  inline std::optional<WindowSetting> GetWindow(InitialWindow window)
  {
    switch (window)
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
