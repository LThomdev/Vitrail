#pragma once

#include "../shared/common.h"

namespace vitrail {

// VitrailTap.dll and VitrailShell.dll travel inside Vitrail.exe, so the exe is all there is to install.
enum class EmbeddedDll : int { Tap = 101, Shell = 102 };  // resource IDs, see vitrail.rc.in

// Writes the DLL to %LOCALAPPDATA%\Vitrail\tap if it isn't there yet and returns its path (empty on
// failure, which is logged). The file name holds a hash of the contents, so another version still loaded
// in a Windows process never blocks an update. Copies of other versions are deleted once nothing uses them.
std::wstring ExtractDll(EmbeddedDll dll);

}  // namespace vitrail
