/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackScanFile.h>

#include <mitkLongiTrackExceptions.h>

#include "mitkLongiTrackErrorMessage.h"

#include <mitkIOUtil.h>
#include <mitkImageReadAccessor.h>
#include <mitkItkImageIO.h>
#include <mitkNodePredicateGeometry.h>

#include <itkNrrdImageIO.h>

#include <clocale>
#include <string>

#ifdef __APPLE__
#include <xlocale.h>
#endif

namespace
{
  // Not mitk::LocaleSwitch: that switches the whole process, and scan files
  // are written next to threads that read and write other files under
  // switches of their own. Two overlapping process-wide switches can
  // restore the user's locale in the middle of the other's header.
  class ThreadCLocale
  {
  public:
    ThreadCLocale();
    ~ThreadCLocale();

    ThreadCLocale(const ThreadCLocale&) = delete;
    ThreadCLocale& operator=(const ThreadCLocale&) = delete;

  private:
#ifdef _WIN32
    int m_PreviousMode;
    std::string m_PreviousLocale;
#else
    locale_t m_Locale;
    locale_t m_Previous;
#endif
  };

#ifdef _WIN32
  ThreadCLocale::ThreadCLocale()
    : m_PreviousMode(_configthreadlocale(_ENABLE_PER_THREAD_LOCALE))
  {
    if (-1 == m_PreviousMode)
      mitkThrowException(mitk::Exception) << "The thread cannot get a locale of its own.";

    // With per-thread locales on, setlocale() changes this thread only.
    m_PreviousLocale = setlocale(LC_ALL, nullptr);
    setlocale(LC_ALL, "C");
  }

  ThreadCLocale::~ThreadCLocale()
  {
    setlocale(LC_ALL, m_PreviousLocale.c_str());
    _configthreadlocale(m_PreviousMode);
  }
#else
  ThreadCLocale::ThreadCLocale()
    : m_Locale(newlocale(LC_ALL_MASK, "C", static_cast<locale_t>(0)))
  {
    if (static_cast<locale_t>(0) == m_Locale)
      mitkThrowException(mitk::Exception) << "The C locale cannot be created.";

    m_Previous = uselocale(m_Locale);
  }

  ThreadCLocale::~ThreadCLocale()
  {
    uselocale(m_Previous);
    freelocale(m_Locale);
  }
#endif
}

mitk::LongiTrack::ScanFile::ScanFile(const Image* image, const fs::path& directory)
{
  if (nullptr == image)
    mitkThrowException(Exception) << "Cannot write a scan file without an image.";

  if (3 != image->GetDimension() || 1 != image->GetTimeSteps())
    mitkThrowException(Exception) << "A scan file needs a 3D image with one time step.";

  m_Path = IOUtil::CreateTemporaryFile(std::string("XXXXXX") + ScanFileExtension, directory.string());

  // Not IOUtil::Save: it writes every persistent property into the header,
  // DICOM tags among them, and this file leaves the machine.
  auto io = itk::NrrdImageIO::New();
  ItkImageIO::PrepareImageIOToWriteImage(io, image);
  io->SetMetaDataDictionary(itk::MetaDataDictionary());
  io->UseCompressionOn();
  io->SetCompressionLevel(2);
  io->SetFileName(m_Path.string());

  m_Geometry = image->GetGeometry()->Clone();
  m_Shape = { image->GetDimension(2), image->GetDimension(1), image->GetDimension(0) };

  try
  {
    ImageReadAccessor accessor(image);
    ThreadCLocale cLocale;
    io->Write(accessor.GetData());
  }
  catch (const std::exception& e)
  {
    std::error_code error;
    fs::remove(m_Path, error);
    mitkThrowException(mitk::Exception) << "The scan file " << m_Path.string() << " could not be written: " << ToMessage(e);
  }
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
  if (!mitk::Equal(*m_Geometry, geometry, NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_COORDINATE_PRECISION,
        NODE_PREDICATE_GEOMETRY_DEFAULT_CHECK_DIRECTION_PRECISION, true))
  {
    mitkThrowException(GridMismatchException) << "The voxel grid of the scan file " << m_Path.string()
      << " differs from the segmentation's, so its masks cannot be transferred.";
  }
}
