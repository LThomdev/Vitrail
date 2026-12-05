#include "text.h"

#include "composition.h"

namespace vitrail::ui {
namespace {

const wchar_t* FontFamily() {
  static const wchar_t* family = [] {
    winrt::com_ptr<IDWriteFontCollection> fonts;
    Composition::Get().DWrite()->GetSystemFontCollection(fonts.put());
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (fonts && SUCCEEDED(fonts->FindFamilyName(L"Segoe UI Variable Text", &index, &exists)) && exists) {
      return L"Segoe UI Variable Text";
    }
    return L"Segoe UI";
  }();
  return family;
}

}  // namespace

winrt::com_ptr<IDWriteTextFormat> MakeTextFormat(float sizeDip, DWRITE_FONT_WEIGHT weight) {
  auto* dwrite = Composition::Get().DWrite();
  winrt::com_ptr<IDWriteTextFormat> format;
  winrt::check_hresult(dwrite->CreateTextFormat(FontFamily(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                DWRITE_FONT_STRETCH_NORMAL, sizeDip, L"", format.put()));
  format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
  winrt::com_ptr<IDWriteInlineObject> ellipsis;
  dwrite->CreateEllipsisTrimmingSign(format.get(), ellipsis.put());
  format->SetTrimming(&trimming, ellipsis.get());
  return format;
}

winrt::com_ptr<IDWriteTextFormat> MakeIconFormat(float sizeDip) {
  static const wchar_t* family = [] {
    winrt::com_ptr<IDWriteFontCollection> fonts;
    Composition::Get().DWrite()->GetSystemFontCollection(fonts.put());
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (fonts && SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &exists)) && exists) {
      return L"Segoe Fluent Icons";
    }
    return L"Segoe MDL2 Assets";
  }();
  winrt::com_ptr<IDWriteTextFormat> format;
  winrt::check_hresult(Composition::Get().DWrite()->CreateTextFormat(
      family, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sizeDip, L"",
      format.put()));
  format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  return format;
}

float MeasureText(IDWriteTextFormat* format, std::wstring_view text) {
  winrt::com_ptr<IDWriteTextLayout> layout;
  if (FAILED(Composition::Get().DWrite()->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format,
                                                           10000.0f, 100.0f, layout.put()))) {
    return 0;
  }
  DWRITE_TEXT_METRICS metrics{};
  layout->GetMetrics(&metrics);
  return metrics.widthIncludingTrailingWhitespace;
}

void DrawTextIn(ID2D1DeviceContext* dc, IDWriteTextFormat* format, std::wstring_view text, float x, float y,
                float width, float height, ID2D1Brush* brush, Align align) {
  switch (align) {
    case Align::Left: format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); break;
    case Align::Right: format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); break;
    case Align::Center: format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); break;
  }
  dc->DrawText(text.data(), static_cast<UINT32>(text.size()), format, D2D1::RectF(x, y, x + width, y + height), brush,
               D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

}  // namespace vitrail::ui
