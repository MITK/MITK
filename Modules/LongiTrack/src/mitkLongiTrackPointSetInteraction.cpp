/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackPointSetInteraction.h>

#include <mitkLongiTrackExceptions.h>

#include "mitkLongiTrackErrorMessage.h"

#include <mitkMouseMoveEvent.h>
#include <mitkMousePressEvent.h>
#include <mitkRenderingManager.h>
#include <mitkStateMachineState.h>
#include <mitkStringProperty.h>

#include <itkCommand.h>

#include <usGetModuleContext.h>
#include <usModuleContext.h>

namespace
{
  using mitk::LongiTrack::Column;

  std::size_t IndexOf(Column column)
  {
    return Column::Baseline == column ? 0 : 1;
  }

  using PointMap = std::map<mitk::PointSet::PointIdentifier, mitk::Point3D>;

  PointMap PointsOf(mitk::PointSet* pointSet)
  {
    PointMap points;
    for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
      points[iter->Index()] = iter->Value();

    return points;
  }

  bool SamePoints(const PointMap& a, const PointMap& b)
  {
    if (a.size() != b.size())
      return false;

    for (const auto& [id, point] : a)
    {
      const auto iter = b.find(id);
      if (b.end() == iter || point != iter->second)
        return false;
    }

    return true;
  }

  void SetPoints(mitk::DataNode* node, const PointMap& points)
  {
    auto* pointSet = static_cast<mitk::PointSet*>(node->GetData());

    if (!SamePoints(PointsOf(pointSet), points))
    {
      pointSet->Clear();
      for (const auto& [id, point] : points)
        pointSet->InsertPoint(id, point);
    }

    // The 2D mapper appends a point's id to the label only when the set holds
    // several points; a single point needs the full name.
    const std::string label = 1 == points.size() ? "L" + std::to_string(points.begin()->first) : "L";
    node->SetProperty("label", mitk::StringProperty::New(label));
  }

  /** The mapper draws a selected point in the selection colour, which marks the focus. */
  void SetFocusPoint(mitk::DataNode* node, const PointMap& point)
  {
    auto* pointSet = static_cast<mitk::PointSet*>(node->GetData());
    if (SamePoints(PointsOf(pointSet), point))
      return;

    pointSet->Clear();
    for (const auto& [id, position] : point)
    {
      pointSet->InsertPoint(id, position);
      pointSet->SetSelectInfo(id, true);
    }
  }

  void UnselectAll(mitk::PointSet* pointSet)
  {
    for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
    {
      if (pointSet->GetSelectInfo(iter->Index()))
        pointSet->SetSelectInfo(iter->Index(), false);
    }
  }

  /** Forwards every point set event of one column. */
  class PointSetObserver : public itk::Command
  {
  public:
    mitkClassMacroItkParent(PointSetObserver, itk::Command);
    itkFactorylessNewMacro(Self);

    std::function<void(const itk::EventObject&)> Callback;

    void Execute(itk::Object*, const itk::EventObject& event) override
    {
      if (Callback)
        Callback(event);
    }

    void Execute(const itk::Object*, const itk::EventObject& event) override
    {
      if (Callback)
        Callback(event);
    }
  };

  /** Editable data yields to an armed tool (see mitk::ExclusiveInteraction): while another component holds the slot,
   *  it takes no press and no hover, so a stroke over a point reaches the tool. Held-button moves and releases still
   *  pass, so that a drag that runs when a tool gets armed ends. */
  class EditablePointInteractor : public mitk::PointSetDataInteractor
  {
  public:
    mitkClassMacro(EditablePointInteractor, mitk::PointSetDataInteractor);
    itkFactorylessNewMacro(Self);

    std::function<bool()> YieldsToATool;

  protected:
    bool FilterEvents(mitk::InteractionEvent* event, mitk::DataNode* node) override
    {
      if (YieldsToATool && YieldsToATool())
      {
        const auto* move = dynamic_cast<const mitk::MouseMoveEvent*>(event);
        const bool hover = nullptr != move && mitk::InteractionEvent::NoButton == move->GetButtonStates();

        if (hover || nullptr != dynamic_cast<const mitk::MousePressEvent*>(event))
        {
          this->LeaveHoveredPoint(node);
          return false;
        }
      }

      return Superclass::FilterEvents(event, node);
    }

