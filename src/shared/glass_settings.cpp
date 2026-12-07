#include "glass_settings.h"

#include <algorithm>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "paths.h"

namespace vitrail {
namespace {

struct Ini {
  const std::wstring& path;
  const wchar_t* section;

  int Int(const wchar_t* key, int fallback, int lo, int hi) const {
    const int v = static_cast<int>(GetPrivateProfileIntW(section, key, fallback, path.c_str()));
    return std::clamp(v, lo, hi);
  }
  std::wstring String(const wchar_t* key, const wchar_t* fallback) const {
    wchar_t buf[64] = {};
    GetPrivateProfileStringW(section, key, fallback, buf, 64, path.c_str());
    return buf;
  }
  bool Has(const wchar_t* key) const {
    wchar_t probe[8] = {};
    GetPrivateProfileStringW(section, key, L"~", probe, 8, path.c_str());
    return wcscmp(probe, L"~") != 0;
  }
  void Color(const wchar_t* key, UINT32& value) const {
    GlassSettings::ParseColor(String(key, GlassSettings::FormatColor(value).c_str()), value);
  }
  void Put(const wchar_t* key, const std::wstring& value) const {
    WritePrivateProfileStringW(section, key, value.c_str(), path.c_str());
  }
  void Put(const wchar_t* key, int value) const { Put(key, std::to_wstring(value)); }
};

constexpr char kDefaults[] =
    "; Vitrail settings. Changes are applied as soon as the file is saved.\r\n"
    "\r\n"
    "[Glass]\r\n"
    "; Blur behind the pills and panels: acrylic (Windows' own blur), gaussian (Windows' blur plus extra\r\n"
    "; blur, see BlurAmount) or none. Windows' blur is the weakest available: no setting goes below it.\r\n"
    "Blur=acrylic\r\n"
    "; Extra Gaussian blur on top of Windows' blur, 1-60 (only used when Blur=gaussian, and only on\r\n"
    "; Vitrail's own pills and panels: the taskbar, Start and Quick Settings keep Windows' blur).\r\n"
    "BlurAmount=12\r\n"
    "; Tint laid over the blur, #AARRGGBB (AA = opacity)\r\n"
    "Tint=#33101018\r\n"
    "; Tint colour from: custom (the Tint colours) or accent (the Windows accent colour, with the Tint\r\n"
    "; opacity)\r\n"
    "TintSource=custom\r\n"
    "; 1 = use TintLight instead of Tint while Windows is in light mode\r\n"
    "LightTint=0\r\n"
    "TintLight=#40F3F3F3\r\n"
    "; Brightness of the light edge along the top of each pill, 0-100, and its colour (#RRGGBB)\r\n"
    "RimLight=30\r\n"
    "RimColor=#FFFFFF\r\n"
    "; Outline around each pill: width in pixels (0 = none, up to 4) and colour (#AARRGGBB)\r\n"
    "OutlineWidth=0\r\n"
    "OutlineColor=#59FFFFFF\r\n"
    "; Which parts of the taskbar are pills (fully rounded ends): 1 = pill, 0 = corners of CornerRadius.\r\n"
    "; Apps = the app buttons with Start, Widgets = the weather/Widgets button, Tray = tray and clock,\r\n"
    "; Monitor and Media = Vitrail's own pills\r\n"
    "PillApps=1\r\n"
    "PillWidgets=1\r\n"
    "PillTray=1\r\n"
    "PillMonitor=1\r\n"
    "PillMedia=1\r\n"
    "; Corner radius in pixels (0-32) of the parts that aren't pills, and of the panels\r\n"
    "CornerRadius=12\r\n"
    "; Gap above and below the pills, in pixels (the \"floating\" look)\r\n"
    "Inset=4\r\n"
    "; Space between the buttons and the pill edge, in pixels\r\n"
    "Padding=4\r\n"
    "; Buttons further apart than this many pixels get separate pills\r\n"
    "GroupGap=24\r\n"
    "; App icons near the pointer grow and pop out above the bar, like the macOS Dock.\r\n"
    "; Growth of the icon under the pointer in percent, 0-150 (100 = twice the size), 0 = off\r\n"
    "Magnify=100\r\n"
    "; Round highlight behind the active app (a circle inside the pill): 1 = on, 0 = Windows' square\r\n"
    "RoundHighlights=1\r\n"
    "; Windows' lighter highlight when the pointer is over an app: 1 = shown, 0 = hidden\r\n"
    "HoverHighlight=0\r\n"
    "; Windows' highlight behind the app whose window is in front: 1 = shown, 0 = hidden (the running\r\n"
    "; indicator under it still shows which app it is)\r\n"
    "ActiveHighlight=1\r\n"
    "; Shows which icon the pointer is on (with Magnify above 0). HoverIndicator: its running indicator\r\n"
    "; grows into a bright bar (a faint dot for apps that aren't open). HoverGlow: a soft light behind\r\n"
    "; it. 1 = on, 0 = off\r\n"
    "HoverIndicator=1\r\n"
    "HoverGlow=0\r\n"
    "; What comes up over a full-screen app when the pointer is on the bottom edge of the screen: apps (only\r\n"
    "; the app buttons), all (the whole taskbar) or off\r\n"
    "FullscreenBar=apps\r\n"
    "; The same glass on the Start menu and on Quick Settings (Win+A): 1 = on, 0 = Windows' own look\r\n"
    "StartGlass=1\r\n"
    "QuickSettingsGlass=1\r\n"
    "\r\n";

// Keys added after the first release, with their comments: inserted into an existing [Glass] section.
struct LaterKey {
  const wchar_t* key;
  const char* lines;
};
constexpr LaterKey kLaterKeys[] = {
    {L"Magnify",
     "; App icons near the pointer grow and pop out above the bar, like the macOS Dock.\r\n"
     "; Growth of the icon under the pointer in percent, 0-150 (100 = twice the size), 0 = off\r\n"
     "Magnify=100\r\n"},
    {L"RoundHighlights",
     "; Round highlight behind the active app (a circle inside the pill): 1 = on, 0 = Windows' square\r\n"
     "RoundHighlights=1\r\n"},
    {L"HoverHighlight",
     "; Windows' lighter highlight when the pointer is over an app: 1 = shown, 0 = hidden\r\n"
     "HoverHighlight=0\r\n"},
    {L"TintSource",
     "; Tint colour from: custom (the Tint colours) or accent (the Windows accent colour, with the Tint\r\n"
     "; opacity)\r\n"
     "TintSource=custom\r\n"},
    {L"LightTint",
     "; 1 = use TintLight instead of Tint while Windows is in light mode\r\n"
     "LightTint=0\r\n"
     "TintLight=#40F3F3F3\r\n"},
    {L"RimColor", "; Colour of the light edge (#RRGGBB)\r\nRimColor=#FFFFFF\r\n"},
    {L"OutlineWidth",
     "; Outline around each pill: width in pixels (0 = none, up to 4) and colour (#AARRGGBB)\r\n"
     "OutlineWidth=0\r\n"
     "OutlineColor=#59FFFFFF\r\n"},
    // {P} is 1, or 0 where an older file had a fixed CornerRadius (it applied to every part then).
    {L"PillApps",
     "; Which parts of the taskbar are pills (fully rounded ends): 1 = pill, 0 = corners of CornerRadius.\r\n"
     "; Apps = the app buttons with Start, Widgets = the weather/Widgets button, Tray = tray and clock,\r\n"
     "; Monitor and Media = Vitrail's own pills\r\n"
     "PillApps={P}\r\n"
     "PillWidgets={P}\r\n"
     "PillTray={P}\r\n"
     "PillMonitor={P}\r\n"
     "PillMedia={P}\r\n"},
    {L"StartGlass",
     "; The same glass on the Start menu and on Quick Settings (Win+A): 1 = on, 0 = Windows' own look\r\n"
     "StartGlass=1\r\n"
     "QuickSettingsGlass=1\r\n"},
    {L"ActiveHighlight",
     "; Windows' highlight behind the app whose window is in front: 1 = shown, 0 = hidden (the running\r\n"
     "; indicator under it still shows which app it is)\r\n"
     "ActiveHighlight=1\r\n"},
    {L"HoverGlow",
     "; A soft glow behind the magnified icon under the pointer (with Magnify above 0): 1 = on, 0 = off\r\n"
     "HoverGlow=0\r\n"},
    {L"HoverIndicator",
     "; The running indicator under the icon the pointer is on grows into a bright bar (a faint dot for\r\n"
     "; apps that aren't open), with Magnify above 0: 1 = on, 0 = off\r\n"
     "HoverIndicator=1\r\n"},
    {L"FullscreenBar",
     "; What comes up over a full-screen app when the pointer is on the bottom edge of the screen: apps (only\r\n"
     "; the app buttons), all (the whole taskbar) or off\r\n"
     "FullscreenBar=apps\r\n"},
};

constexpr char kOldCornerComment[] = "; Corner radius in pixels, or -1 for fully rounded pills\r\n";
constexpr char kNewCornerComment[] =
    "; Corner radius in pixels (0-32) of the parts that aren't pills, and of the panels\r\n";

void ReplaceAll(std::string& text, const std::string& from, const std::string& to) {
  for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
    text.replace(at, from.size(), to);
  }
}

// Adds the kLaterKeys that an existing settings.ini lacks, at the end of its [Glass] section.
void AddLaterKeys(const std::wstring& path) {
  std::string missing;
  for (const auto& later : kLaterKeys) {
    wchar_t probe[8] = {};
    GetPrivateProfileStringW(L"Glass", later.key, L"~", probe, 8, path.c_str());
    if (wcscmp(probe, L"~") == 0) missing += later.lines;  // got the fallback: the key is not there
  }
  if (missing.empty()) return;
  const bool pillsMissing = missing.find("{P}") != std::string::npos;
  if (pillsMissing) {
    const int corner = static_cast<int>(GetPrivateProfileIntW(L"Glass", L"CornerRadius", -1, path.c_str()));
    ReplaceAll(missing, "{P}", corner < 0 ? "1" : "0");
  }
  HANDLE file =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  std::string text(static_cast<size_t>(GetFileSize(file, nullptr)), '\0');
  DWORD read = 0;
  const BOOL ok = ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr);
  CloseHandle(file);
  if (!ok || read != text.size()) return;

