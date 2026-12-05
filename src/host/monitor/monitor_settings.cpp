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
    "Position=auto\r\n"
    "; 1 = folded: the pill shows only CPU and RAM (the arrow on the pill switches it)\r\n"
    "Folded=0\r\n";

}  // namespace

MonitorSettings MonitorSettings::Load() {
  const std::wstring path = DataFile(L"settings.ini");
  MonitorSettings s;
  s.enabled = GetPrivateProfileIntW(L"Monitor", L"Enabled", 1, path.c_str()) != 0;
  wchar_t pos[32] = {};
  GetPrivateProfileStringW(L"Monitor", L"Position", L"auto", pos, 32, path.c_str());
  if (_wcsicmp(pos, L"right") == 0) s.position = Position::Right;
  else if (_wcsicmp(pos, L"left") == 0) s.position = Position::Left;
  s.folded = GetPrivateProfileIntW(L"Monitor", L"Folded", 0, path.c_str()) != 0;
  return s;
}

void MonitorSettings::SaveFolded(bool folded) {
  WritePrivateProfileStringW(L"Monitor", L"Folded", folded ? L"1" : L"0", DataFile(L"settings.ini").c_str());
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
