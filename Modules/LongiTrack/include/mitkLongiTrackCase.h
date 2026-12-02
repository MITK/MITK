/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackCase_h
#define mitkLongiTrackCase_h

#include <mitkLongiTrackLesionEntry.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkDataStorage.h>
#include <mitkITKEventObserverGuard.h>
#include <mitkLabelSetImage.h>
#include <mitkSegmentationTaskList.h>

#include <QObject>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief Identifies a lesion on every timepoint: its DICOM Tracking UID. */
  using LesionUID = std::string;

  /** \brief A lesion to propagate from a pair's baseline. */
  struct PropagationInput
  {
    LesionUID Lesion;
    Point3D BaselinePoint;
  };

  /** \brief The backend's answer for one lesion: a point on the follow-up, or none. */
  struct PropagationOutcome
  {
    LesionUID Lesion;
    std::optional<Point3D> Proposal;

    /** The backend clipped the proposal to the follow-up's volume. */
    bool OutOfBounds = false;
  };

  /** \brief One lesion to segment in a pair. */
  struct SegmentationRequest
  {
    LesionUID Lesion;
    std::size_t Pair = 0;
    Point3D BaselinePoint;

    /** Absent for a lesion whose chain ends on the follow-up: then only the
     *  baseline mask is computed, from the baseline alone. */
    std::optional<Point3D> FollowupPoint;

    /** Whether the pair's baseline mask is computed, too; see Case::GetSegmentationRequests(). */
    bool SegmentBaseline = false;

    /** The follow-up's and the baseline's mask when the request was made. Case::ApplySegmentation() keeps a mask
     *  that changed since, because the user edited it during the call. Not checked where absent. */
    std::optional<MaskSnapshot> FollowupMaskBefore = std::nullopt;
    std::optional<MaskSnapshot> BaselineMaskBefore = std::nullopt;
  };

  /** \brief A mask the backend computed for one timepoint, as TransferMask() takes it. */
  struct TimepointMask
  {
    Image::Pointer Mask;
    ScanBounds Bounds;
    const ScanFile* Scan = nullptr;
  };

  /** \brief The name of a case's task list file in its working directory. */
  inline constexpr const char* CaseFileName = "case.json";

  /** \brief One patient's chain of timepoints and its lesions.
   *
   * \section LongiTrackCaseStructure Structure
   * The case is a mitk::SegmentationTaskList node with one task per
   * timepoint, in chain order. Pair \c p has timepoint \c p as baseline and
   * \c p+1 as follow-up. Each timepoint image has one LongiTrack segmentation
   * as its child. The segmentation carries the case's UID and its task index,
   * which is how the case finds it again. The task list is only the case's
   * data structure; the Segmentation Task List widget is not involved.
   *
   * The task-list node is a helper object while the case has no working
   * directory: its reader rejects task lists whose files do not exist, so a
   * project saved now could not be opened again. It always has a name,
   * because its writer requires one.
   *
   * \section LongiTrackCaseFiles Working directory
   * A case is saved in a working directory: each timepoint image as a scene
   * of its own under \c images/, each segmentation as its task's result
   * under \c results/, and the task list as CaseFileName. The task list
   * holds nothing beyond the format's own fields. The case's UID is minted
   * by Create() and OpenFile(); it is not part of CaseFileName. A saved
   * project keeps it, which is how Open() finds the case's segmentations
   * again.
   *
   * \section LongiTrackCaseLesions Lesions
   * A lesion has one label per timepoint where it has a state, all with the
   * name and Tracking ID "Lesion <n>", one Tracking UID, one colour and the
   * value \c n. \c n is not reused within a session or a project; a case
   * opened from its file continues after the highest lesion number, as its
   * file keeps no counter. The lesion's record on each timepoint is a
   * LesionEntry stored on that label.
   *
   * \section LongiTrackCaseRules Chain rules
   * Every action checks that it applies to the lesion's current state and
   * throws mitk::LongiTrack::InvalidActionException otherwise. While a backend
   * call runs, every action that changes the case throws
   * mitk::LongiTrack::CaseBusyException.
   *
   * \section LongiTrackCaseOutside Changes from outside
   * The rest of the application can change the case's data: paint into a
   * segmentation, rename or remove its labels, or replace a node's data. The
   * case observes its nodes, segmentations and group images, handles such a
   * change once per event loop pass, and then emits Changed():
   * - A mask that differs from the accepted one is no longer accepted; this
   *   follows from the voxels on every read. No mask turns stale, because
   *   the edit may be the correction itself.
   * - A lesion's entry that was removed is handled as after an Unlock of it:
   *   the lesion's later entries wait for verification again. A lesion whose
   *   start was removed is deleted, and Notice() says so.
   * - A segmentation replaced by another one on its image's voxel grid is
   *   taken over; every entry on it is handled as if unlocked, and its masks
   *   need review again.
   * - A well-formed record of a lesion the case does not know, as an undo
   *   brings it back, is taken over as that lesion if its first entry is
   *   Prompted and no other lesion has its label value.
   * - Data of another type, a segmentation off its image's voxel grid, a
   *   replaced image or task list, or a record that is malformed, of
   *   another format version or no longer matches its lesion make the case
   *   invalid; see Invalidated(). It then emits nothing more.
   *
   * While a backend call runs, the case writes nothing in reaction: it takes
   * over replaced segmentations, handles removed entries and updates
   * descriptions when the call has ended. It still checks the records, can
   * become invalid, and emits Changed(), so views show the change at once.
   * The case reads only the data it holds, so a node's replaced data is
   * never misread meanwhile.
   *
   * \section LongiTrackCaseUndo Undo
   * Every action that changes lesions is one step of the application's
   * undo stack, across all segmentations it writes; consecutive moves of the
   * same point join one step. Undo and redo are changes from outside, which
   * the case handles as above. What the case writes in reaction to a change
   * from outside is not on the stack.
   *
   * All methods are called on the UI thread.
   */
  class MITKLONGITRACK_EXPORT Case : public QObject
  {
    Q_OBJECT

  public:
    /** \brief Joins the case's actions into one step of the undo stack while it lives, as one Segment call of the
     *  session is one step.
     *
     * The step is registered by Commit(), or at the latest on destruction.
     * While one lives, another one joins it and registers nothing itself.
     */
    class UndoStep
    {
    public:
      UndoStep(Case* aCase, const std::string& description);
      ~UndoStep();

      UndoStep(const UndoStep&) = delete;
      UndoStep& operator=(const UndoStep&) = delete;

      /** \brief Registers what the case wrote since the step began; later calls do nothing. */
      void Commit();

    private:
      friend class Case;

      /** A move of the point joins the step of the move before it, if that was the last step on the stack. */
      UndoStep(Case* aCase, const std::string& description, const std::optional<std::pair<LesionUID, std::size_t>>& movedPoint);

      Case* m_Case;
      bool m_Owner;
    };

    /** \brief Creates a case from 3D images with one time step each, in chain order.
     *
     * Adds the task list and one segmentation per image to the storage.
     *
     * \throw mitk::LongiTrack::InvalidCaseException without a storage, for fewer
     *        than two images, images that are not 3D with one time step, an
     *        image given twice, or an image that is not in the storage.
     */
    static std::unique_ptr<Case> Create(DataStorage* storage, const std::vector<DataNode*>& imageNodes, const std::string& name);

    /** \brief Opens a case whose task list and segmentations are in the storage.
     *  \throw mitk::LongiTrack::InvalidCaseException if they do not form a case,
     *         or another task list in the storage is the same case or belongs
     *         to the same case file. */
    static std::unique_ptr<Case> Open(DataStorage* storage, DataNode* taskListNode);

    /** \brief Opens a case from its file, adding its task list, timepoint images and segmentations to the storage.
     *
     * Every task must name a scene with a 3D image with one time step. A
     * result file that does not exist yet gives an empty segmentation.
     *
     * \throw mitk::LongiTrack::InvalidCaseException without a storage, if the
     *        file is no case file, a result does not lie on its image's voxel
     *        grid, or the storage holds a case opened from it already.
     * \throw mitk::Exception if a scene or result file of the case cannot be read.
     */
    static std::unique_ptr<Case> OpenFile(DataStorage* storage, const fs::path& caseFile);

    /** \brief Whether the node is a LongiTrack task list. */
    static bool IsCaseNode(const DataNode* node);

    /** \brief Whether the node holds a 3D image with one time step. */
    static bool IsValidTimepointImage(const DataNode* node);

    /** \brief Orders images by their date, see GetDate(), if every image has one, keeping the given order for ties;
     *  otherwise returns them unchanged. */
    static std::vector<DataNode*> OrderByDate(std::vector<DataNode*> imageNodes);

    ~Case() override;

    DataStorage* GetDataStorage() const;
    DataNode* GetTaskListNode() const;
    std::string GetUID() const;

    std::size_t GetNumberOfTimepoints() const;
    std::size_t GetNumberOfPairs() const;
    DataNode* GetImageNode(std::size_t timepoint) const;
    DataNode* GetSegmentationNode(std::size_t timepoint) const;
    MultiLabelSegmentation* GetSegmentation(std::size_t timepoint) const;
    Image* GetImage(std::size_t timepoint) const;

    /** \brief The image's date as YYYY-MM-DD: its DICOM Study Date, or else the first of its Series, Acquisition and
     *  Content Date that is set. Empty if it has none. */
    std::string GetDate(std::size_t timepoint) const;

    /** \brief The date, otherwise the image node's name. */
    std::string GetDisplayName(std::size_t timepoint) const;

    /** \brief "TP<k> (<display name>)", with k counted from 1. */
    std::string GetTimepointLabel(std::size_t timepoint) const;

    /** \brief "TP<k>", followed by the date if there is one, with k counted from 1; never a node name. */
    std::string GetShortTimepointLabel(std::size_t timepoint) const;

    /** \brief The task list, the timepoint images and their segmentations. */
    std::vector<DataNode*> GetNodes() const;

    /** \brief The nodes that exist for the case alone, derived nodes before their sources, so they can be removed in order.
     *
     * The segmentations and the task list, and the images OpenFile() loaded
     * from the case's file. Images the user picked from the storage are the
     * user's and are not listed.
     */
    std::vector<DataNode*> GetOwnNodes() const;

    /** \brief The folder the case is saved in, if it has one. */
    std::optional<fs::path> GetWorkingDirectory() const;

    /** \brief Writes the case into a new or empty folder, which it is saved in from then on.
     *
     * If anything fails, the case is unchanged and the folder holds nothing
     * new.
     *
     * \throw mitk::LongiTrack::InvalidActionException if the case has a working
     *        directory already, or the folder exists and is not empty.
     * \throw mitk::LongiTrack::Exception if writing the case fails.
     */
    void SetWorkingDirectory(const fs::path& directory);

    /** \brief Writes the task list and every segmentation that changed since the case was saved or opened.
     *  \throw mitk::LongiTrack::InvalidActionException without a working directory. */
    void Save();

    /** \brief Whether the case changed since it was saved or opened; always true without a working directory.
     *
     * A case opened from a project counts as saved, too. Changes saved only
     * into the project, after declining to save the case, are not seen. */
    bool HasUnsavedChanges() const;

    /** \brief Timepoints can be reordered until the first lesion is prompted. */
    bool CanReorder() const;

    /** \brief Puts the timepoint \c order[i] at position \c i. */
    void Reorder(const std::vector<std::size_t>& order);

    /** \brief Adds a new last timepoint, and with it a new last pair. */
    void AppendTimepoint(DataNode* imageNode);

    /** \brief All lesions, ordered by number. */
    std::vector<LesionUID> GetLesions() const;

    unsigned int GetLesionNumber(const LesionUID& lesion) const;
    Color GetLesionColor(const LesionUID& lesion) const;

    std::optional<LesionEntry> GetEntry(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief The timepoint where the lesion was prompted. */
    std::size_t GetStart(const LesionUID& lesion) const;

    /** \brief The number of entries the lesion has after the timepoint. */
    std::size_t GetNumberOfLaterEntries(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief The lesion's mask on the timepoint differs from what its last transfer wrote.
     *
     * The voxels are read once per modification of the segmentation's group
     * image, for all lesions at once; an edit that does not mark the image
     * as modified is not seen.
     */
    bool IsEditedByHand(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Whether the entry's point lies in its current mask: the entry has a point and a mask basis, the
     *  mask is not stale, and the lesion's label holds the voxel at the point. A point outside the image is not
     *  covered. */
    bool IsPointCoveredByMask(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Whether the user accepted the lesion's mask on the timepoint as it is: the mask is current, and its
     *  voxels are still those AcceptMask() saw. */
    bool IsMaskAccepted(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Whether the current mask was accepted and its voxels changed since. */
    bool IsMaskChangedSinceAcceptance(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Whether the lesion's current mask on the timepoint has no voxels. */
    bool IsMaskEmpty(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief The smallest region of the timepoint's segmentation, in its index space, that holds every voxel of the
     *  lesion's label; none if the lesion has no label or no voxels there.
     *
     * Any voxels count, current or stale. They are read with the masks'
     * snapshots, see IsEditedByHand().
     */
    std::optional<itk::ImageRegion<3>> GetMaskRegion(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Accepts the lesion's current mask on the timepoint as its result.
     *
     * The acceptance also goes into the label's description, which DICOM SEG
     * exports as Segment Description.
     *
     * \throw mitk::LongiTrack::InvalidActionException if the entry has no current mask.
     */
    void AcceptMask(const LesionUID& lesion, std::size_t timepoint);

    /** \brief A new lesion with its point on the pair's baseline. */
    LesionUID Prompt(std::size_t pair, const Point3D& point);

    /** \brief Removes the lesion's labels on all timepoints. */
    void DeleteLesion(const LesionUID& lesion);

    /** \brief The lesions Propagate sends for the pair: confirmed on the baseline, with a missing,
     *  NoProposal, or stale Proposed entry on the follow-up.
     *
     * A NoProposal entry with a point the user set is left out: propagating
     * it again would replace that point.
     */
    std::vector<PropagationInput> GetPropagationInputs(std::size_t pair) const;

    /** \brief Whether the follow-up entry is Accepted, Absent or NotAssessable with a stale point, and the baseline
     *  entry is confirmed. */
    bool CanRepropagate(const LesionUID& lesion, std::size_t pair) const;
    PropagationInput GetRepropagationInput(const LesionUID& lesion, std::size_t pair) const;

    /** \brief Turns each outcome into a Proposed or NoProposal entry on the pair's follow-up.
     *
     * A mask computed with the entry's old point turns stale, and so do the
     * lesion's later points.
     *
     * \throw mitk::LongiTrack::SegmentationReplacedException if a segmentation
     *        of the pair, or of a later timepoint, was replaced from outside
     *        during the call.
     * \throw mitk::LongiTrack::InvalidActionException if a lesion is no longer
     *        confirmed on the pair's baseline, or another label holds its value
     *        on the follow-up.
     */
    void ApplyPropagation(std::size_t pair, const std::vector<PropagationOutcome>& outcomes);

    /** \brief Whether a decided entry waits to be verified again: it is Accepted, Absent or NotAssessable, an
     *  earlier point of the lesion changed since it was decided, and the entry before it is confirmed (Prompted and
     *  locked, or Accepted, even if that entry waits for verification itself).
     *
     * The decision was made while the lesion was looked for near the old
     * point. MarkAbsent, MarkNotAssessable and MovePoint take such an entry as
     * they take a proposal; Accept takes it only if it is Accepted, and Unskip
     * takes it if it ends the chain. Accepting it, or marking it Absent or Not
     * assessable as it is, keeps the decision. Whatever was derived from the
     * entry's point turns stale again if an earlier point changes later, so a
     * decision kept before the entry before it is verified is reopened if that
     * entry moves.
     */
    bool IsUnderReview(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Confirms a Proposed point, a NoProposal entry's point the user set, an unlocked Prompted point, or the
     *  point of an Accepted entry under review. */
    void Accept(const LesionUID& lesion, std::size_t timepoint);

    /** \brief Moves a Proposed point or an unlocked Prompted point, or sets the point of a NoProposal entry.
     *
     * For an entry under review it reopens the decision: the entry becomes
     * Proposed, or NoProposal if the backend never proposed a point, and
     * waits for Accept.
     *
     * The moved point is the user's, so it is not stale. Every mask computed
     * with the old point turns stale, and the lesion's later points wait for
     * verification again.
     */
    void MovePoint(const LesionUID& lesion, std::size_t timepoint, const Point3D& point);

    /** \brief Ends the chain with volume 0. Removes the lesion's entries on later timepoints.
     *
     * Takes a Proposed or NoProposal entry, or one under review. A mask of the
     * lesion's start computed with this point as context turns stale. */
    void MarkAbsent(const LesionUID& lesion, std::size_t timepoint);

    /** \brief Ends the chain without a statement. Removes the lesion's entries on later timepoints.
     *
     * Takes a Proposed or NoProposal entry, or one under review. A mask of the
     * lesion's start computed with this point as context turns stale. */
    void MarkNotAssessable(const LesionUID& lesion, std::size_t timepoint);

    /** \brief Reverts Absent or NotAssessable to Proposed if there is a proposal, else to NoProposal.
     *
     * A mask the lesion's start got from its own timepoint alone becomes
     * stale, because a continuing lesion's first mask is computed with the
     * follow-up as context.
     */
    void Unskip(const LesionUID& lesion, std::size_t timepoint);

    /** \brief Makes a confirmed point editable and marks what was derived from it as stale.
     *
     * An Accepted point becomes Proposed, or NoProposal if the backend never
     * proposed one; a Prompted point stays Prompted and is unlocked.
     */
    void Unlock(const LesionUID& lesion, std::size_t timepoint);

    /** \brief The lesions Segment sends for the pair: Accepted on the follow-up without a mask or with a stale one,
     *  confirmed on the baseline.
     *
     * The follow-up mask of a lesion always comes from the pair whose follow-up
     * it is. The baseline mask is computed only for a lesion that starts on the
     * pair's baseline and whose baseline mask is missing or stale: for any other
     * lesion it belongs to the previous pair.
     *
     * Such a lesion whose chain ends on the follow-up gets a request without
     * follow-up point, for its baseline mask alone.
     */
    std::vector<SegmentationRequest> GetSegmentationRequests(std::size_t pair) const;

    /** \brief Re-segments an Accepted follow-up entry, overwriting the masks the pair owns.
     *
     * For a lesion that starts on the pair's baseline and whose chain ends on
     * the follow-up, it re-segments the baseline mask from the baseline alone.
     */
    SegmentationRequest GetResegmentationRequest(const LesionUID& lesion, std::size_t pair) const;

    /** \brief Whether applying the request would overwrite a mask that was edited by hand. */
    bool WouldOverwriteManualEdits(const SegmentationRequest& request) const;

    /** \brief Transfers the masks of a request and records what they were computed from.
     *
     * The request decides which masks belong to it: a follow-up mask exactly
     * when it has a follow-up point, a baseline mask exactly when it segments
     * the baseline. A mask that changed since the request was made is kept.
     *
     * \return The timepoints whose mask was kept.
     * \throw mitk::LongiTrack::SegmentationReplacedException if a
     *        segmentation of the pair was replaced from outside during the call.
     * \throw mitk::LongiTrack::InvalidActionException if the request segments
     *        nothing, the lesion's state or a point of the request changed
     *        since, or the masks do not match the request.
     * \throw mitk::Exception if a mask cannot be transferred.
     */
    std::vector<std::size_t> ApplySegmentation(const SegmentationRequest& request, const std::optional<TimepointMask>& followup,
      const std::optional<TimepointMask>& baseline, const MaskProvenance& provenance);

    bool IsBusy() const;

    /** \brief Set by the session while a backend call runs. */
    void SetBusy(bool busy);

    /** \brief Why the case's data no longer forms the case; empty while it does. */
    QString GetInvalidReason() const;

  signals:
    /** \brief Emitted after every change of the case's timepoints or lesions, also from outside. */
    void Changed();

    /** \brief The case's data no longer forms the case. Emitted once: from within the change when a node's data is
     *  replaced, otherwise on a later pass of the event loop, where the case handles changes of its data. */
    void Invalidated(const QString& reason);

    /** \brief The case handled a change from outside in a way the user should learn about. */
    void Notice(const QString& message);

    /** \brief Emitted before Changed() when timepoints were reordered or appended,
     *  so that whatever shows a timepoint by its index can follow. */
    void TimepointsChanged();

  private:
    Case(DataStorage* storage, DataNode* taskListNode);

    SegmentationTaskList* GetTaskList() const;
    void EnsureNotBusy() const;
    void EnsureTimepoint(std::size_t timepoint) const;
    void EnsurePair(std::size_t pair) const;
    void AddTimepoint(DataNode* imageNode);
    void UpdateTaskIndices();

    /** What a timepoint's result file holds, in a form that tells whether it changed since. */
    struct ModificationStamp
    {
      itk::ModifiedTimeType Time = 0;

      /** Each group's name and label values. */
      std::vector<std::pair<std::string, MultiLabelSegmentation::LabelValueVectorType>> Groups;

      bool operator==(const ModificationStamp&) const = default;
    };

    ModificationStamp GetModificationStamp(std::size_t timepoint) const;
    void MarkSaved();

    void Observe();
    void OnNodeModified();
    void OnDataChanged();
    void ScheduleReconcile();
    void Reconcile();

    /** \throw mitk::LongiTrack::InvalidCaseException if a record cannot be read or does not match its lesion. */
    void ValidateRecords() const;

    void AdoptSegmentation(std::size_t timepoint);
    void TreatAsUnlocked(const LesionUID& lesion, std::size_t timepoint);
    /** Returns what the user should learn about it, if anything. */
    QString HandleRemovedEntry(const LesionUID& lesion, std::size_t timepoint);
    void Invalidate(const QString& reason);

    /** Emits Changed() at the end of an action of the case's own, which covers the data events it caused. */
    void NotifyChanged();

    std::set<LesionUID> GetLesionsOn(std::size_t timepoint) const;
    void RemoveLesionLabel(const LesionUID& lesion, std::size_t timepoint);

    /** Keeps the timepoint's labels, and its voxels if the write changes them, for the running undo step. */
    void SnapshotBeforeWrite(std::size_t timepoint, bool groupImage);

    /** "L<n> on TP<k>" for undo step names. */
    std::string DescribeEntry(const LesionUID& lesion, std::size_t timepoint) const;

    /** "L<n>" for messages to the user, or what is left to say of a lesion that no longer has a label. */
    std::string DescribeLesion(const LesionUID& lesion) const;

    /** Lesion numbers are not reused, also not those of lesions taken over from outside. */
    void RaiseNextLesionNumber();
    void MarkLaterEntriesAsAfterUnlock(const LesionUID& lesion, std::size_t timepoint);

    /** Writes whether the mask is accepted into the label's description, if it differs. */
    void UpdateDescription(Label* label, const LesionEntry& entry, const LesionUID& lesion, std::size_t timepoint);

    Label* FindLabel(const LesionUID& lesion, std::size_t timepoint) const;
    MaskSnapshot GetCurrentSnapshot(const LesionUID& lesion, std::size_t timepoint) const;

    /** The scan of the lesion's label value, null without voxels; scans the group image once per modification. */
    const MaskScan* FindCurrentScan(const LesionUID& lesion, std::size_t timepoint) const;

    LesionEntry GetExistingEntry(const LesionUID& lesion, std::size_t timepoint) const;
    void SetEntry(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry);
    Label* AddLesionLabel(const LesionUID& lesion, std::size_t timepoint, const LesionEntry& entry);
    void EndChain(const LesionUID& lesion, std::size_t timepoint, PointState state);

    /** \brief After the entry's point or state changed: marks every mask computed with its old point stale, its own
     *  and the start's if the start was computed with it as context, and makes the later entries wait for
     *  verification again. Writes only flags that change. */
    void MarkDerivedFromPointStale(const LesionUID& lesion, std::size_t timepoint);

    /** \brief Marks the lesion's points after the timepoint and their masks stale. */
    void MarkLaterEntriesStale(const LesionUID& lesion, std::size_t timepoint);

    void TransferAndRecord(const SegmentationRequest& request, std::size_t timepoint, const TimepointMask& mask,
      const MaskProvenance& provenance);

    /** The request with the masks it would replace as they are now. */
    SegmentationRequest WithMasksBefore(SegmentationRequest request) const;

    DataStorage::Pointer m_DataStorage;
    DataNode::Pointer m_TaskListNode;
    std::vector<DataNode::Pointer> m_ImageNodes;
    std::vector<DataNode::Pointer> m_SegmentationNodes;
    std::set<const DataNode*> m_LoadedImages;
    bool m_Busy = false;

    /** The data the case works on, in chain order. A node's data replaced from outside is taken over or makes the
     *  case invalid; until then the case reads what it holds. */
    SegmentationTaskList::Pointer m_TaskList;
    std::vector<Image::Pointer> m_Images;
    std::vector<MultiLabelSegmentation::Pointer> m_Segmentations;

    std::vector<ITKEventObserverGuard> m_Observers;
    bool m_ReconcileScheduled = false;
    bool m_ReconcileDeferred = false;
    bool m_ChangePending = false;
    bool m_Reconciling = false;
    std::set<std::size_t> m_ReplacedSegmentations;

    /** Timepoints whose voxels changed since the last reconcile. */
    std::set<std::size_t> m_VoxelsChanged;
    QString m_InvalidReason;

    /** The lesions with an entry on each timepoint, as the case left them: an entry missing now was removed from
     *  outside. */
    std::vector<std::set<LesionUID>> m_KnownEntries;

    /** Each timepoint's segmentation node and modification stamp when the case was last saved or opened, in chain order. */
    std::vector<std::pair<const DataNode*, ModificationStamp>> m_SavedState;

    struct ScanCacheEntry
    {
      itk::ModifiedTimeType GroupImageTime = 0;
      std::map<Label::PixelType, MaskScan> Scans;
    };

    mutable std::map<const MultiLabelSegmentation*, ScanCacheEntry> m_ScanCache;

    /** The snapshots of the undo step that runs, taken before each segmentation's first write. */
    struct PendingUndo;
    std::unique_ptr<PendingUndo> m_PendingUndo;

    /** The point the last undo step moved, and the stack's object event ID right after it. */
    struct LastMove
    {
      LesionUID Lesion;
      std::size_t Timepoint;
      int ObjectEventId;
    };
    std::optional<LastMove> m_LastMove;
  };
}

#endif
