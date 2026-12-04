#pragma once

#include "common.h"

namespace vitrail {

// Draws Vitrail's icon (a rounded glass tile split into four tinted panes) at the given pixel size.
// The caller owns the returned icon and frees it with DestroyIcon.
HICON CreateAppIcon(int size);

}  // namespace vitrail
