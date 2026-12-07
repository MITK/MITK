/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkSurfaceVtkMapper2D_h
#define mitkSurfaceVtkMapper2D_h

#include <mitkBaseRenderer.h>
#include <mitkLocalStorageHandler.h>
#include <mitkVtkMapper.h>
#include <MitkCoreExports.h>

// VTK
#include <vtkSmartPointer.h>
class vtkAssembly;
class vtkPolyDataPlaneCutter;
class vtkPlane;
class vtkLookupTable;
class vtkGlyph3D;
class vtkArrowSource;
class vtkReverseSense;
class vtkTransformPolyDataFilter;

namespace mitk
{
  class Surface;

  /**
    * @brief Vtk-based mapper for cutting 2D slices out of Surfaces.
    *
    * The mapper uses a vtkPolyDataPlaneCutter to cut out slices (contours) of
    * the surface and renders them as vtkPolyData. To support the geometry
    * concept of MITK, the cutting plane is moved into the frame of the data,
    * and the cut is placed in the world when it is drawn.
    *
    * Properties:
    * \b Surface.2D.Line Width: Thickness of the rendered lines in 2D.
    * \b Surface.2D.Normals.Draw Normals: enables drawing of normals as 3D arrows
    * in the 2D render window. The normals are created with a vtkGlyph3D from
    * the vtkPolyData.
    * \b Surface.2D.Normals.Draw Inverse Normals: same as normals, but in the
    * other direction. The inverse normals are computed with a vtkReverseSense
    * filter.
    * \b Surface.2D.Normals.(Inverse) Normals Color: Color of the (inverse) normals.
    * \b Surface.2D.Normals.(Inverse) Normals Scale Factor: Regulates the size of the normals.
    *
    * @ingroup Mapper
    */
  class MITKCORE_EXPORT SurfaceVtkMapper2D : public VtkMapper
  {
  public:
    mitkClassMacro(SurfaceVtkMapper2D, VtkMapper);

    itkFactorylessNewMacro(Self);

    itkCloneMacro(Self);

    /**
     * \brief Get the input Surface from the associated DataNode.
     * \return Const pointer to the input mitk::Surface.
     */
    virtual const mitk::Surface *GetInput() const;

    /**
     * \brief Get the VTK prop assembly for the given renderer.
     *
     * Returns the vtkAssembly containing the surface cut actor and optional
     * normal/inverse-normal actors.
     *
     * \param[in] renderer The renderer for which the prop is requested.
     * \return Pointer to the vtkProp used for rendering.
     */
    vtkProp *GetVtkProp(mitk::BaseRenderer *renderer) override;

    /**
     * \brief Set the default properties for 2D surface rendering.
     *
     * Initializes properties for line width, normal drawing, colors, and scale factors.
     *
     * \param[in] node The DataNode on which to set the properties.
     * \param[in] renderer The renderer context (nullptr for default property list).
     * \param[in] overwrite If true, overwrite existing properties.
     */
    static void SetDefaultProperties(mitk::DataNode *node, mitk::BaseRenderer *renderer = nullptr, bool overwrite = false);

    /** \brief Internal class holding the mapper, actor, etc. for each of the 3 2D render windows */
    class LocalStorage : public mitk::Mapper::BaseLocalStorage
    {
    public:
      /** \brief Timestamp of last update of stored data. */
      itk::TimeStamp m_LastUpdateTime;

      /** \brief Time step of the data at the last update. TIMESTEP_INVALID after a time step
       *         that is invalid for the data, so that coming back to the time step shown before
       *         regenerates. */
      TimeStepType m_LastUpdateTimeStep = TIMESTEP_INVALID;
      /**
         * @brief m_PropAssembly Contains all vtkProps for the final rendering.
         *
         * Consists of 3 actors:
         * The surface cut (the slice from the 3D surface).
         * The normals and the inverse normals.
         */
      vtkSmartPointer<vtkAssembly> m_PropAssembly;