  if (pillsMissing) {  // CornerRadius no longer means "pills" at -1
    ReplaceAll(text, kOldCornerComment, kNewCornerComment);
    ReplaceAll(text, "CornerRadius=-1\r\n", "CornerRadius=12\r\n");
  }
  const size_t glass = text.find("[Glass]");
  if (glass == std::string::npos) {
    text += "\r\n[Glass]\r\n" + missing;
  } else {
    // The section ends at the next line starting with '[' (or the end of the file). Step back over
    // blank lines so the new keys stay with the section, before the blank line that separates it.
    const size_t next = text.find("\n[", glass);
    size_t end = next == std::string::npos ? text.size() : next + 1;
    while (end > glass && (text[end - 1] == '\n' || text[end - 1] == '\r')) --end;
    text.insert(end, "\r\n" + missing.substr(0, missing.size() - 2));
  }
  file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  CloseHandle(file);
}

}  // namespace

GlassSettings GlassSettings::Load() { return LoadFrom(DataFile(L"settings.ini"), L"Glass"); }

GlassSettings GlassSettings::LoadFrom(const std::wstring& path, const wchar_t* section) {
  const Ini ini{path, section};
  GlassSettings s;
  const std::wstring blur = ini.String(L"Blur", L"acrylic");
  if (_wcsicmp(blur.c_str(), L"none") == 0) s.blur = Blur::None;
  else if (_wcsicmp(blur.c_str(), L"gaussian") == 0) s.blur = Blur::Gaussian;
  else s.blur = Blur::Acrylic;
  s.blurAmount = ini.Int(L"BlurAmount", s.blurAmount, 1, 60);
  s.tintSource = _wcsicmp(ini.String(L"TintSource", L"custom").c_str(), L"accent") == 0 ? TintSource::Accent
                                                                                       : TintSource::Custom;
  ini.Color(L"Tint", s.tintDark);
  s.lightTint = ini.Int(L"LightTint", 0, 0, 1) != 0;
  ini.Color(L"TintLight", s.tintLight);
  s.rimLight = ini.Int(L"RimLight", s.rimLight, 0, 100);
  ini.Color(L"RimColor", s.rimColor);
  s.rimColor |= 0xFF000000u;
  s.outlineWidth = ini.Int(L"OutlineWidth", s.outlineWidth, 0, 4);
  ini.Color(L"OutlineColor", s.outlineColor);
  // Before the per-part pill keys, CornerRadius=-1 meant "pills" and any other value applied to every
  // part. Files (and presets) without the pill keys keep their look.
  const int corner = ini.Int(L"CornerRadius", -1, -1, 64);
  s.cornerRadius = corner < 0 ? 12 : std::min(corner, 32);
  const int pillFallback = ini.Has(L"PillApps") || corner < 0 ? 1 : 0;
  s.pillApps = ini.Int(L"PillApps", pillFallback, 0, 1) != 0;
  s.pillWidgets = ini.Int(L"PillWidgets", pillFallback, 0, 1) != 0;
  s.pillTray = ini.Int(L"PillTray", pillFallback, 0, 1) != 0;
  s.pillMonitor = ini.Int(L"PillMonitor", pillFallback, 0, 1) != 0;
  s.pillMedia = ini.Int(L"PillMedia", pillFallback, 0, 1) != 0;
  s.inset = ini.Int(L"Inset", s.inset, 0, 16);
  s.padding = ini.Int(L"Padding", s.padding, 0, 24);
  s.groupGap = ini.Int(L"GroupGap", s.groupGap, 0, 400);
  s.magnify = ini.Int(L"Magnify", s.magnify, 0, 150);
  s.roundHighlights = ini.Int(L"RoundHighlights", 1, 0, 1) != 0;
  s.hoverHighlight = ini.Int(L"HoverHighlight", 0, 0, 1) != 0;
  s.activeHighlight = ini.Int(L"ActiveHighlight", 1, 0, 1) != 0;
  s.hoverGlow = ini.Int(L"HoverGlow", 0, 0, 1) != 0;
  s.hoverIndicator = ini.Int(L"HoverIndicator", 1, 0, 1) != 0;
  const std::wstring bar = ini.String(L"FullscreenBar", L"apps");
  s.fullscreenBar = _wcsicmp(bar.c_str(), L"off") == 0   ? BarOverFullscreen::Off
                    : _wcsicmp(bar.c_str(), L"all") == 0 ? BarOverFullscreen::Whole
                                                         : BarOverFullscreen::Apps;
  s.startGlass = ini.Int(L"StartGlass", 1, 0, 1) != 0;
  s.quickSettingsGlass = ini.Int(L"QuickSettingsGlass", 1, 0, 1) != 0;
  s.Resolve();
  return s;
}

