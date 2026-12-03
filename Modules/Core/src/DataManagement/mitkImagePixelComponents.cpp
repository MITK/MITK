/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkImagePixelComponents.h>

#include <mitkExceptionMacro.h>
#include <mitkImageReadAccessor.h>

#include <cstring>

namespace
{
  template <typename TComponent>
  std::vector<double> ConvertComponents(const char* pixel, const mitk::PixelType& pixelType)
  {
    // The component type of an image that was read from a file comes from the file reader.
    if (pixelType.GetBitsPerComponent() != 8 * sizeof(TComponent))
    {
      mitkThrow() << "Components of type " << pixelType.GetComponentTypeAsString() << " are expected to have "
                  << 8 * sizeof(TComponent) << " bits, not " << pixelType.GetBitsPerComponent() << '.';
    }

    std::vector<double> components(pixelType.GetNumberOfComponents());

    for (std::size_t i = 0; i < components.size(); ++i)
    {
      TComponent component;
      std::memcpy(&component, pixel + i * sizeof(TComponent), sizeof(TComponent));
      components[i] = static_cast<double>(component);
    }

    return components;
  }
}

std::vector<double> mitk::ReadPixelComponents(const Image* image, const itk::Index<3>& index, TimeStepType timeStep)
{
  if (image == nullptr)
    mitkThrow() << "There is no image to read a pixel from.";

  for (int axis = 0; axis < 3; ++axis)
  {
    if (index[axis] < 0 || index[axis] >= static_cast<itk::IndexValueType>(image->GetDimension(axis)))
      mitkThrow() << "The index " << index << " lies outside the image.";
  }

  if (timeStep >= image->GetDimension(3))
    mitkThrow() << "The time step " << timeStep << " lies outside the image, which has " << image->GetDimension(3) << '.';

  // Held until the pixel is read: it keeps the pixels alive if another thread initializes the image anew.
  const auto volume = image->GetVolumeData(timeStep);

  if (volume.IsNull())
    mitkThrow() << "The image has no data at time step " << timeStep << '.';

  const ImageReadAccessor accessor(Image::ConstPointer(image), volume, ImageAccessorBase::IgnoreLock);
  const auto pixelType = volume->GetPixelType();

  const auto offset = static_cast<std::size_t>(index[0])
    + image->GetDimension(0) * (static_cast<std::size_t>(index[1]) + image->GetDimension(1) * static_cast<std::size_t>(index[2]));

  // The dimensions above are those of the image, which another thread may have changed since the volume was taken.
  if ((offset + 1) * pixelType.GetSize() > volume->GetSize())
    mitkThrow() << "The image changed while its pixel at " << index << " was read.";

  const auto* pixel = static_cast<const char*>(accessor.GetData()) + offset * pixelType.GetSize();

  switch (pixelType.GetComponentType())
  {
    case itk::IOComponentEnum::UCHAR:
      return ConvertComponents<unsigned char>(pixel, pixelType);

    case itk::IOComponentEnum::CHAR:
      return ConvertComponents<signed char>(pixel, pixelType);

    case itk::IOComponentEnum::USHORT:
      return ConvertComponents<unsigned short>(pixel, pixelType);

    case itk::IOComponentEnum::SHORT:
      return ConvertComponents<short>(pixel, pixelType);

    case itk::IOComponentEnum::UINT:
      return ConvertComponents<unsigned int>(pixel, pixelType);

    case itk::IOComponentEnum::INT:
      return ConvertComponents<int>(pixel, pixelType);

    case itk::IOComponentEnum::ULONG:
      return ConvertComponents<unsigned long>(pixel, pixelType);

    case itk::IOComponentEnum::LONG:
      return ConvertComponents<long>(pixel, pixelType);

    case itk::IOComponentEnum::ULONGLONG:
      return ConvertComponents<unsigned long long>(pixel, pixelType);

    case itk::IOComponentEnum::LONGLONG:
      return ConvertComponents<long long>(pixel, pixelType);

    case itk::IOComponentEnum::FLOAT:
      return ConvertComponents<float>(pixel, pixelType);

    case itk::IOComponentEnum::DOUBLE:
      return ConvertComponents<double>(pixel, pixelType);

    default:
      mitkThrow() << "Components of type " << pixelType.GetComponentTypeAsString() << " cannot be read.";
  }
}
