/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackScanFile_h
#define mitkLongiTrackScanFile_h

#include <mitkBaseGeometry.h>
#include <mitkFileSystem.h>
#include <mitkImage.h>

#include <MitkLongiTrackExports.h>

#include <array>

namespace mitk::LongiTrack
{
  /** \brief A continuous voxel index into a scan file, in the backend's (z,y,x) order. */
  using ScanIndex = std::array<double, 3>;

  /** \brief The (z,y,x) extent of a scan file's voxel grid. */
  using ScanShape = std::array<unsigned int, 3>;

  /** \brief A voxel box of a scan file as half-open [begin, end) ranges, in (z,y,x) order. */
  using ScanBounds = std::array<std::array<long long, 2>, 3>;

  /** \brief The file format timepoints are handed to the backend in.
   *
   * NIfTI is the format the backend is known to read. It stores the geometry
   * in single precision; every conversion therefore goes through the geometry
   * read back from the file, never through the image's own.
   */
  inline constexpr const char* ScanFileExtension = ".nii.gz";

  /** \brief A timepoint image written to a file for the backend.
   *
   * The backend addresses scans by file and reads them as voxel arrays, so a
   * point is a voxel index into the file, not into the image it came from.
   * The conversions here use the geometry of the file as MITK reads it back,
   * so rounding by the file format cannot shift points unnoticed.
   *
   * The file is removed when the object is destroyed.
   */
  class MITKLONGITRACK_EXPORT ScanFile
  {
  public:
    /** \brief Writes a 3D image with one time step into the directory.
     *  \throw mitk::LongiTrack::Exception if the image is not 3D with one time step.
     *  \throw mitk::Exception if writing or reading back fails. */
    ScanFile(const Image* image, const fs::path& directory);
    ~ScanFile();

    ScanFile(const ScanFile&) = delete;
    ScanFile& operator=(const ScanFile&) = delete;

    const fs::path& GetPath() const;

    /** \brief The geometry the file holds, as read back by MITK. */
    const BaseGeometry* GetGeometry() const;

    ScanShape GetShape() const;

    ScanIndex WorldToIndex(const Point3D& world) const;
    Point3D IndexToWorld(const ScanIndex& index) const;

    /** \brief Ensures that voxel indices of this file address the same voxels in the given geometry.
     *
     * Masks are copied in index space, so both must be the same voxel grid:
     * the same extent, the same axes and spacing to the file's single
     * precision, and origins within a hundredth of a voxel.
     *
     * \throw mitk::LongiTrack::GridMismatchException if they do not.
     */
    void CheckGrid(const BaseGeometry& geometry) const;

  private:
    fs::path m_Path;
    BaseGeometry::Pointer m_Geometry;
    ScanShape m_Shape;
  };
}

#endif