namespace {

// The keys as they are written, in file order. The first kLookKeys are the appearance.
constexpr size_t kLookKeys = 19;
std::vector<std::pair<const wchar_t*, std::wstring>> Values(const GlassSettings& g) {
  using B = GlassSettings::Blur;
  return {
      {L"Blur", g.blur == B::None ? L"none" : g.blur == B::Gaussian ? L"gaussian" : L"acrylic"},
      {L"BlurAmount", std::to_wstring(g.blurAmount)},
      {L"Tint", GlassSettings::FormatColor(g.tintDark)},
      {L"TintSource", g.tintSource == GlassSettings::TintSource::Accent ? L"accent" : L"custom"},
      {L"LightTint", g.lightTint ? L"1" : L"0"},
      {L"TintLight", GlassSettings::FormatColor(g.tintLight)},
      {L"RimLight", std::to_wstring(g.rimLight)},
      {L"RimColor", L"#" + GlassSettings::FormatColor(g.rimColor).substr(3)},
      {L"OutlineWidth", std::to_wstring(g.outlineWidth)},
      {L"OutlineColor", GlassSettings::FormatColor(g.outlineColor)},
      {L"CornerRadius", std::to_wstring(g.cornerRadius)},
      {L"PillApps", g.pillApps ? L"1" : L"0"},
      {L"PillWidgets", g.pillWidgets ? L"1" : L"0"},
      {L"PillTray", g.pillTray ? L"1" : L"0"},
      {L"PillMonitor", g.pillMonitor ? L"1" : L"0"},
      {L"PillMedia", g.pillMedia ? L"1" : L"0"},
      {L"Inset", std::to_wstring(g.inset)},
      {L"Padding", std::to_wstring(g.padding)},
      {L"GroupGap", std::to_wstring(g.groupGap)},
      {L"Magnify", std::to_wstring(g.magnify)},
      {L"RoundHighlights", g.roundHighlights ? L"1" : L"0"},
      {L"HoverHighlight", g.hoverHighlight ? L"1" : L"0"},
      {L"StartGlass", g.startGlass ? L"1" : L"0"},
      {L"QuickSettingsGlass", g.quickSettingsGlass ? L"1" : L"0"},
      {L"ActiveHighlight", g.activeHighlight ? L"1" : L"0"},
      {L"HoverGlow", g.hoverGlow ? L"1" : L"0"},
      {L"HoverIndicator", g.hoverIndicator ? L"1" : L"0"},
      {L"FullscreenBar", g.fullscreenBar == BarOverFullscreen::Off     ? L"off"
                         : g.fullscreenBar == BarOverFullscreen::Whole ? L"all"
                                                                       : L"apps"},
  };
}

}  // namespace