      /**
       * @brief m_Actor actor for the surface cut.
       */
      vtkSmartPointer<vtkActor> m_Actor;
      /**
       * @brief m_NormalActor actor for the normals.
       */
      vtkSmartPointer<vtkActor> m_NormalActor;
      /**
       * @brief m_InverseNormalActor actor for the inverse normals.
       */
      vtkSmartPointer<vtkActor> m_InverseNormalActor;
      /**
         * @brief m_Mapper VTK mapper for all types of 2D polydata e.g. werewolves.
         */
      vtkSmartPointer<vtkPolyDataMapper> m_Mapper;
      /**
         * @brief m_Cutter Filter to cut out the 2D slice.
         */
      vtkSmartPointer<vtkPolyDataPlaneCutter> m_Cutter;
      /**
         * @brief m_CuttingPlane The plane where to cut off the 2D slice.
         */
      vtkSmartPointer<vtkPlane> m_CuttingPlane;

      /*
       * m_NormalActor, m_InverseNormalActor and the members below are null until
       * EnsureNormalsPipeline() creates them, as most surfaces never show their normals.
       */

      /**
       * @brief m_NormalMapper Mapper for the normals.
       */
      vtkSmartPointer<vtkPolyDataMapper> m_NormalMapper;

      /**
       * @brief m_InverseNormalMapper Mapper for the inverse normals.
       */
      vtkSmartPointer<vtkPolyDataMapper> m_InverseNormalMapper;

      /**
       * @brief m_WorldCutFilter Moves the cut from the frame of the data into the world.
       *
       * The normals are glyphs of this copy. Moving finished glyphs like the cut
       * would be wrong, as normals do not transform like points.
       */
      vtkSmartPointer<vtkTransformPolyDataFilter> m_WorldCutFilter;

      /**
       * @brief m_NormalGlyph Glyph for creating normals.
       */
      vtkSmartPointer<vtkGlyph3D> m_NormalGlyph;

      /**
       * @brief m_InverseNormalGlyph Glyph for creating inverse normals.
       */
      vtkSmartPointer<vtkGlyph3D> m_InverseNormalGlyph;

      /**
       * @brief m_ArrowSource Arrow representation of the normals.
       */
      vtkSmartPointer<vtkArrowSource> m_ArrowSource;

      /**
       * @brief m_ReverseSense Filter to invert the normals.
       */
      vtkSmartPointer<vtkReverseSense> m_ReverseSense;

      /** \brief Default constructor of the local storage. */
      LocalStorage();
      /** \brief Default deconstructor of the local storage. */
      ~LocalStorage() override;

      /** \brief Creates the members that draw the normals, unless they exist. */
      void EnsureNormalsPipeline();
    };

    /** \brief The LocalStorageHandler holds all (three) LocalStorages for the three 2D render windows. */
    mitk::LocalStorageHandler<LocalStorage> m_LSH;

    /**
     * \brief Places only the surface cut in the world.
     *
     * The cut is made in the frame of the data. The actors of the normals
     * already draw world coordinates and must not be transformed again.
     */
    void UpdateVtkTransform(mitk::BaseRenderer *renderer) override;

  protected:
    /**
       * @brief SurfaceVtkMapper2D default constructor.
       */
    SurfaceVtkMapper2D();

    /**
       * @brief ~SurfaceVtkMapper2D default destructor.
       */
    ~SurfaceVtkMapper2D() override;

    /**
       * @brief GenerateDataForRenderer produces all the data.
       * @param renderer The respective renderer of the mitkRenderWindow.
       */
    void GenerateDataForRenderer(mitk::BaseRenderer *renderer) override;

    /**
       * @brief ResetMapper Called in mitk::Mapper::Update to hide objects.
       * If TimeGeometry or time step is not valid, reset the mapper.
       * so that nothing is displayed e.g. toggle visibility of the propassembly.
       *
       * @param renderer The respective renderer of the mitkRenderWindow.
       */
    void ResetMapper(BaseRenderer *renderer) override;

    /**
     * @brief Updates legacy properties to current behavior/interpretation.
     * @param properties The property list which should be adapted to new behaviour.
     *
     * Whenever a mapper decides to change its property types or its
     * interpretation of certain values, it should add something to this
     * method and call it before methods like ApplyProperties();
     *
     * This is particularly helpful when dealing with data from
     * archive/scene files that were created before changes.
     */
    virtual void FixupLegacyProperties(PropertyList *properties);

    /**
     * @brief ApplyAllProperties Pass all the properties to VTK.
     * @param renderer The respective renderer of the mitkRenderWindow.
     */
    void ApplyAllProperties(BaseRenderer *renderer);

    /**
       * @brief Update Check if data should be generated.
       * @param renderer The respective renderer of the mitkRenderWindow.
       */
    void Update(BaseRenderer *renderer) override;
  };
} // namespace mitk
#endif
