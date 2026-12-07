#include "clip_panel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

#include "../media/draw.h"
#include "../ui/composition.h"
#include "../ui/text.h"

namespace vitrail::clipboard {
namespace {

// Layout in DIPs.
constexpr float kPad = 12.0f;
constexpr float kSearchTop = 46.0f, kSearchHeight = 32.0f;
constexpr float kListTop = kSearchTop + kSearchHeight + 8.0f;
constexpr float kListBottom = 10.0f;
constexpr float kHeadingRow = 26.0f;
constexpr float kCardPad = 10.0f;
constexpr float kCardGap = 6.0f;
constexpr float kMetaRow = 20.0f;
constexpr float kButton = 24.0f;
constexpr float kLine = 17.0f;
constexpr int kMaxLines = 3;
constexpr float kMaxImage = 96.0f;
constexpr size_t kShownText = 260;  // characters; three lines never need more
constexpr float kContentWidth = ClipPanel::kWidth - 2 * kPad - 2 * kCardPad;

// Segoe Fluent Icons.
constexpr wchar_t kGlyphSearch[] = L"\xE721";
constexpr wchar_t kGlyphPin[] = L"\xE718";
constexpr wchar_t kGlyphPinned[] = L"\xE841";
constexpr wchar_t kGlyphDelete[] = L"\xE74D";

// Runs of white space become one space, so the preview shows words rather than indentation.
std::wstring Tidy(const std::wstring& text) {
  std::wstring out;
  bool space = false;
  for (const wchar_t c : text) {
    if (std::iswspace(c) || c < 0x20) {
      space = !out.empty();
      continue;
    }
    if (space) out += L' ';
    space = false;
    out += c;
    if (out.size() >= kShownText) break;
  }
  if (!out.empty() && IS_HIGH_SURROGATE(out.back())) out.pop_back();
  return out;
}

std::wstring Number(UINT64 n) {
  std::wstring s = std::to_wstring(n);
  for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), 1, L',');
  return s;
}

std::wstring Age(UINT64 time) {
  const UINT64 now = ClipStore::Now();
  const UINT64 minutes = now > time ? (now - time) / 600000000ull : 0;
  if (minutes < 1) return L"Just now";
  if (minutes < 60) return std::to_wstring(minutes) + L" min ago";
  if (minutes < 24 * 60) return std::to_wstring(minutes / 60) + L" h ago";
  if (minutes < 48 * 60) return L"1 day ago";
  return std::to_wstring(minutes / (24 * 60)) + L" days ago";
}

std::wstring Meta(const Clip& clip) {
  std::wstring s = Age(clip.time);
  if (clip.kind == Clip::Kind::Image) {
    s += L"  \x00B7  " + std::to_wstring(clip.width) + L" \x00D7 " + std::to_wstring(clip.height);
  } else if (clip.size > kShownText) {
    s += L"  \x00B7  " + Number(clip.size) + L" characters";
  }
  return s;
}

bool Contains(const std::wstring& text, const std::wstring& query) {
  return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
                         text.data(), static_cast<int>(text.size()), query.data(), static_cast<int>(query.size()),
                         nullptr, nullptr, nullptr, 0) >= 0;
}

}  // namespace

bool ClipPanel::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Vitrail clipboard history")) return false;
  title_ = ui::MakeTextFormat(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  heading_ = ui::MakeTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  body_ = ui::MakeTextFormat(13.0f);
  small_ = ui::MakeTextFormat(11.0f);
  icons_ = ui::MakeIconFormat(13.0f);
  wrapped_ = ui::MakeTextFormat(12.5f);
  wrapped_->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);  // long links break anywhere
  wrapped_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
  wrapped_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, kLine, 13.0f);
  return true;
}

float ClipPanel::CornerRadius(float, float) const { return static_cast<float>(std::min(Glass().cornerRadius, 24)); }