  private:
    /** The pointer may leave a hovered point while the tool holds the slot, and a tool switched off by key sends no
     *  pointer event: the next press would move the point left behind. */
    void LeaveHoveredPoint(mitk::DataNode* node)
    {
      // The state machine container upper-cases the state names of the XML.
      const auto* state = this->GetCurrentState();
      if (nullptr == state || "SELECTED" != state->GetName())
        return;

      ::UnselectAll(static_cast<mitk::PointSet*>(node->GetData()));
      this->ResetToStartState();
      mitk::RenderingManager::GetInstance()->RequestUpdateAll();
    }
  };
}

mitk::LongiTrack::PointSetInteraction::PointSetInteraction(Case* aCase, QObject* parent)
  : QObject(parent),
    m_Case(aCase)
{
  if (nullptr == m_Case)
    mitkThrowException(Exception) << "Point set interaction needs a case.";

  this->CreateColumn(Column::Baseline);
  this->CreateColumn(Column::Followup);
  this->ConfigureInteractors();

  connect(m_Case, &Case::Changed, this, &PointSetInteraction::Update);
  this->Update();
}

mitk::LongiTrack::PointSetInteraction::~PointSetInteraction()
{
  for (auto& column : m_Columns)
  {
    auto* pointSet = static_cast<PointSet*>(column.Editable->GetData());
    pointSet->RemoveObserver(column.Observer);

    column.Editable->SetDataInteractor(nullptr);

    auto* storage = m_Case->GetDataStorage();
    storage->Remove(column.Confirmed);
    storage->Remove(column.Editable);
    storage->Remove(column.Focus);
  }
}

void mitk::LongiTrack::PointSetInteraction::CreateColumn(Column column)
{
  const std::string columnName = Column::Baseline == column ? "baseline" : "follow-up";

  const auto makeNode = [this](const std::string& name, float r, float g, float b)
    {
      auto node = DataNode::New();
      node->SetName(name);
      node->SetData(PointSet::New());
      node->SetBoolProperty("helper object", true);
      node->SetVisibility(false);
      node->SetColor(r, g, b);
      node->SetFloatProperty("pointsize", 4.0f);

      // The 2D mapper's default of 1 px is barely visible over a CT.
      node->SetIntProperty("point line width", 3);
      m_Case->GetDataStorage()->Add(node);
      return node;
    };

  auto& sets = m_Columns[IndexOf(column)];
  sets.Confirmed = makeNode("LongiTrack " + columnName + " points (confirmed)", 1.0f, 1.0f, 0.0f);
  sets.Editable = makeNode("LongiTrack " + columnName + " points (editable)", 0.0f, 1.0f, 1.0f);
  sets.Focus = makeNode("LongiTrack " + columnName + " point (focus)", 1.0f, 0.0f, 0.0f);

  auto* module = us::GetModuleContext()->GetModule();
  auto interactor = EditablePointInteractor::New();
  // Prompt mode holds the slot itself.
  interactor->YieldsToATool = [this]() { return ExclusiveInteraction::IsClaimed() && !m_Claim.IsActive(); };
  sets.Interactor = interactor.GetPointer();
  sets.Interactor->LoadStateMachine("LongiTrackPointSet.xml", module);

  // The interactor reads its config when it gets the node.
  sets.EventConfig = "LongiTrackPointSetMove.xml";
  sets.Interactor->SetEventConfig(sets.EventConfig, module);
  sets.Interactor->EnableRemoval(false);
  sets.Interactor->EnableUndo(false);

  // The columns' 3D cells show the points, too, but a point picked on a
  // rendered surface is no reliable lesion position.
  sets.Interactor->Enable3DPointPlacement(false);
  sets.Interactor->SetDataNode(sets.Editable);

  auto observer = PointSetObserver::New();
  observer->Callback = [this, column](const itk::EventObject& event)
    {
      if (m_Updating)
        return;

      if (nullptr != dynamic_cast<const PointSetAddEvent*>(&event))
        this->OnPointAdded(column);
      else if (nullptr != dynamic_cast<const PointSetMoveEvent*>(&event))
        this->OnPointMoved(column);
    };

  sets.Observer = static_cast<PointSet*>(sets.Editable->GetData())->AddObserver(PointSetEvent(), observer);
}

