/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkImagePixelComponents_h
#define mitkImagePixelComponents_h

#include <mitkImage.h>

#include <MitkCoreExports.h>

#include <itkIndex.h>

#include <vector>

namespace mitk
{
  /**
   * \brief Read all components of a pixel, whatever the pixel type of the image.
   *
   * A pixel of any type (scalar, RGB(A), vector, tensor, complex, ...) is
   * stored as PixelType::GetNumberOfComponents() values of the component
   * type. They are returned in the order of the pixel type, which is ITK's:
   * r, g, b(, a) for RGB(A) pixels, xx, xy, xz, yy, yz, zz for symmetric
   * tensors, the real before the imaginary part for complex pixels and row
   * by row for matrices.
   *
   * The values are converted to double. That is exact for all component
   * types except for 64-bit integers beyond 2^53.
   *
   * The pixel is read without waiting for the lock of the image, like with
   * ImageAccessorBase::IgnoreLock. Its values are undefined while another
   * thread writes them.
   *
   * \param image The image, whose first channel is read.
   * \param index The index of the pixel. Its third element is 0 for an image
   *        of two dimensions.
   * \param timeStep The time step of the pixel.
   *
   * \return The components of the pixel.
   *
   * \throw Exception if there is no image, if the index or the time step lies
   *        outside the image, if the image has no data at the time step, or
   *        if its component type is none of the integer types, float or
   *        double, or does not have the size of that type.
   *
   * \ingroup Data
   */
  MITKCORE_EXPORT std::vector<double> ReadPixelComponents(const Image* image, const itk::Index<3>& index, TimeStepType timeStep);
}

#endif
