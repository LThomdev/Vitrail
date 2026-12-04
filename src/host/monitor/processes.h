#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vitrail::monitor {

// All processes with the same executable name, added up (like Task Manager's grouped view).
struct ProcessGroup {
  std::wstring name;        // e.g. "msedge.exe"
  uint64_t privateBytes = 0;  // private working set, the "Memory" column in Task Manager
  int count = 0;
};

// The `limit` groups using the most memory, largest first. Processes Windows does not let a normal
// user open (some protected system processes) are left out. Takes a few milliseconds, so it is only
// called while the monitor panel is open.
std::vector<ProcessGroup> TopMemoryProcesses(size_t limit);

}  // namespace vitrail::monitor
