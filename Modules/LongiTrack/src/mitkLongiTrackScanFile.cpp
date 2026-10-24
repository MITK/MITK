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

#include <cmath>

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
  // Not MITK's geometry predicates: Equal() and IsSubGeometry() allow 1e-4
  // of a voxel, finer than the single precision the file keeps the geometry
  // in. A table position of 1500 mm is rounded by 5e-5 mm there, already
  // 1.3e-4 of a 0.4 mm slice. Another scan or a resampled one is off by far
  // more than the tolerances below.
  constexpr double AxisTolerance = 1e-5;
  constexpr double OriginTolerance = 0.01;

  bool same = true;

  for (unsigned int d = 0; d < 3; ++d)
    same = same && std::lround(m_Geometry->GetExtent(d)) == std::lround(geometry.GetExtent(d));

  // Each axis vector to single precision, relative to its length, the spacing.
  const auto& fileMatrix = m_Geometry->GetIndexToWorldTransform()->GetMatrix();
  const auto& matrix = geometry.GetIndexToWorldTransform()->GetMatrix();
  const auto spacing = geometry.GetSpacing();

  for (unsigned int row = 0; row < 3; ++row)
  {
    for (unsigned int column = 0; column < 3; ++column)
      same = same && std::abs(fileMatrix(row, column) - matrix(row, column)) <= AxisTolerance * spacing[column];
  }

  Vector3D originOffset;
  m_Geometry->WorldToIndex(geometry.GetOrigin() - m_Geometry->GetOrigin(), originOffset);

  for (unsigned int d = 0; d < 3; ++d)
    same = same && std::abs(originOffset[d]) <= OriginTolerance;

  if (!same)
  {
    mitkThrowException(GridMismatchException) << "The voxel grid of the scan file " << m_Path.string()
      << " differs from the segmentation's, so its masks cannot be transferred.";
  }
}
