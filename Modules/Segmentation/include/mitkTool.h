/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkTool_h
#define mitkTool_h

#include <itkObjectFactoryBase.h>
#include <itkVersion.h>
#include <mitkCommon.h>
#include <mitkDataNode.h>
#include <mitkDisplayActionEventBroadcast.h>
#include <mitkEventStateMachine.h>
#include <mitkInteractionEventObserver.h>
#include <mitkLabelSetImage.h>
#include <mitkMessage.h>
#include <mitkNodePredicateBase.h>
#include <mitkToolEvents.h>
#include <mitkToolFactoryMacro.h>
#include <MitkSegmentationExports.h>
#include <mitkLabel.h>

#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <itkObject.h>

#include <usServiceRegistration.h>

namespace us
{
  class ModuleResource;
}

namespace mitk
{
  class ToolManager;

  /**
  \brief Base class of all tools used by mitk::ToolManager.

  \sa ToolManager
  \sa SegTool2D

  \ingroup Interaction
  \ingroup ToolManagerEtAl

  Every tool is a mitk::EventStateMachine, which can follow any transition pattern that it likes.
  Every derived tool should always call SuperClass::Deactivated() at the end of its own implementation of Deactivated,
  because mitk::Tool releases its block of the display interaction in this method.

  To learn about the MITK implementation of state machines in general, have a look at \ref InteractionPage.

  To derive a non-abstract tool, you inherit from mitk::Tool (or some other base class further down the inheritance
  tree), and in your own parameterless constructor (that is called from the itkFactorylessNewMacro that you use)
  you pass a state machine name (interactor type).
  Names and .xml-files for valid state machines can be found in different "Interaction" directories (which might be enhanced by you).

  You have to implement at least GetName() to provide some identification. Optionally, override GetIconResource()
  to provide a tool button icon and GetCursorIconResource() for a custom cursor.

  Each Tool knows its ToolManager, which can provide the data that the tool should work on.

  \warning Only to be instantiated by mitk::ToolManager (because SetToolManager has to be called). All other uses are
  unsupported.

  $Author$
  */
  class MITKSEGMENTATION_EXPORT Tool : public EventStateMachine, public InteractionEventObserver
  {
  public:
    typedef mitk::Label::PixelType DefaultSegmentationDataType;

    /**
     * \brief To send error messages (to be shown by some GUI)
     */
    Message1<std::string> ErrorMessage;

    /**
     * \brief To send whether the tool is busy (to be shown by some GUI)
     */
    Message1<bool> CurrentlyBusy;

    /**
     * \brief To send general messages (to be shown by some GUI)
     */
    Message1<std::string> GeneralMessage;

    mitkClassMacro(Tool, EventStateMachine);

    // no New(), there should only be subclasses

    /**
     * \brief Returns the cursor icon of the tool wrapped by a usModuleResource.
     * \return A valid ModuleResource or an invalid one if this function
     *         is not reimplemented.
     */
    virtual us::ModuleResource GetCursorIconResource() const;

    /**
     * \brief Returns the tool button icon of the tool wrapped by a usModuleResource.
     * \return A valid ModuleResource or an invalid one if this function
     *         is not reimplemented.
     */
    virtual us::ModuleResource GetIconResource() const;

    /**
    \brief Returns the name of this tool. Make it short!

    This name has to fit into some kind of button in most applications, so take some time to think of a good name!

    \note The name is also recorded as label provenance via mitk::Label::AddToolUse, which reserves the
    separator characters "|" and ":". Avoid them in tool names (use plain spaces); names containing them
    are sanitized (separators replaced with "#") and a warning is logged.
    */
    virtual const char *GetName() const = 0;

    /**
    \brief Returns the intrinsic algorithm type of this tool, used to stamp label provenance.

    Base default is MANUAL: the user's direct input (stroke/polygon/click) is the result. Override to
    SEMIAUTOMATIC when an algorithm determines the affected pixels beyond where the user directly
    indicated (seeds/parameters/edge-snapping); override to AUTOMATIC when the tool runs with no
    per-image human input. Read at the writeback choke points and passed to mitk::Label::AddToolUse
    together with GetName().
    */
    virtual mitk::Label::AlgorithmType GetAlgorithmType() const;

    /**
    \brief Name of a group.

    You can group several tools by assigning a group name. Graphical tool selectors might use this information to group
    tools. (What other reason could there be?)
    */
    virtual const char *GetGroup() const;

    /** \brief A publication that users of a tool are asked to cite. */
    struct Citation
    {
      /** \brief Short form of the reference, like "Isensee et al., 2025". */
      std::string Reference;

      /** \brief Where the publication is found, preferably a DOI URL. */
      std::string URL;
    };

    /** \brief Returns the publications that users of this tool are asked to cite. Empty by default. */
    virtual std::vector<Citation> GetCitations() const;

    /**
    \brief Returns a request to cite this tool, for requirements that a list of publications cannot express.

    A complete sentence in rich text, so it can contain links, like "If you use the tool in a
    publication, please ...". The citation guidelines of MITK are appended to it.

    Empty by default. If set, it is shown instead of GetCitations().
    */
    virtual std::string GetCustomCitationGuideline() const;

    /**
    \brief Returns whether this tool is eligible for auto-initialization by ToolManager.

    Overload this method and return \c false to hide this tool from any ToolManager that does not explicitly
    initialize this tool.
    */
    virtual bool IsEligibleForAutoInit() const;

    /** \brief Initializes the state machine for this tool based on the interaction type. */
    virtual void InitializeStateMachine();

