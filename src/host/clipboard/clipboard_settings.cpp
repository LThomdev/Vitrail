#include "clipboard_settings.h"

#include <algorithm>

#include "../../shared/paths.h"

namespace vitrail::clipboard {
namespace {

constexpr char kSection[] =
    "\r\n[Clipboard]\r\n"
    "; Clipboard history (text and images): 1 = on, 0 = off. The stored history stays when it is off.\r\n"
    "Enabled=1\r\n"
    "; The clipboard button on the taskbar: 1 = shown, 0 = hotkey only\r\n"
    "Pill=1\r\n"
    "; 1 = keep images too, 0 = only text\r\n"
    "Images=1\r\n"
    "; Choosing an item: 1 = copies and pastes it, 0 = only copies it\r\n"
    "PasteOnClick=1\r\n"
    "; Items kept (10-500) and for how many days (0-365, 0 = no limit). Pinned items always stay.\r\n"
    "MaxItems=200\r\n"
    "KeepDays=30\r\n"
    "; Hotkey that opens it, default Win+Alt+V. Modifiers: add up 1 = Alt, 2 = Ctrl, 4 = Shift, 8 = Win.\r\n"
    "; HotkeyKey is a virtual key code (86 = V), 0 = no hotkey\r\n"
    "HotkeyModifiers=9\r\n"
    "HotkeyKey=86\r\n";

}  // namespace

ClipboardSettings ClipboardSettings::Load() {
  const std::wstring path = DataFile(L"settings.ini");
  const auto number = [&](const wchar_t* key, int fallback) {
    return static_cast<int>(GetPrivateProfileIntW(L"Clipboard", key, fallback, path.c_str()));
  };
  ClipboardSettings s;
  s.enabled = number(L"Enabled", 1) != 0;
  s.pill = number(L"Pill", 1) != 0;
  s.images = number(L"Images", 1) != 0;
  s.pasteOnClick = number(L"PasteOnClick", 1) != 0;
  s.maxItems = std::clamp(number(L"MaxItems", s.maxItems), 10, 500);
  s.keepDays = std::clamp(number(L"KeepDays", s.keepDays), 0, 365);
  const UINT modifiers = static_cast<UINT>(number(L"HotkeyModifiers", static_cast<int>(s.hotkeyModifiers))) &
                         (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
  const int key = number(L"HotkeyKey", static_cast<int>(s.hotkeyKey));
  if (key == 0) {
    s.hotkeyKey = 0;
  } else if ((modifiers & ~MOD_SHIFT) != 0 && key > 0 && key < 0xFF) {  // else it would steal normal typing
    s.hotkeyModifiers = modifiers;
    s.hotkeyKey = static_cast<UINT>(key);
  }
  return s;
}

void ClipboardSettings::WriteDefaultsIfMissing() {
  const std::wstring path = DataFile(L"settings.ini");
  wchar_t probe[8] = {};
  if (GetPrivateProfileSectionW(L"Clipboard", probe, 8, path.c_str()) > 0) return;
  HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, kSection, sizeof(kSection) - 1, &written, nullptr);
  CloseHandle(file);
}

}  // namespace vitrail::clipboard
