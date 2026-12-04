#include "paths.h"

#include <knownfolders.h>
#include <shlobj.h>

namespace vitrail {

const std::wstring& DataDir() {
  static const std::wstring dir = [] {
    std::wstring d;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &p))) {
      d = p;
    }
    CoTaskMemFree(p);
    if (d.empty()) {
      wchar_t buf[MAX_PATH] = {};
      const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
      if (n > 0 && n < MAX_PATH) d.assign(buf, n);
    }
    d += L"\\Vitrail";
    CreateDirectoryW(d.c_str(), nullptr);  // fails harmlessly if it exists
    return d;
  }();
  return dir;
}

std::wstring DataFile(std::wstring_view name) {
  std::wstring path = DataDir();
  path += L'\\';
  path += name;
  return path;
}

}  // namespace vitrail