void GlassSettings::SaveTo(const std::wstring& path, const wchar_t* section, const GlassSettings* previous,
                           bool lookOnly) const {
  const Ini ini{path, section};
  const auto now = Values(*this);
  const auto before = previous ? Values(*previous) : decltype(now){};
  const size_t count = lookOnly ? kLookKeys : now.size();
  for (size_t i = 0; i < count; ++i) {
    if (previous && before[i].second == now[i].second) continue;
    ini.Put(now[i].first, now[i].second);
  }
}

void GlassSettings::TakeLook(const GlassSettings& o) {
  blur = o.blur;
  blurAmount = o.blurAmount;
  tintSource = o.tintSource;
  tintDark = o.tintDark;
  lightTint = o.lightTint;
  tintLight = o.tintLight;
  rimLight = o.rimLight;
  rimColor = o.rimColor;
  outlineWidth = o.outlineWidth;
  outlineColor = o.outlineColor;
  cornerRadius = o.cornerRadius;
  pillApps = o.pillApps;
  pillWidgets = o.pillWidgets;
  pillTray = o.pillTray;
  pillMonitor = o.pillMonitor;
  pillMedia = o.pillMedia;
  inset = o.inset;
  padding = o.padding;
  groupGap = o.groupGap;
  Resolve();
}