    /**
     * \brief Interface for GUI creation.
     *
     * This is the basic interface for creation of a GUI object belonging to one tool.
     *
     * Tools that support a GUI (e.g. for display/editing of parameters) should follow some rules:
     *
     *  - A Tool and its GUI are two separate classes
     *  - There may be several instances of a GUI at the same time.
     *  - mitk::Tool is toolkit (Qt, wxWidgets, etc.) independent, the GUI part is of course dependent
     *  - The GUI part inherits both from itk::Object and some GUI toolkit class
     *  - The GUI class name HAS to be constructed like "toolkitPrefix" tool->GetClassName() + "toolkitPostfix", e.g.
     * MyTool -> wxMyToolGUI
     *  - For each supported toolkit there is a base class for tool GUIs, which contains some convenience methods
     *  - Tools notify the GUI about changes using ITK events. The GUI must observe interesting events.
     *  - The GUI base class may convert all ITK events to the GUI toolkit's favoured messaging system (Qt -> signals)
     *  - Calling methods of a tool by its GUI is done directly.
     *    In some cases GUIs don't want to be notified by the tool when they cause a change in a tool.
     *    There is a macro CALL_WITHOUT_NOTICE(method()), which will temporarily disable all notifications during a
     * method call.
     */
    virtual itk::Object::Pointer GetGUI(const std::string &toolkitPrefix, const std::string &toolkitPostfix);

    /** \brief Returns a predicate describing valid reference data for this tool. */
    virtual NodePredicateBase::ConstPointer GetReferenceDataPreference() const;

    /** \brief Returns a predicate describing valid working data for this tool. */
    virtual NodePredicateBase::ConstPointer GetWorkingDataPreference() const;

    /**
     * \brief Checks if a tool can handle the given reference data and optional working data.
     *
     * The answer may depend on the current state of the data, not only on their
     * types. For example, tools that operate on existing labels return false for
     * a MultiLabelSegmentation without labels, while tools that only add their
     * own result labels accept it. Since the state can change while the data
     * objects stay the same, hosts re-evaluate on such changes (e.g. when labels
     * are added or removed) and not only when the data objects are replaced.
     *
     * \param[in] referenceData Pointer to the data that should be checked as valid reference for the tool.
     * \param[in] workingData Pointer to the data that should be checked as valid working data for this tool.
     *            This parameter can be null if no working data is specified so far.
     * \return true if the tool can handle the given data, false otherwise.
     * \pre referenceData must be a valid pointer.
     */
    virtual bool CanHandle(const BaseData *referenceData, const BaseData *workingData) const;

    /**
     * \brief Method call to invoke a dialog box just before exiting.
     *
     * The method can be reimplemented in the respective tool class with business logic
     * on when there should be a confirmation dialog from the user before the tool exits.
     *
     * \return true if the user must confirm before the tool is deactivated, false otherwise.
     */
    virtual bool ConfirmBeforeDeactivation();

  protected:
    friend class ToolManager;

    virtual void SetToolManager(ToolManager *);
    /** Returns the pointer to the tool manager of the tool. May be null.*/
    ToolManager* GetToolManager() const;

    /** Returns the data storage provided by the toolmanager. May be null (e.g. if
     ToolManager is not set).*/
    mitk::DataStorage* GetDataStorage() const;

    /** \brief True if the image has exactly one scalar component per pixel.
     *
     * This is what the ITK access macros can process. RGB, RGBA and vector pixel
     * types fail there, as do images that are typed as scalar but carry several
     * components (e.g. imported from VTK).
     */
    static bool IsSingleComponentScalarImage(const Image* image);

    /** \brief True if a 2D slice of the image reduces to one meaningful component.
     *
     * Single-component images qualify. Vector images qualify because the slice
     * extraction picks the displayed component. Composite RGB and RGBA images do
     * not, as they have no displayed component and their first component (red)
     * does not represent what the user sees.
     */
    static bool HasSingleComponentSlices(const Image* image);

    void ConnectActionsAndFunctions() override;

    /**
    \brief Called when the tool gets activated.

    Derived tools should call their parents implementation at the beginning of the overriding function.
    */
    virtual void Activated();

    /**
    \brief Called when the tool gets deactivated.

    Derived tools should call their parents implementation at the end of the overriding function.
    */
    virtual void Deactivated();

    /** \brief If true, display actions ignore left mouse button presses while the tool is active.
     *
     * Default is false. Tools that react to the left mouse button switch it on,
     * so that a click does not also trigger a display action like moving the
     * crosshair. See DisplayActionEventBroadcast::BlockLeftButton().
     */
    itkSetMacro(BlocksDisplayLeftButton, bool);
    itkGetConstMacro(BlocksDisplayLeftButton, bool);
    itkBooleanMacro(BlocksDisplayLeftButton);

    /** \brief If true, the tool is armed exclusively while it is active.
     *
     * Default is false. Tools that take input in the render windows switch it
     * on. Activating such a tool disarms the armed tools of other views, and
     * arming a tool in another view deactivates it (see ExclusiveInteraction
     * and ToolManager::SetDeactivationConfirmation()).
     */
    itkSetMacro(ClaimsExclusiveInteraction, bool);
    itkGetConstMacro(ClaimsExclusiveInteraction, bool);
    itkBooleanMacro(ClaimsExclusiveInteraction);

    Tool(const char *, const us::Module *interactorModule = nullptr); // purposely hidden
    ~Tool() override;

    void Notify(InteractionEvent *interactionEvent, bool isHandled) override;

    bool FilterEvents(InteractionEvent *, DataNode *) override;

  private:
    ToolManager* m_ToolManager;

    std::string m_InteractorType;

    bool m_BlocksDisplayLeftButton = false;
    DisplayActionEventBroadcast::LeftButtonBlock m_DisplayLeftButtonBlock;

    bool m_ClaimsExclusiveInteraction = false;

    const us::Module *m_InteractorModule;
  };

} // namespace

#endif
