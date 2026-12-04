#include "processes.h"

#include "../../shared/common.h"

#include <psapi.h>

#include <algorithm>
#include <unordered_map>

namespace vitrail::monitor {

std::vector<ProcessGroup> TopMemoryProcesses(size_t limit) {
  std::vector<DWORD> pids(1024);
  DWORD bytes = 0;
  for (;;) {
    if (!EnumProcesses(pids.data(), static_cast<DWORD>(pids.size() * sizeof(DWORD)), &bytes)) return {};
    if (bytes < pids.size() * sizeof(DWORD)) break;
    pids.resize(pids.size() * 2);
  }
  pids.resize(bytes / sizeof(DWORD));

  std::unordered_map<std::wstring, ProcessGroup> groups;
  for (const DWORD pid : pids) {
    if (pid == 0) continue;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) continue;
    PROCESS_MEMORY_COUNTERS_EX2 counters{};
    counters.cb = sizeof(counters);
    wchar_t path[MAX_PATH];
    DWORD length = MAX_PATH;
    if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) &&
        QueryFullProcessImageNameW(process, 0, path, &length)) {
      const wchar_t* slash = wcsrchr(path, L'\\');
      std::wstring name = slash ? slash + 1 : path;
      std::wstring key = name;
      std::transform(key.begin(), key.end(), key.begin(), towlower);
      auto& group = groups[key];
      if (group.name.empty()) group.name = std::move(name);
      group.privateBytes += counters.PrivateWorkingSetSize;
      ++group.count;
    }
    CloseHandle(process);
  }

  std::vector<ProcessGroup> result;
  result.reserve(groups.size());
  for (auto& [key, group] : groups) result.push_back(std::move(group));
  const size_t n = std::min(limit, result.size());
  std::partial_sort(result.begin(), result.begin() + n, result.end(),
                    [](const ProcessGroup& a, const ProcessGroup& b) { return a.privateBytes > b.privateBytes; });
  result.resize(n);
  return result;
}

}  // namespace vitrail::monitor
