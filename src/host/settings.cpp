#include "settings.h"

#include "log.h"
#include "paths.h"

namespace vitrail {
namespace {

constexpr UINT kAllowedModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN;

const std::wstring& IniPath() {
  static const std::wstring path = DataFile(L"settings.ini");
  return path;
}

UINT ReadUInt(const wchar_t* section, const wchar_t* key, UINT fallback) {
  return GetPrivateProfileIntW(section, key, static_cast<INT>(fallback), IniPath().c_str());
}

void WriteUInt(const wchar_t* section, const wchar_t* key, UINT value) {
  WritePrivateProfileStringW(section, key, std::to_wstring(value).c_str(), IniPath().c_str());
}

}  // namespace

Settings Settings::Load() {
  Settings s;
  s.safeMode = ReadUInt(L"General", L"SafeMode", 0) != 0;
  s.startWithWindows = ReadUInt(L"General", L"StartWithWindows", 1) != 0;
  s.startInTray = ReadUInt(L"General", L"StartInTray", 1) != 0;

  const UINT mods = ReadUInt(L"KillSwitch", L"Modifiers", s.killModifiers) & kAllowedModifiers;
  const UINT key = ReadUInt(L"KillSwitch", L"VirtualKey", s.killKey);
  // A hotkey needs at least one modifier and a real key, or it would steal normal typing.
  if (mods != 0 && key > 0 && key < 0xFF) {
    s.killModifiers = mods;
    s.killKey = key;
  }
  return s;
}

namespace {

constexpr int kMaxRestarts = 2;
constexpr ULONGLONG kRestartWindowSeconds = 300;

ULONGLONG NowSeconds() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  return ((static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000000ULL;
}

}  // namespace

bool RecordExplorerRestart() {
  wchar_t buf[512] = {};
  GetPrivateProfileStringW(L"CrashGuard", L"Restarts", L"", buf, 512, IniPath().c_str());
  const ULONGLONG now = NowSeconds();
  std::wstring kept;
  int count = 1;  // this restart
  for (wchar_t* context = nullptr, *tok = wcstok_s(buf, L",", &context); tok; tok = wcstok_s(nullptr, L",", &context)) {
    const ULONGLONG t = _wcstoui64(tok, nullptr, 10);
    if (t != 0 && t <= now && now - t < kRestartWindowSeconds) {
      kept += std::to_wstring(t) + L",";
      ++count;
    }
  }
  kept += std::to_wstring(now);
  WritePrivateProfileStringW(L"CrashGuard", L"Restarts", kept.c_str(), IniPath().c_str());
  return count >= kMaxRestarts;
}

void ApplyStartWithWindows(bool on) {
  constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key,
                      nullptr) != ERROR_SUCCESS) {
    return;
  }
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const std::wstring wanted = std::wstring(L"\"") + exe + L"\"";
  wchar_t current[MAX_PATH + 8] = {};
  DWORD size = sizeof(current) - sizeof(wchar_t);
  const bool present =
      RegQueryValueExW(key, kAppName, nullptr, nullptr, reinterpret_cast<BYTE*>(current), &size) == ERROR_SUCCESS;
  if (on && (!present || _wcsicmp(current, wanted.c_str()) != 0)) {
    RegSetValueExW(key, kAppName, 0, REG_SZ, reinterpret_cast<const BYTE*>(wanted.c_str()),
                   static_cast<DWORD>((wanted.size() + 1) * sizeof(wchar_t)));
    Log(L"Start with Windows: on (%s).", wanted.c_str());
  } else if (!on && present) {
    RegDeleteValueW(key, kAppName);
    Log(L"Start with Windows: off.");
  }
  RegCloseKey(key);
}

void ResetExplorerRestarts() {
  WritePrivateProfileStringW(L"CrashGuard", L"Restarts", L"", IniPath().c_str());
}

void Settings::Save() const {
  WriteUInt(L"General", L"SafeMode", safeMode ? 1 : 0);
  WriteUInt(L"KillSwitch", L"Modifiers", killModifiers);
  WriteUInt(L"KillSwitch", L"VirtualKey", killKey);
}

}  // namespace vitrail
