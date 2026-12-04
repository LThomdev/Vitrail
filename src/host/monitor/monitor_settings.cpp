#include "monitor_settings.h"

#include "../../shared/paths.h"

namespace vitrail::monitor {
namespace {

constexpr char kSection[] =
    "\r\n[Monitor]\r\n"
    "; System monitor pill on the taskbar: 1 = shown, 0 = off\r\n"
    "Enabled=1\r\n"
    "; Where it sits: auto (left of the tray, or left of the app buttons if that gap is too small),\r\n"
    "; right (left of the tray only) or left (left of the app buttons only)\r\n"
    "Position=auto\r\n";

}  // namespace

MonitorSettings MonitorSettings::Load() {
  const std::wstring path = DataFile(L"settings.ini");
  MonitorSettings s;
  s.enabled = GetPrivateProfileIntW(L"Monitor", L"Enabled", 1, path.c_str()) != 0;
  wchar_t pos[32] = {};
  GetPrivateProfileStringW(L"Monitor", L"Position", L"auto", pos, 32, path.c_str());
  if (_wcsicmp(pos, L"right") == 0) s.position = Position::Right;
  else if (_wcsicmp(pos, L"left") == 0) s.position = Position::Left;
  return s;
}

void MonitorSettings::WriteDefaultsIfMissing() {
  const std::wstring path = DataFile(L"settings.ini");
  wchar_t probe[8] = {};
  if (GetPrivateProfileSectionW(L"Monitor", probe, 8, path.c_str()) > 0) return;
  HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, kSection, sizeof(kSection) - 1, &written, nullptr);
  CloseHandle(file);
}

}  // namespace vitrail::monitor
