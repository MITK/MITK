/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMappingDirection_h
#define mitkMappingDirection_h

namespace mitk
{
  /** \brief A direction in which a registration maps. */
  enum class MappingDirection
  {
    Direct, /**< \brief Moving to target space, by the direct kernel. */
    Inverse /**< \brief Target to moving space, by the inverse kernel. */
  };
}

#endif
