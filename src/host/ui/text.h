#pragma once

#include <string_view>

#include "winrt_host.h"

namespace vitrail::ui {

enum class Align { Left, Right, Center };

// Text format in the Windows 11 UI font (Segoe UI Variable, or Segoe UI where it is missing),
// single line, vertically centered, trimmed with an ellipsis.
winrt::com_ptr<IDWriteTextFormat> MakeTextFormat(float sizeDip, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL);

// Segoe Fluent Icons (Segoe MDL2 Assets where it is missing), centered both ways.
winrt::com_ptr<IDWriteTextFormat> MakeIconFormat(float sizeDip);

float MeasureText(IDWriteTextFormat* format, std::wstring_view text);

// Draws `text` inside the box (x, y, width, height), aligned horizontally, centered vertically.
void DrawTextIn(ID2D1DeviceContext* dc, IDWriteTextFormat* format, std::wstring_view text, float x, float y,
                float width, float height, ID2D1Brush* brush, Align align = Align::Left);

}  // namespace vitrail::ui
