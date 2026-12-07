#pragma once

#include <string>

#include "common.h"

namespace vitrail {

// [Glass] section of settings.ini. Read by the host, by the settings window and by VitrailTap.dll
// inside explorer.
struct GlassSettings {
  enum class Blur { None, Acrylic, Gaussian };
  enum class TintSource { Custom, Accent };

  Blur blur = Blur::Acrylic;
  int blurAmount = 12;            // Gaussian mode only: standard deviation in pixels (1-60)
  TintSource tintSource = TintSource::Custom;  // Accent: the Windows accent colour, with the tints' opacity
  UINT32 tintDark = 0x33101018;   // ARGB tint laid over the blur ("Tint"; in light mode too unless lightTint)
  bool lightTint = false;         // use tintLight while Windows is in light mode
  UINT32 tintLight = 0x40F3F3F3;  // ARGB tint for light mode
  int rimLight = 30;              // opacity of the top highlight edge, percent (0-100)
  UINT32 rimColor = 0xFFFFFFFF;   // its colour (RGB; the alpha byte is ignored)
  int outlineWidth = 0;           // border around each pill, pixels (0 = none)
  UINT32 outlineColor = 0x59FFFFFF;  // ARGB
  int cornerRadius = 12;          // pixels (0-32), for every part that isn't a pill, and the panels
  // Which parts are pills (fully rounded ends); the others get cornerRadius.
  bool pillApps = true;           // the app buttons (with Start)
  bool pillWidgets = true;        // the Widgets button
  bool pillTray = true;           // the tray and clock
  bool pillMonitor = true;        // Vitrail's system monitor pill
  bool pillMedia = true;          // Vitrail's media pill
  int inset = 4;                  // gap between the pills and the top/bottom of the taskbar, pixels
  int padding = 4;                // space between the buttons and the pill edge, pixels
  int groupGap = 24;              // buttons further apart than this get separate pills, pixels
  int magnify = 100;              // Dock magnify: hovered icon grows by this many percent (0 = off)
  bool roundHighlights = true;    // round highlight behind buttons instead of Windows' rounded square
  bool hoverHighlight = false;    // Windows' lighter highlight while the pointer is over an app
  bool activeHighlight = true;    // Windows' highlight behind the app whose window is in front
  bool hoverGlow = false;         // soft light behind the magnified icon under the pointer (needs magnify)
  bool hoverIndicator = true;     // the hovered app's running indicator grows into a bar (needs magnify)
  BarOverFullscreen fullscreenBar = BarOverFullscreen::Apps;  // what the bottom edge brings up there
  bool startGlass = true;         // the same glass on the Start menu
  bool quickSettingsGlass = true; // and on Quick Settings (Win+A)

  // Resolved by Load (and Resolve) from the above, the Windows theme and the accent colour: the tint to
  // draw right now. Renderers use only this.
  UINT32 tint = 0x33101018;

  bool operator==(const GlassSettings&) const = default;

  static GlassSettings Load();
  // The [Glass] keys of any ini file and section (the settings window keeps presets this way).
  static GlassSettings LoadFrom(const std::wstring& path, const wchar_t* section);
  // Writes the keys, all of them or only those that differ from `previous`. lookOnly: just the
  // appearance (blur, colours, rim, outline, shape), not magnify or the highlight options.
  void SaveTo(const std::wstring& path, const wchar_t* section, const GlassSettings* previous = nullptr,
              bool lookOnly = false) const;
  void Save() const;  // to settings.ini
  // Takes the appearance from `other` (what lookOnly saves), keeping magnify and the highlights.
  void TakeLook(const GlassSettings& other);
  // Recomputes `tint` for the current Windows theme and accent colour.
  void Resolve();

  // Writes settings.ini with comments and defaults if it does not exist yet, and adds keys that newer
  // versions introduced to an existing [Glass] section.
  static void WriteDefaultsIfMissing();

  // Windows' current choices. The taskbar follows the "system" (not the app) light/dark mode.
  static bool SystemLightTheme();
  static UINT32 AccentColor();  // opaque ARGB

  static std::wstring FormatColor(UINT32 argb);  // #AARRGGBB
  static bool ParseColor(const std::wstring& text, UINT32& out);  // #AARRGGBB or #RRGGBB
};

}  // namespace vitrail
