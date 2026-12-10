/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitknnInteractiveModel_h
#define mitknnInteractiveModel_h

#include <MitkPythonSegmentationUIExports.h>

#include <string>
#include <vector>

class QWidget;

namespace mitk
{
  namespace nnInteractive
  {
    /** \brief A model checkpoint entry as reported by nnInteractive's model
     *         management.
     *
     * \sa ListModels()
     */
    struct ModelInfo
    {
      std::string Id;          /**< \brief Model id, e.g. "nnInteractive_v1.0". */
      std::string DisplayName; /**< \brief Human-readable name (falls back to Id). */
      bool IsDefault = false;  /**< \brief Whether this is the manifest's recommended default. */
      bool Downloaded = false; /**< \brief Whether the checkpoint is already available locally. */
    };

    /** \brief Outcome of comparing the checkpoint in use against the library's
     *         recommended default.
     *
     * \sa CheckModelUpdate()
     */
    enum class ModelUpdateStatus
    {
      Unknown,        /**< \brief Could not determine (offline, no model management, or empty list). */
      UpToDate,       /**< \brief The checkpoint in use is the recommended default. */
      UpdateAvailable /**< \brief A different checkpoint is now recommended as the default. */
    };

    /** \brief Result of CheckModelUpdate(). */
    struct ModelCheckResult
    {
      ModelUpdateStatus Status = ModelUpdateStatus::Unknown;
      std::string CurrentId;     /**< \brief The model id that a session uses (the selection when the status is unknown). */
      std::string RecommendedId; /**< \brief The manifest's default model id (empty when unknown). */
    };

    /** \brief Outcome of a ListModels() query, distinguishing an empty manifest
     *         from a hard failure.
     */
    enum class ModelListStatus
    {
      Ok,     /**< \brief The query ran and returned at least one model. */
      Empty,  /**< \brief The query ran but the manifest contains no models. */
      Failed  /**< \brief The query could not run (no environment, offline, no model management). */
    };

    /** \brief Lists the model checkpoints known to nnInteractive's model management.
     *
     * Runs \c nnInteractive.model_management.list_models() in a short-lived
     * subprocess driven by the virtual environment's own Python interpreter,
     * rather than the embedded interpreter. This keeps model management (and its
     * transitive native dependencies, e.g. PyYAML) out of the host process, so it
     * never maps libraries from the virtual environment that would block a later
     * in-place update on Windows. The call refreshes the model manifest from
     * Hugging Face (remote-first, with an offline cache fallback).
     *
     * Returns an empty list when the virtual environment or its interpreter is
     * missing, model management is unavailable (a client-only install), or the
     * query fails, so callers can treat "no models" as "fall back to free-text
     * entry". Pass \p status to tell a genuinely empty manifest (Empty) apart
     * from a failure to query at all (Failed); both yield an empty list.
     *
     * While it runs, a modal progress dialog parented to \p parent keeps the UI
     * responsive and lets the user cancel (a cancel is reported as Failed).
     *
     * \param[in] venvName The nnInteractive virtual environment to query.
     * \param[out] status Optional; set to Ok, Empty, or Failed (may be nullptr).
     * \param[in] parent Widget the modal progress dialog is parented to (may be nullptr).
     *
     * \return The known model checkpoints (possibly empty).
     */
    MITKPYTHONSEGMENTATIONUI_EXPORT std::vector<ModelInfo> ListModels(const std::string& venvName, ModelListStatus* status = nullptr, QWidget* parent = nullptr);

    /** \brief Checks whether a checkpoint newer than the one in use is recommended.
     *
     * Compares the checkpoint that a session uses against the recommended default
     * of ListModels(): the result is UpdateAvailable when they differ, UpToDate
     * when they match, and Unknown on any failure (offline, no model management).
     * It deliberately does not parse version suffixes; "newer" means "the library
     * now recommends a different default checkpoint".
     *
     * A session uses \p selectedModelId. Without a selection it uses the
     * recommended default, but keeps to a checkpoint that is on disk while the
     * recommended one is not: a session start downloads no newly recommended
     * checkpoint that the user has not accepted. So the result is UpdateAvailable
     * for such a user as well.
     *
     * While it runs, a modal progress dialog parented to \p parent keeps the UI
     * responsive and lets the user cancel (a cancel is reported as Unknown).
     *
     * \param[in] venvName The nnInteractive virtual environment to query.
     * \param[in] selectedModelId The model id currently configured (may be empty).
     * \param[in] parent Widget the modal progress dialog is parented to (may be nullptr).
     *
     * \return A ModelCheckResult; Status is Unknown when it could not be determined
     *         (the caller should then not prompt).
     *
     * \sa ModelUpdateStatus
     */
    MITKPYTHONSEGMENTATIONUI_EXPORT ModelCheckResult CheckModelUpdate(const std::string& venvName, const std::string& selectedModelId, QWidget* parent = nullptr);
  }
}

#endif
