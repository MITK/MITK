/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackScanFile.h>

#include <mitkLongiTrackExceptions.h>

#include <mitkIOUtil.h>
#include <mitkNodePredicateGeometry.h>

mitk::LongiTrack::ScanFile::ScanFile(const Image* image, const fs::path& directory)
{
  if (nullptr == image)
    mitkThrowException(Exception) << "Cannot write a scan file without an image.";

  if (3 != image->GetDimension() || 1 != image->GetTimeSteps())
    mitkThrowException(Exception) << "A scan file needs a 3D image with one time step.";

  m_Path = IOUtil::CreateTemporaryFile(std::string("XXXXXX") + ScanFileExtension, directory.string());
  IOUtil::Save(image, m_Path.string());

  const auto readBack = IOUtil::Load<Image>(m_Path.string());
  m_Geometry = readBack->GetGeometry()->Clone();
  m_Shape = { readBack->GetDimension(2), readBack->GetDimension(1), readBack->GetDimension(0) };
}

mitk::LongiTrack::ScanFile::~ScanFile()
{
  std::error_code error;
  fs::remove(m_Path, error);
}

const fs::path& mitk::LongiTrack::ScanFile::GetPath() const
{
  return m_Path;
}

const mitk::BaseGeometry* mitk::LongiTrack::ScanFile::GetGeometry() const
{
  return m_Geometry;
}

mitk::LongiTrack::ScanShape mitk::LongiTrack::ScanFile::GetShape() const
{
  return m_Shape;
}

mitk::LongiTrack::ScanIndex mitk::LongiTrack::ScanFile::WorldToIndex(const Point3D& world) const
{
  Point3D index;
  m_Geometry->WorldToIndex(world, index);
  return { index[2], index[1], index[0] };
}

mitk::Point3D mitk::LongiTrack::ScanFile::IndexToWorld(const ScanIndex& index) const
{
  Point3D mitkIndex;
  mitkIndex[0] = index[2];
  mitkIndex[1] = index[1];
  mitkIndex[2] = index[0];

  Point3D world;
  m_Geometry->IndexToWorld(mitkIndex, world);
  return world;
}

void mitk::LongiTrack::ScanFile::CheckGrid(const BaseGeometry& geometry) const
{
  // Not Equal(): it holds the axis vectors, which grow with the image, to the
  // direction tolerance, so the file format's single precision fails it for
  // real image sizes. Sub-geometries of each other share one voxel grid.
  const auto coordinateEps = NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION;
  const auto directionEps = NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_DIRECTION_PRECISION;

  if (!IsSubGeometry(*m_Geometry, geometry, coordinateEps, directionEps) || !IsSubGeometry(geometry, *m_Geometry, coordinateEps, directionEps))
  {
    mitkThrowException(GridMismatchException) << "The voxel grid of the scan file " << m_Path.string()
      << " differs from the segmentation's, so its masks cannot be transferred.";
  }
}
