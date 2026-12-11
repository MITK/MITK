# Applied as part of the PATCH_COMMAND of the sentry external project.
#
# Without offline caching, sentry prunes Crashpad's report database at every
# sentry_init() to the reports of the last two days and to 8 MB in total.
# Crashpad then deletes the dump only, not the files MITK keeps with it. The
# crash-dump facility bounds the number of dumps itself (maxDumpsPerKind) and
# lets the user keep dumps for later, so this removes sentry's pruning. Its
# CleanDatabase() call stays: it only clears up stale lock files, unfinished
# reports and orphaned metadata and attachments.
#
# SENTRY_CRASHPAD_BACKEND must be the absolute path to
# <sentry-source>/src/backends/sentry_backend_crashpad.cpp.

if(NOT DEFINED SENTRY_CRASHPAD_BACKEND)
  message(FATAL_ERROR "[MITK] SENTRY_CRASHPAD_BACKEND not set")
endif()

if(NOT EXISTS "${SENTRY_CRASHPAD_BACKEND}")
  message(FATAL_ERROR "[MITK] sentry crashpad backend not found: ${SENTRY_CRASHPAD_BACKEND}")
endif()

file(READ "${SENTRY_CRASHPAD_BACKEND}" contents)

# Our own marker doubles as the idempotency signal: re-running the patch step
# (clean rebuilds re-run it) must be a no-op rather than a second rewrite.
if(contents MATCHES "\\[MITK\\] no report pruning")
  message(STATUS "[MITK] sentry report pruning already patched out")
  return()
endif()

set(orig "${contents}")

# The condition stays constructed, so that the variables it is built from
# remain in use and no compiler warns about them.
string(REPLACE
  "    crashpad::PruneCrashReportDatabase(data->db, &condition);"
  "    static_cast<void>(condition); // [MITK] no report pruning"
  contents "${contents}")

# A sentry bump can move this anchor. Fail loudly at configure rather than
# silently keeping the pruning, which would only resurface as dumps that
# disappear after two days.
if(contents STREQUAL orig)
  message(FATAL_ERROR
    "[MITK] sentry report-pruning patch matched nothing. sentry likely "
    "changed - update CMakeExternals/PatchSentryPruning.cmake to match "
    "src/backends/sentry_backend_crashpad.cpp.")
endif()

file(WRITE "${SENTRY_CRASHPAD_BACKEND}" "${contents}")
message(STATUS "[MITK] sentry report pruning patched out")