void mitk::LongiTrack::PointSetInteraction::ConfigureInteractors()
{
  auto* module = us::GetModuleContext()->GetModule();

  for (const auto column : { Column::Baseline, Column::Followup })
  {
    std::string config = "LongiTrackPointSetMove.xml";
    if (Mode::Prompt == m_Mode)
    {
      if (Column::Baseline == column)
        config = "LongiTrackPointSetAdd.xml";
    }
    else if (this->HasEditableFocus(column))
    {
      config = "LongiTrackPointSetCorrect.xml";
    }

    // Update runs on every case change, during a drag, too; the drag keeps
    // its config unless the config really changes.
    auto& sets = m_Columns[IndexOf(column)];
    if (config != sets.EventConfig)
    {
      sets.Interactor->SetEventConfig(config, module);
      sets.EventConfig = config;
    }
  }
}

bool mitk::LongiTrack::PointSetInteraction::HasEditableFocus(Column column) const
{
  if (!m_FocusedLesion.has_value())
    return false;

  const auto entry = m_Case->GetEntry(*m_FocusedLesion, this->TimepointOf(column));
  if (!entry.has_value())
    return false;

  return PointState::Proposed == entry->State || PointState::NoProposal == entry->State ||
    (PointState::Prompted == entry->State && entry->Unlocked) || m_Case->IsUnderReview(*m_FocusedLesion, this->TimepointOf(column));
}

void mitk::LongiTrack::PointSetInteraction::SetPair(std::size_t pair)
{
  if (pair >= m_Case->GetNumberOfPairs())
    mitkThrowException(Exception) << "The case has no pair " << pair << ".";

  m_Pair = pair;
  this->SetMode(Mode::None);
  this->Update();
}

void mitk::LongiTrack::PointSetInteraction::SetFocusedLesion(const std::optional<LesionUID>& lesion)
{
  m_FocusedLesion = lesion;
  this->Update();
}

void mitk::LongiTrack::PointSetInteraction::SetShowPointsUnderMasks(bool show)
{
  // Callers pass the preference on every rebind of the display, which must not rebuild the sets each time.
  if (show == m_ShowPointsUnderMasks)
    return;

  m_ShowPointsUnderMasks = show;
  this->Update();
}

mitk::LongiTrack::PointSetInteraction::Mode mitk::LongiTrack::PointSetInteraction::GetMode() const
{
  return m_Mode;
}

void mitk::LongiTrack::PointSetInteraction::SetMode(Mode mode)
{
  if (mode == m_Mode)
    return;

  if (Mode::None == mode)
  {
    m_Claim.Reset();
    m_LeftButtonBlock.Reset();
  }
  else
  {
    if (!m_Claim.IsActive())
    {
      auto claim = ExclusiveInteraction::Acquire([this]()
        {
          // Another tool was armed: give the slot up and leave the mode.
          m_Claim.Reset();
          QMetaObject::invokeMethod(this, [this]() { this->SetMode(Mode::None); }, Qt::QueuedConnection);
          return true;
        });

      if (!claim.IsActive())
        return;

      m_Claim = std::move(claim);
    }

    m_LeftButtonBlock = DisplayActionEventBroadcast::BlockLeftButton();
  }

  m_Mode = mode;
  this->ConfigureInteractors();
  emit ModeChanged(m_Mode);
}

std::vector<mitk::DataNode*> mitk::LongiTrack::PointSetInteraction::GetNodes(Column column) const
{
  const auto& sets = m_Columns[IndexOf(column)];
  return { sets.Confirmed, sets.Editable, sets.Focus };
}

void mitk::LongiTrack::PointSetInteraction::Update()
{
  if (m_Pair >= m_Case->GetNumberOfPairs())
    return;

  m_Updating = true;

  for (const auto column : { Column::Baseline, Column::Followup })
  {
    const auto timepoint = this->TimepointOf(column);
    PointMap confirmed;
    PointMap editable;
    PointMap focus;

    for (const auto& lesion : m_Case->GetLesions())
    {
      const auto entry = m_Case->GetEntry(lesion, timepoint);
      if (!entry.has_value() || !entry->Point.has_value())
        continue;

      PointMap* shownIn = &editable;
      if (entry->IsConfirmed() && !m_Case->IsUnderReview(lesion, timepoint))
      {
        if (!m_ShowPointsUnderMasks && m_Case->IsPointCoveredByMask(lesion, timepoint))
          continue;

        shownIn = &confirmed;
      }

      const auto number = m_Case->GetLesionNumber(lesion);
      (*shownIn)[number] = *entry->Point;

      if (m_FocusedLesion == lesion)
        focus[number] = *entry->Point;
    }

    const auto& sets = m_Columns[IndexOf(column)];
    SetPoints(sets.Confirmed, confirmed);
    SetPoints(sets.Editable, editable);
    SetFocusPoint(sets.Focus, focus);
  }

  this->ConfigureInteractors();

  m_Updating = false;
  RenderingManager::GetInstance()->RequestUpdateAll();
}