void ClipPanel::Layout() {
  rows_.clear();
  total_ = 0;
  if (!store_) return;
  for (const bool pinned : {true, false}) {
    bool first = true;
    for (const auto& clip : store_->Items()) {
      if (clip.pinned != pinned) continue;
      if (!query_.empty() && (clip.kind != Clip::Kind::Text || !Contains(clip.text, query_))) continue;
      if (first) {
        first = false;
        rows_.push_back({0, pinned ? L"Pinned" : L"Recent", total_, kHeadingRow});
        total_ += kHeadingRow;
      }
      Row row;
      row.id = clip.id;
      row.top = total_;
      if (clip.kind == Clip::Kind::Image) {
        // At most its own size, so small images aren't blown up.
        const float k = std::min({1.0f, kContentWidth / clip.width, kMaxImage / clip.height});
        row.imageWidth = std::max(4.0f, clip.width * k);
        row.content = std::max(4.0f, clip.height * k);
      } else {
        row.text = Tidy(clip.text);
        winrt::com_ptr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(ui::Composition::Get().DWrite()->CreateTextLayout(row.text.data(),
                                                                       static_cast<UINT32>(row.text.size()),
                                                                       wrapped_.get(), kContentWidth, 1000, layout.put()))) {
          layout->GetMetrics(&metrics);
        }
        row.content = kLine * std::clamp(static_cast<int>(metrics.lineCount), 1, kMaxLines);
      }
      row.height = 8 + row.content + 2 + kMetaRow + 4;
      total_ += row.height + kCardGap;
      rows_.push_back(std::move(row));
    }
  }
}

float ClipPanel::DesiredHeight() {
  Layout();
  return std::clamp(kListTop + total_ + kListBottom, 220.0f, kMaxHeight);
}

void ClipPanel::Open(int x, int y, int width, int height) {
  query_.clear();
  selected_ = 0;
  hover_ = pressed_ = {};
  confirmClear_ = false;
  scroll_ = 0;
  SetBounds(x, y, width, height);
  Invalidate();
  Show(true, true);
}

void ClipPanel::Close() {
  if (!IsShown()) return;
  Show(false);
  rows_.clear();
  rows_.shrink_to_fit();
  query_.clear();
  if (onClosed) onClosed();
}

void ClipPanel::Refresh() {
  if (IsShown()) Rebuild();
}

void ClipPanel::Rebuild() {
  Layout();
  if (selected_ && std::none_of(rows_.begin(), rows_.end(), [this](const Row& r) { return r.id == selected_; })) {
    selected_ = 0;
  }
  scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, total_ - ListHeight()));
  Invalidate();
}

float ClipPanel::ListHeight() const {
  RECT client{};
  GetClientRect(hwnd(), &client);
  return client.bottom / Scale() - kListTop - kListBottom;
}

void ClipPanel::ScrollTo(float offset) {
  offset = std::clamp(offset, 0.0f, std::max(0.0f, total_ - ListHeight()));
  if (offset == scroll_) return;
  scroll_ = offset;
  Invalidate();
}

void ClipPanel::SetQuery(std::wstring query) {
  if (query == query_) return;
  query_ = std::move(query);
  scroll_ = 0;
  selected_ = 0;
  confirmClear_ = false;
  Layout();
  // While searching, Enter takes the first match.
  if (!query_.empty() && rows_.size() > 1) selected_ = rows_[1].id;
  Invalidate();
}

void ClipPanel::Select(int step) {
  std::vector<const Row*> items;
  int at = -1;
  for (const auto& row : rows_) {
    if (!row.id) continue;
    if (row.id == selected_) at = static_cast<int>(items.size());
    items.push_back(&row);
  }
  if (items.empty()) return;
  at = at < 0 ? (step > 0 ? 0 : static_cast<int>(items.size()) - 1)
              : std::clamp(at + step, 0, static_cast<int>(items.size()) - 1);
  const Row& row = *items[static_cast<size_t>(at)];
  selected_ = row.id;
  const float top = at == 0 ? 0.0f : row.top - 4, bottom = row.top + row.height + 4;
  if (top < scroll_) scroll_ = std::max(0.0f, top);
  else if (bottom > scroll_ + ListHeight()) scroll_ = std::min(bottom, total_) - ListHeight();
  Invalidate();
}

