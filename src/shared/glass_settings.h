#pragma once

#include "common.h"

namespace vitrail {

// [Glass] section of settings.ini. Read by the host and by VitrailTap.dll inside explorer.
struct GlassSettings {
  enum class Blur { None, Acrylic, Gaussian };

  Blur blur = Blur::Acrylic;
  int blurAmount = 12;            // Gaussian mode only: standard deviation in pixels (1-60)
  UINT32 tint = 0x33101018;       // ARGB tint laid over the blur
  int rimLight = 30;              // opacity of the top highlight edge, percent (0-100)
  int cornerRadius = -1;          // pixels; -1 = fully rounded pill
  int inset = 4;                  // gap between the pills and the top/bottom of the taskbar, pixels
  int padding = 4;                // space between the buttons and the pill edge, pixels
  int groupGap = 24;              // buttons further apart than this get separate pills, pixels
  int magnify = 20;               // icons near the pointer grow by up to this many percent (0 = off)
  bool roundHighlights = true;    // round highlight behind buttons instead of Windows' rounded square
  bool hoverHighlight = false;    // Windows' lighter highlight while the pointer is over an app

  static GlassSettings Load();
  // Writes settings.ini with comments and defaults if it does not exist yet, and adds keys that newer
  // versions introduced to an existing [Glass] section.
  static void WriteDefaultsIfMissing();
};

}  // namespace vitrail
