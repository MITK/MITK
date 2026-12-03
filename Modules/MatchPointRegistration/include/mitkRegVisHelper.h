/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/


#ifndef mitkRegVisHelper_h
#define mitkRegVisHelper_h

//VTK
#include <vtkSmartPointer.h>
#include <vtkPolyData.h>

//MITK
#include <mitkColorProperty.h>
#include <mitkDataNode.h>
#include <mitkExceptionMacro.h>
#include <mitkGeometry3D.h>
#include <mitkMappingDirection.h>

//MatchPoint
#include <mapRegistrationKernelBase.h>

// MITK
#include <MitkMatchPointRegistrationExports.h>

#include <array>
#include <optional>
#include <string>
#include <vector>


namespace mitk
{

/**
 * \brief Field of view of a registration visualization: the region the grid or the glyphs cover.
 */
struct MITKMATCHPOINTREGISTRATION_EXPORT RegVisFieldOfView
{
  /** \brief Origin of the region in world coordinates. */
  mitk::Point3D m_Origin;
  /** \brief Extent of the region along each axis in mm. */
  mitk::Vector3D m_Size;
  /** \brief Distance of the grid lines or glyphs along each axis in mm. */
  mitk::Vector3D m_Spacing;
  /** \brief Matrix of the index-to-world transform of the reference the region was derived from. */
  mitk::AffineTransform3D::MatrixType m_Orientation;
};

/**
 * \brief Set the default visualization properties on a registration node, for each
 * property the node does not have yet or has with another type, which a node of an old scene
 * can have. The other properties keep their values.
 *
 * Defaults: grid style, inverse direction, color coding by vector magnitude with the bands
 * 0, 1, 5 and 15 mm, grid frequency 3, a 100 mm field of view at the world origin with 5 mm
 * spacing and identity orientation.
 *
 * \param[in] regNode The data node of the registration.
 * \throw mitk::Exception if regNode is null.
 */
void MITKMATCHPOINTREGISTRATION_EXPORT InitializeRegVisProperties(mitk::DataNode* regNode);

/**
 * \brief Derive a field of view that covers a reference geometry.
 *
 * The origin lies at the world position of the reference's bounds minimum, which is the
 * reference's origin for images; size and orientation are those of the reference. The spacing is
 * the reference's, coarsened so that no axis has more than 20 grid cells, which keeps the
 * visualization readable and fast to render. A reference without extent along an axis, such
 * as a flat surface, gives size 0 there, which CheckRegVisSettings() refuses. Pass the updated
 * geometry of the reference data (BaseData::GetUpdatedGeometry()): the plain geometry of data
 * that changed and was not rendered since can lag behind its content.
 *
 * \param[in] reference The geometry to cover.
 * \return The field of view.
 * \throw mitk::Exception if reference is null, as the geometry of data without a time step is,
 *        like a registration whose visualization was never set.
 */
RegVisFieldOfView MITKMATCHPOINTREGISTRATION_EXPORT DeriveRegVisFieldOfView(const mitk::BaseGeometry* reference);

/** \brief How a registration visualization draws the registration. */
enum class RegVisStyle
{
  Grid, /**< \brief A grid deformed by the registration. */
  Glyph /**< \brief Arrows of the displacement at the grid points. */
};

/** \brief How a registration visualization is colored. */
enum class RegVisColorStyle
{
  Uniform,  /**< \brief One color. */
  Magnitude /**< \brief By the magnitude of the displacement, in four bands. */
};

/** \brief A band of the magnitude color coding. */
struct MITKMATCHPOINTREGISTRATION_EXPORT RegVisMagnitudeColor
{
  /** \brief Displacement magnitude in mm at which the band's color applies. */
  double m_Magnitude;
  mitk::Color m_Color;
};

/**
 * \brief How a registration visualization looks: the visualization properties of a registration node
 *        (mitkRegVisPropertyTags.h) as one value.
 */
struct MITKMATCHPOINTREGISTRATION_EXPORT RegVisSettings
{
  /** \brief Empty if the node enables neither grid nor glyphs, which the mappers cannot draw. */
  std::optional<RegVisStyle> m_Style;
  /** \brief The kernel that is drawn. */
  MappingDirection m_Direction;
  /** \brief Every how many grid cells a grid line is drawn. */
  int m_GridFrequency;
  /** \brief Whether the undeformed grid is drawn as well. */
  bool m_ShowStartGrid;
  mitk::Color m_StartGridColor;
  RegVisColorStyle m_ColorStyle;
  /** \brief The color of RegVisColorStyle::Uniform. */
  mitk::Color m_UniformColor;
  /** \brief The bands of RegVisColorStyle::Magnitude, by ascending magnitude; the first applies from 0 mm. */
  std::array<RegVisMagnitudeColor, 4> m_MagnitudeColors;
  /** \brief Whether colors are interpolated between the bands, or each band has one color. */
  bool m_InterpolateColors;
  /** \brief The region that is drawn. Its orientation is stored, but the mappers draw the grid along the world axes. */
  RegVisFieldOfView m_FieldOfView;
};

/** \brief A setting of RegVisSettings that CheckRegVisSettings() can refuse. */
enum class RegVisSetting
{
  Style,
  GridFrequency,
  StartGridColor,
  UniformColor,
  MagnitudeColors,
  FieldOfViewSize,
  FieldOfViewSpacing
};

/** \brief Why CheckRegVisSettings() refuses a setting. */
struct MITKMATCHPOINTREGISTRATION_EXPORT RegVisSettingsViolation
{
  RegVisSetting m_Setting;
  std::string m_Message;
};

/** \brief Thrown for registration visualization settings the mappers cannot draw. */
class MITKMATCHPOINTREGISTRATION_EXPORT InvalidRegVisSettingsException : public Exception
{
public:
  mitkExceptionClassMacro(InvalidRegVisSettingsException, Exception);
};

/**
 * \brief Whether a registration node has every visualization property, with the expected type.
 *
 * Without them the mappers cannot draw the registration; InitializeRegVisProperties() adds them.
 *
 * \param[in] regNode The data node of the registration.
 */
bool MITKMATCHPOINTREGISTRATION_EXPORT HasRegVisProperties(const mitk::DataNode* regNode);

/**
 * \brief Whether a registration node has the field of view properties the grid is built from
 *        (origin, size and spacing), with the expected type. Their values are not checked.
 *
 * \param[in] regNode The data node of the registration.
 */
bool MITKMATCHPOINTREGISTRATION_EXPORT HasRegVisFieldOfView(const mitk::DataNode* regNode);

/**
 * \brief The visualization settings of a registration node.
 *
 * \param[in] regNode The data node of the registration.
 * \throw mitk::Exception if a visualization property it reads is missing or has another type. It
 *        does not throw for a node for which HasRegVisProperties() is true.
 */
RegVisSettings MITKMATCHPOINTREGISTRATION_EXPORT GetRegVisSettings(const mitk::DataNode* regNode);

/**
 * \brief The most grid points the registration mappers draw; they map every point through the
 *        registration.
 */
constexpr int RegVisMaxGridPoints = 1'000'000;

/**
 * \brief The settings the mappers cannot draw, empty if they can draw all.
 *
 * Refused are: no style; a grid frequency below 1; colors with components outside [0, 1];
 * magnitude bands whose first does not start at 0 mm or that do not ascend strictly; a field of
 * view with a size or spacing that is not positive, or with more than RegVisMaxGridPoints grid
 * points (ceil(size / spacing) + 1 per axis), reported as RegVisSetting::FieldOfViewSpacing.
 * The mappers apply the bound to the grid they draw as well: the 2D mapper grids the renderer's
 * whole plane at the field of view's spacing, and does not draw a grid with more points. Neither
 * do they draw a grid with a frequency below 1, as properties written without this check can hold.
 */
std::vector<RegVisSettingsViolation> MITKMATCHPOINTREGISTRATION_EXPORT CheckRegVisSettings(const RegVisSettings& settings);

/**
 * \brief Sets the visualization properties of a registration node to the settings.
 *
 * Disables the point style, which no view offers. A visualization property stored with another
 * type is replaced. The registration's geometry becomes the grid the settings describe, so the
 * registration mappers draw it from then on: drawing a lazy kernel generates it, so check the
 * kernel of the shown direction first. The registration is modified only when its grid changes.
 * A registration whose visualization was never set has no geometry and is not drawn.
 * Call in the thread that renders the registration.
 *
 * \param[in] regNode The data node of the registration.
 * \param[in] settings The settings to store.
 * \throw mitk::Exception if the node holds no registration.
 * \throw InvalidRegVisSettingsException if CheckRegVisSettings() refuses the settings. Its
 * message names each refused setting as the Registration Visualizer view labels it.
 * The node and the registration are not changed when it throws.
 */
void MITKMATCHPOINTREGISTRATION_EXPORT SetRegVisSettings(mitk::DataNode* regNode, const RegVisSettings& settings);

/**
 * \brief Generate the geometry info used to visualize a registration.
 *
 * Extracts the grid geometry and grid frequency from the properties
 * of the data node containing the registration.
 *
 * \pre regNode is a correctly initialized data node of a registration.
 * \param[in] regNode Pointer to the data node of the registration.
 * \param[out] gridDesc Smart pointer to the extracted grid geometry.
 * \param[out] gridFrequ Grid frequency stored in the regNode.
 */
void MITKMATCHPOINTREGISTRATION_EXPORT GetGridGeometryFromNode(const mitk::DataNode* regNode, mitk::Geometry3D::Pointer& gridDesc, unsigned int& gridFrequ);

/**
 * \brief Generate a 3D deformation grid for visualizing a MatchPoint registration.
 *
 * \param[in] gridDesc The geometry defining the field of view.
 * \param[in] gridFrequence The grid sampling frequency.
 * \param[in] regKernel Optional registration kernel to deform the grid; nullptr for an undeformed grid.
 * \return VTK poly data representing the deformation grid.
 * \throw InvalidRegVisSettingsException if gridFrequence is 0.
 */
vtkSmartPointer<vtkPolyData> MITKMATCHPOINTREGISTRATION_EXPORT Generate3DDeformationGrid(const mitk::BaseGeometry* gridDesc, unsigned int gridFrequence, const map::core::RegistrationKernelBase<3,3>* regKernel = nullptr);

/**
 * \brief The number of points Generate3DDeformationGrid() creates for a grid geometry;
 *        Generate3DDeformationGlyph() creates no more.
 */
double MITKMATCHPOINTREGISTRATION_EXPORT CountRegVisGridPoints(const mitk::BaseGeometry& gridDesc);

/**
 * \brief Generate a 3D glyph representation of a registration kernel.
 *
 * \param[in] gridDesc The geometry defining the field of view.
 * \param[in] regKernel The registration kernel to visualize.
 * \return VTK poly data containing the glyph representation.
 */
vtkSmartPointer<vtkPolyData> MITKMATCHPOINTREGISTRATION_EXPORT Generate3DDeformationGlyph(const mitk::BaseGeometry* gridDesc, const map::core::RegistrationKernelBase<3,3>* regKernel);

/**
 * \brief Check if grid-relevant node properties are outdated.
 *
 * \param[in] regNode The data node to check.
 * \param[in] reference The time stamp to compare against.
 * \return True if any grid-relevant property was modified after the reference time stamp.
 * \throw mitk::Exception if regNode is null or lacks one of the grid-relevant properties
 *        (grid frequency, field of view size, spacing and origin, direction).
 */
bool MITKMATCHPOINTREGISTRATION_EXPORT GridIsOutdated(const mitk::DataNode* regNode, const itk::TimeStamp& reference);

/**
 * \brief Check if a specific property of a node is outdated.
 *
 * \param[in] regNode The data node to check.
 * \param[in] propName The name of the property to check.
 * \param[in] reference The time stamp to compare against.
 * \return True if the property was modified after the reference time stamp.
 * \throw mitk::Exception if regNode is null or has no property of that name.
 */
bool MITKMATCHPOINTREGISTRATION_EXPORT PropertyIsOutdated(const mitk::DataNode* regNode, const std::string& propName, const itk::TimeStamp& reference);

/**
 * \brief Get the relevant registration kernel for visualization.
 *
 * The kernel is determined by the direction property of the node.
 *
 * \param[in] regNode The data node containing the registration.
 * \return Pointer to the relevant kernel, or nullptr if the data node is not valid,
 *         contains no registration or one that is not 3D, or has no direction property.
 */
MITKMATCHPOINTREGISTRATION_EXPORT const map::core::RegistrationKernelBase<3,3>* GetRelevantRegKernelOfNode(const mitk::DataNode* regNode);


}


#endif
