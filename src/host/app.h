#pragma once

#include "common.h"

namespace vitrail {

// Parses the command line, enforces a single instance and runs the host until it quits.
//   --safe   start in safe mode for this run (no shell changes)
//   --quit   ask the running copy to quit normally
//   --kill   trigger the running copy's kill switch
int RunApp(HINSTANCE instance);

}  // namespace vitrail
