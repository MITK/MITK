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
   * NRRD keeps the geometry in double precision, so the file's voxel grid is
   * the image's own and conversions can use the image's geometry.
   */
  inline constexpr const char* ScanFileExtension = ".nrrd";

  /** \brief A timepoint image written to a file for the backend.
   *
   * The backend addresses scans by file and reads them as voxel arrays, so a
   * point is a voxel index into the file, not into the image it came from.
   * The conversions here use the image's geometry as it was written to the
   * file.
   *
   * The file holds pixels and geometry only, without any metadata, so no
   * DICOM tags leave the machine with it.
   *
   * The file is removed when the object is destroyed.
   */
  class MITKLONGITRACK_EXPORT ScanFile
  {
  public:
    /** \brief Writes a 3D image with one time step into the directory.
     *  \throw mitk::LongiTrack::Exception if the image is not 3D with one time step.
     *  \throw mitk::Exception if writing fails. */
    ScanFile(const Image* image, const fs::path& directory);
    ~ScanFile();

    ScanFile(const ScanFile&) = delete;
    ScanFile& operator=(const ScanFile&) = delete;

    const fs::path& GetPath() const;

    /** \brief The geometry of the file's voxel grid. */
    const BaseGeometry* GetGeometry() const;

    ScanShape GetShape() const;

    ScanIndex WorldToIndex(const Point3D& world) const;
    Point3D IndexToWorld(const ScanIndex& index) const;

    /** \brief Ensures that voxel indices of this file address the same voxels in the given geometry.
     *
     * Masks are copied in index space, so both must be the same voxel grid,
     * equal within the tolerances of MITK's geometry node predicates.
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
