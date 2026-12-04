#pragma once

namespace vitrail {

// Chooses the log file name inside %LOCALAPPDATA%\Vitrail. Default "vitrail.log".
// Call once at startup, before the first Log().
void SetLogFileName(const wchar_t* name);

// Appends a timestamped line to the log (UTF-8, rotated at 1 MB). The log never leaves this PC.
void Log(const wchar_t* format, ...);

}  // namespace vitrail