void GlassSettings::Save() const { SaveTo(DataFile(L"settings.ini"), L"Glass"); }

void GlassSettings::Resolve() {
  const UINT32 base = lightTint && SystemLightTheme() ? tintLight : tintDark;
  tint = tintSource == TintSource::Accent ? (base & 0xFF000000u) | (AccentColor() & 0x00FFFFFFu) : base;
}

bool GlassSettings::SystemLightTheme() {
  DWORD value = 0, size = sizeof(value);
  return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
         value != 0;
}

UINT32 GlassSettings::AccentColor() {
  // DWM keeps it as 0xAABBGGRR.
  DWORD value = 0, size = sizeof(value);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD,
                   nullptr, &value, &size) != ERROR_SUCCESS) {
    return 0xFF0078D4;  // Windows' default blue
  }
  return 0xFF000000u | ((value & 0xFF) << 16) | (value & 0xFF00) | ((value >> 16) & 0xFF);
}

std::wstring GlassSettings::FormatColor(UINT32 argb) {
  wchar_t buf[16];
  swprintf_s(buf, L"#%08X", argb);
  return buf;
}

bool GlassSettings::ParseColor(const std::wstring& text, UINT32& out) {
  if (text.size() != 7 && text.size() != 9) return false;
  if (text[0] != L'#') return false;
  wchar_t* end = nullptr;
  const unsigned long v = wcstoul(text.c_str() + 1, &end, 16);
  if (!end || *end != L'\0') return false;
  out = text.size() == 7 ? (0xFF000000u | static_cast<UINT32>(v)) : static_cast<UINT32>(v);
  return true;
}

void GlassSettings::WriteDefaultsIfMissing() {
  const std::wstring path = DataFile(L"settings.ini");
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    AddLaterKeys(path);  // it already exists
    return;
  }
  DWORD written = 0;
  WriteFile(file, kDefaults, sizeof(kDefaults) - 1, &written, nullptr);
  CloseHandle(file);
}

}  // namespace vitrail