D2D1_RECT_F ClipPanel::RemoveRect(const Row& row) const {
  const float right = kWidth - kPad - 6, bottom = kListTop - scroll_ + row.top + row.height - 3;
  return D2D1::RectF(right - kButton, bottom - kButton, right, bottom);
}

D2D1_RECT_F ClipPanel::PinRect(const Row& row) const {
  D2D1_RECT_F r = RemoveRect(row);
  r.left -= kButton + 2;
  r.right -= kButton + 2;
  return r;
}

D2D1_RECT_F ClipPanel::ClearRect() const {
  const float width = confirmClear_ ? 148.0f : 60.0f;
  return D2D1::RectF(kWidth - kPad - width, 11, kWidth - kPad, 37);
}

bool ClipPanel::CanClear() const {
  return store_ && std::any_of(store_->Items().begin(), store_->Items().end(), [](const Clip& c) { return !c.pinned; });
}

ClipPanel::Target ClipPanel::HitTest(float x, float y) const {
  if (media::Inside(ClearRect(), x, y) && CanClear()) return {Part::Clear, 0};
  if (y < kListTop || y >= kListTop + ListHeight() || x < kPad || x >= kWidth - kPad) return {};
  for (const auto& row : rows_) {
    const float top = kListTop - scroll_ + row.top;
    if (!row.id || y < top || y >= top + row.height) continue;
    if (media::Inside(PinRect(row), x, y)) return {Part::Pin, row.id};
    if (media::Inside(RemoveRect(row), x, y)) return {Part::Remove, row.id};
    return {Part::Item, row.id};
  }
  return {};
}

void ClipPanel::DrawRow(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const Row& row, const Clip& clip) {
  const float top = kListTop - scroll_ + row.top;
  const bool hot = hover_.id == row.id, chosen = selected_ == row.id;
  const D2D1_ROUNDED_RECT card{D2D1::RectF(kPad, top, kWidth - kPad, top + row.height), 8, 8};
  brush->SetColor(TextPrimary(chosen ? 0.16f : hot ? 0.11f : 0.06f));
  dc->FillRoundedRectangle(card, brush);

  const float x = kPad + kCardPad, y = top + 8;
  if (clip.kind == Clip::Kind::Image) {
    const D2D1_RECT_F box = D2D1::RectF(x, y, x + row.imageWidth, y + row.content);
    if (IWICBitmapSource* image = store_->Thumbnail(clip)) {
      media::DrawImageFill(dc, image, box, std::min(5.0f, row.content / 4));
    } else {
      brush->SetColor(TextSecondary());
      ui::DrawTextIn(dc, small_.get(), L"The image file is missing", x, y, kContentWidth, 16, brush);
    }
  } else {
    brush->SetColor(TextPrimary());
    // The box is a little taller than the lines so that the last one isn't clipped, but not enough for
    // another one.
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (SUCCEEDED(ui::Composition::Get().DWrite()->CreateTextLayout(row.text.data(), static_cast<UINT32>(row.text.size()),
                                                                   wrapped_.get(), kContentWidth, row.content + 1,
                                                                   layout.put()))) {
      dc->PushAxisAlignedClip(D2D1::RectF(x, y, x + kContentWidth, y + row.content), D2D1_ANTIALIAS_MODE_ALIASED);
      dc->DrawTextLayout({x, y}, layout.get(), brush);
      dc->PopAxisAlignedClip();
    }
  }

  brush->SetColor(TextSecondary());
  const float metaTop = y + row.content + 2;
  ui::DrawTextIn(dc, small_.get(), Meta(clip), x, metaTop, kContentWidth - 2 * kButton - 4, kMetaRow, brush);

  const auto button = [&](const D2D1_RECT_F& r, Part part, const wchar_t* glyph) {
    const Target target{part, row.id};
    if (hover_ == target) {
      brush->SetColor(TextPrimary(pressed_ == target ? 0.2f : 0.12f));
      dc->FillRoundedRectangle({r, 5, 5}, brush);
    }
    brush->SetColor(TextPrimary(hover_ == target ? 1.0f : 0.7f));
    ui::DrawTextIn(dc, icons_.get(), glyph, r.left, r.top, r.right - r.left, r.bottom - r.top, brush, ui::Align::Center);
  };
  if (hot || chosen || clip.pinned) button(PinRect(row), Part::Pin, clip.pinned ? kGlyphPinned : kGlyphPin);
  if (hot || chosen) button(RemoveRect(row), Part::Remove, kGlyphDelete);
}

