#pragma once

#include <string_view>

namespace devilution {

/**
 * @brief Sends an anonymous fault report (fork version, platform, category).
 *
 * Fire and forget: a helper process posts it, so a slow or missing network can
 * never delay the game. Nothing personal is sent: no message text, paths, save
 * data or device identifiers. Only builds made with DEVILUTIONX_FAULT_REPORTS
 * report; DEVILUTIONX_NO_REPORT=1 turns it off.
 */
void ReportFault(std::string_view category);

/**
 * @brief Starts fault tracking for this run, once the settings folder is known.
 *
 * Reports an earlier run that ended without a clean exit or a report (sent on
 * this start), leaves a marker for this run and installs crash handlers
 * (Windows: unhandled exceptions and abort). Does nothing when reports are off.
 */
void StartFaultSession();

} // namespace devilution
