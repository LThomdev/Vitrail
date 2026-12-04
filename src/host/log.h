#pragma once

namespace vitrail {

// Appends a timestamped line to %LOCALAPPDATA%\Vitrail\vitrail.log (UTF-8, rotated at 1 MB).
// The log never leaves this PC.
void Log(const wchar_t* format, ...);

}  // namespace vitrail