void ClipPanel::DrawContent(ID2D1DeviceContext* dc, float w, float h) {
  winrt::com_ptr<ID2D1SolidColorBrush> brush;
  dc->CreateSolidColorBrush(TextPrimary(), brush.put());
  ui::DrawTextIn(dc, title_.get(), L"Clipboard", kPad + 4, 12, 160, 24, brush.get());

  if (CanClear()) {
    const D2D1_RECT_F r = ClearRect();
    const bool hot = hover_.part == Part::Clear;
    brush->SetColor(TextPrimary(confirmClear_ ? (hot ? 0.24f : 0.18f) : (hot ? 0.14f : 0.07f)));
    dc->FillRoundedRectangle({r, 13, 13}, brush.get());
    brush->SetColor(TextPrimary());
    ui::DrawTextIn(dc, small_.get(), confirmClear_ ? L"Delete all unpinned?" : L"Clear", r.left, r.top, r.right - r.left,
                   r.bottom - r.top, brush.get(), ui::Align::Center);
  }

  // Search box. The panel has the keyboard, so typing goes here from the start.
  const D2D1_RECT_F box = D2D1::RectF(kPad, kSearchTop, w - kPad, kSearchTop + kSearchHeight);
  brush->SetColor(TextPrimary(0.07f));
  dc->FillRoundedRectangle({box, 8, 8}, brush.get());
  brush->SetColor(TextSecondary());
  ui::DrawTextIn(dc, icons_.get(), kGlyphSearch, box.left + 4, box.top, 28, kSearchHeight, brush.get(), ui::Align::Center);
  const float textLeft = box.left + 34, textWidth = box.right - 10 - textLeft;
  if (query_.empty()) {
    ui::DrawTextIn(dc, body_.get(), L"Type to search", textLeft, box.top, textWidth, kSearchHeight, brush.get());
  } else {
    brush->SetColor(TextPrimary());
    ui::DrawTextIn(dc, body_.get(), query_, textLeft, box.top, textWidth, kSearchHeight, brush.get());
    const float caret = textLeft + std::min(textWidth, ui::MeasureText(body_.get(), query_)) + 1;
    dc->FillRectangle(D2D1::RectF(caret, box.top + 8, caret + 1, box.bottom - 8), brush.get());
  }

  const float listHeight = h - kListTop - kListBottom;
  if (rows_.empty()) {
    brush->SetColor(TextSecondary());
    const bool searching = !query_.empty();
    ui::DrawTextIn(dc, body_.get(), searching ? L"No matches" : L"Nothing here yet", kPad, kListTop + 24, w - 2 * kPad,
                   20, brush.get(), ui::Align::Center);
    ui::DrawTextIn(dc, small_.get(), searching ? L"Search covers text, not images" : L"Text and images you copy show up here",
                   kPad, kListTop + 46, w - 2 * kPad, 18, brush.get(), ui::Align::Center);
    return;
  }

  dc->PushAxisAlignedClip(D2D1::RectF(0, kListTop, w, kListTop + listHeight), D2D1_ANTIALIAS_MODE_ALIASED);
  for (const auto& row : rows_) {
    if (row.top + row.height < scroll_ || row.top > scroll_ + listHeight) continue;
    if (!row.id) {
      brush->SetColor(TextSecondary());
      ui::DrawTextIn(dc, heading_.get(), row.heading, kPad + 4, kListTop - scroll_ + row.top, 200, kHeadingRow - 4,
                     brush.get());
    } else if (const Clip* clip = store_->Find(row.id)) {
      DrawRow(dc, brush.get(), row, *clip);
    }
  }
  dc->PopAxisAlignedClip();

  if (total_ > listHeight) {  // where in the list this is
    const float length = std::max(24.0f, listHeight * listHeight / total_);
    const float y = kListTop + (listHeight - length) * scroll_ / (total_ - listHeight);
    brush->SetColor(TextPrimary(0.3f));
    dc->FillRoundedRectangle({D2D1::RectF(w - 6, y, w - 3, y + length), 1.5f, 1.5f}, brush.get());
  }
}