void mitk::LongiTrack::PointSetInteraction::OnPointAdded(Column column)
{
  auto* pointSet = static_cast<PointSet*>(m_Columns[IndexOf(column)].Editable->GetData());

  // Lesion numbers start at 1 and every point of the set is a lesion's, so
  // the interactor's new point is the one whose id is no lesion of this set.
  std::optional<Point3D> added;
  for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
  {
    const auto lesion = this->LesionOfNumber(static_cast<unsigned int>(iter->Index()));
    const auto timepoint = this->TimepointOf(column);
    const auto entry = lesion.has_value() ? m_Case->GetEntry(*lesion, timepoint) : std::nullopt;
    const bool editable = entry.has_value() && (!entry->IsConfirmed() || m_Case->IsUnderReview(*lesion, timepoint));

    if (!entry.has_value() || !entry->Point.has_value() || !editable)
      added = iter->Value();
  }

  if (!added.has_value())
    return;

  // Changing the case rebuilds this point set, which must not happen while
  // the interactor is still inside its add action.
  QMetaObject::invokeMethod(this, [this, column, point = *added]()
    {
      try
      {
        if (Column::Baseline == column && Mode::Prompt == m_Mode)
        {
          const auto lesion = m_Case->Prompt(m_Pair, point);
          emit LesionPrompted(QString::fromStdString(lesion));
          return;
        }

        if (Mode::None == m_Mode && this->HasEditableFocus(column))
        {
          m_Case->MovePoint(*m_FocusedLesion, this->TimepointOf(column), point);
          return;
        }
      }
      catch (const std::exception& e)
      {
        emit ActionFailed(QString::fromStdString(ToMessage(e)));
      }

      this->Update();
    }, Qt::QueuedConnection);
}

void mitk::LongiTrack::PointSetInteraction::OnPointMoved(Column column)
{
  auto* pointSet = static_cast<PointSet*>(m_Columns[IndexOf(column)].Editable->GetData());

  for (auto iter = pointSet->Begin(); iter != pointSet->End(); ++iter)
    m_PendingMoves[{ column, static_cast<unsigned int>(iter->Index()) }] = iter->Value();

  emit PointDragged();

  // A drag moves the point many times; the case takes the newest position once per event loop pass.
  if (!m_FlushScheduled)
  {
    m_FlushScheduled = true;
    QMetaObject::invokeMethod(this, [this]() { this->FlushMoves(); }, Qt::QueuedConnection);
  }
}

void mitk::LongiTrack::PointSetInteraction::FlushMoves()
{
  m_FlushScheduled = false;
  auto moves = std::move(m_PendingMoves);
  m_PendingMoves.clear();

  for (const auto& [key, point] : moves)
  {
    const auto& [column, number] = key;
    const auto lesion = this->LesionOfNumber(number);
    if (!lesion.has_value())
      continue;

    const auto timepoint = this->TimepointOf(column);
    const auto entry = m_Case->GetEntry(*lesion, timepoint);
    if (!entry.has_value() || !entry->Point.has_value() || *entry->Point == point)
      continue;

    try
    {
      m_Case->MovePoint(*lesion, timepoint, point);
    }
    catch (const std::exception& e)
    {
      // A refused move ends the drag: the interactor moves only selected points.
      UnselectAll(static_cast<PointSet*>(m_Columns[IndexOf(column)].Editable->GetData()));
      emit ActionFailed(QString::fromStdString(ToMessage(e)));
      this->Update();
    }
  }
}

std::size_t mitk::LongiTrack::PointSetInteraction::TimepointOf(Column column) const
{
  return Column::Baseline == column ? m_Pair : m_Pair + 1;
}

std::optional<mitk::LongiTrack::LesionUID> mitk::LongiTrack::PointSetInteraction::LesionOfNumber(unsigned int number) const
{
  for (const auto& lesion : m_Case->GetLesions())
  {
    if (m_Case->GetLesionNumber(lesion) == number)
      return lesion;
  }

  return std::nullopt;
}
