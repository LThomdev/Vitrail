#pragma once

#include <functional>
#include <vector>

#include "../ui/glass_window.h"
#include "processes.h"
#include "sampler.h"

namespace vitrail::monitor {

// The panel that opens from the monitor pill: 60-second charts for CPU, memory, GPU, disk and network,
// and the processes using the most memory. Processes are only queried while the panel is open.
class MonitorPanel : public ui::GlassWindow {
 public:
  ~MonitorPanel() override;
  bool Create();

  static constexpr float kWidth = 340.0f;
  static float Height();

  // Shows and activates the panel at these physical-pixel bounds.
  void Open(int x, int y, int width, int height, History history);
  void Close();
  // Call once a second while open.
  void SetHistory(History history);

  std::function<void()> onClosed;

 protected:
  float CornerRadius(float widthDip, float heightDip) const override;
  bool Popup() const override { return true; }
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  struct Series {
    std::vector<float> values;  // oldest first; negative = no data
    D2D1_COLOR_F color;
  };
  void QueryProcesses();
  static VOID CALLBACK ProcessWork(PTP_CALLBACK_INSTANCE, PVOID context, PTP_WORK);
  void DrawChart(ID2D1DeviceContext* dc, const D2D1_RECT_F& box, const Series* series, int count, float maxValue,
                 int chartIndex);
  void UpdateHover(float xDip, float yDip);

  History history_;
  std::vector<ProcessGroup> processes_;
  bool processesLoaded_ = false;
  SRWLOCK lock_ = SRWLOCK_INIT;  // guards pending_
  std::vector<ProcessGroup> pending_;
  bool pendingReady_ = false;
  PTP_WORK work_ = nullptr;
  volatile LONG querying_ = 0;

  winrt::com_ptr<IDWriteTextFormat> title_, heading_, body_, small_;
  D2D1_RECT_F chartBoxes_[5]{};
  int hoverChart_ = -1;
  int hoverIndex_ = -1;  // index into history_.samples
  bool tracking_ = false;
};

}  // namespace vitrail::monitor
