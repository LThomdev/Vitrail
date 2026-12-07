#pragma once

#include <functional>
#include <vector>

#include "../ui/glass_window.h"
#include "clip_store.h"

namespace vitrail::clipboard {

// The history panel: pinned items, then recent ones, newest first. Type to search, click or press Enter to
// use an item. Nothing runs while it is closed, and it redraws only when something changes.
class ClipPanel : public ui::GlassWindow {
 public:
  bool Create();

  static constexpr float kWidth = 360.0f;
  static constexpr float kMaxHeight = 560.0f;
  // Height in DIPs for the whole history, up to kMaxHeight.
  float DesiredHeight();

  void SetStore(ClipStore* store) { store_ = store; }
  // Call DesiredHeight() first: it lays the list out.
  void Open(int x, int y, int width, int height);
  void Close();
  // The history changed.
  void Refresh();

  std::function<void()> onClosed;
  std::function<void(UINT64 id)> onUse, onRemove;
  std::function<void(UINT64 id, bool pinned)> onPin;
  std::function<void()> onClear;

 protected:
  float CornerRadius(float widthDip, float heightDip) const override;
  bool Popup() const override { return true; }
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  struct Row {  // a heading (id 0) or an item, placed from the top of the list
    UINT64 id = 0;
    const wchar_t* heading = nullptr;
    float top = 0, height = 0;
    float content = 0;        // height of the text or image
    float imageWidth = 0;
    std::wstring text;        // shown text, with line breaks and runs of spaces tidied
  };
  enum class Part { None, Item, Pin, Remove, Clear };
  struct Target {
    Part part = Part::None;
    UINT64 id = 0;
    bool operator==(const Target&) const = default;
  };

  void Rebuild();
  void Layout();  // rows_ from the store and the search
  Target HitTest(float x, float y) const;
  float ListHeight() const;
  void ScrollTo(float offset);
  void Select(int step);
  void SetQuery(std::wstring query);
  D2D1_RECT_F PinRect(const Row& row) const;
  D2D1_RECT_F RemoveRect(const Row& row) const;
  D2D1_RECT_F ClearRect() const;
  bool CanClear() const;  // there is something unpinned, so the Clear button shows
  void DrawRow(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const Row& row, const Clip& clip);

  ClipStore* store_ = nullptr;
  winrt::com_ptr<IDWriteTextFormat> title_, body_, wrapped_, small_, heading_, icons_;
  std::vector<Row> rows_;
  float total_ = 0;   // height of all rows
  float scroll_ = 0;
  std::wstring query_;
  UINT64 selected_ = 0;
  Target hover_, pressed_;
  bool confirmClear_ = false;  // the next click on Clear does it
  bool tracking_ = false;
};

}  // namespace vitrail::clipboard