LRESULT ClipPanel::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  const float x = GET_X_LPARAM(lp) / Scale(), y = GET_Y_LPARAM(lp) / Scale();
  const bool ctrl = GetKeyState(VK_CONTROL) < 0;
  switch (msg) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) Close();
      return 0;
    case WM_SYSCOMMAND:
      // Letting go of the hotkey's Alt would otherwise open a window menu that isn't there.
      if ((wp & 0xFFF0) == SC_KEYMENU) return 0;
      break;
    case WM_KEYDOWN:
      switch (wp) {
        case VK_ESCAPE:
          if (query_.empty()) Close();
          else SetQuery(L"");
          return 0;
        case VK_DOWN: Select(1); return 0;
        case VK_UP: Select(-1); return 0;
        case VK_NEXT: Select(5); return 0;
        case VK_PRIOR: Select(-5); return 0;
        case VK_RETURN:
          if (selected_ && !(lp & (1 << 30)) && onUse) onUse(selected_);
          return 0;
        case VK_DELETE: {
          const UINT64 id = selected_;
          if (!id) return 0;
          Select(1);  // keep a selection next to the removed item
          if (selected_ == id) Select(-1);
          if (selected_ == id) selected_ = 0;
          if (onRemove) onRemove(id);
          return 0;
        }
        case 'P':
          if (ctrl && selected_ && store_ && onPin) {
            if (const Clip* clip = store_->Find(selected_)) onPin(selected_, !clip->pinned);
          }
          return 0;
      }
      return 0;
    case WM_CHAR:
      if (wp == VK_BACK) {
        std::wstring q = query_;
        if (!q.empty()) q.pop_back();
        if (!q.empty() && IS_HIGH_SURROGATE(q.back())) q.pop_back();
        SetQuery(std::move(q));
      } else if (wp == 0x7F) {  // Ctrl+Backspace
        SetQuery(L"");
      } else if (wp >= 0x20 && query_.size() < 100 && !(query_.empty() && wp == L' ')) {
        SetQuery(query_ + static_cast<wchar_t>(wp));
      }
      return 0;
    case WM_MOUSEMOVE: {
      if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
      }
      const Target target = HitTest(x, y);
      if (!(target == hover_)) {
        hover_ = target;
        Invalidate();
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking_ = false;
      hover_ = pressed_ = {};
      Invalidate();
      return 0;
    case WM_LBUTTONDOWN:
      pressed_ = HitTest(x, y);
      if (confirmClear_ && pressed_.part != Part::Clear) confirmClear_ = false;
      Invalidate();
      return 0;
    case WM_LBUTTONUP: {
      const Target was = pressed_;
      pressed_ = {};
      if (was.part == Part::None || !(HitTest(x, y) == was)) {
        Invalidate();
        return 0;
      }
      switch (was.part) {
        case Part::Item:
          if (onUse) onUse(was.id);
          return 0;
        case Part::Pin:
          if (const Clip* clip = store_ ? store_->Find(was.id) : nullptr; clip && onPin) onPin(was.id, !clip->pinned);
          break;
        case Part::Remove:
          if (onRemove) onRemove(was.id);
          break;
        case Part::Clear:
          if (confirmClear_ && onClear) onClear();
          confirmClear_ = !confirmClear_;
          break;
        default:
          break;
      }
      hover_ = HitTest(x, y);  // the list moved under the pointer
      Invalidate();
      return 0;
    }
    case WM_MOUSEWHEEL: {
      ScrollTo(scroll_ - 72.0f * GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd(), &p);
      const Target target = HitTest(p.x / Scale(), p.y / Scale());
      if (!(target == hover_)) {
        hover_ = target;
        Invalidate();
      }
      return 0;
    }
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::clipboard
