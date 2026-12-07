#pragma once

#include <functional>
#include <vector>

#include "winrt_host.h"

namespace vitrail::ui {

// The composition and drawing devices shared by all of Vitrail's windows. Lives on the UI thread and is
// created on first use, so nothing is loaded while no widget is shown.
class Composition {
 public:
  static Composition& Get();

  wuc::Compositor Compositor() const { return compositor_; }
  wuc::CompositionGraphicsDevice GraphicsDevice() const { return graphics_; }
  ID2D1Factory1* D2D() const { return d2dFactory_.get(); }
  IDWriteFactory* DWrite() const { return dwrite_.get(); }

  // Call when drawing failed. Recreates the Direct3D/Direct2D devices if the GPU was reset or removed
  // and returns true if the caller should redraw.
  bool RecoverFromDrawError(HRESULT hr);

  // Gives back the memory Direct2D and the graphics driver keep from earlier drawing. They get it again
  // when needed, so this is for when something large has just gone (a panel closed).
  void Trim();

  // Called after the rendering device was replaced, so every window can redraw its content.
  int OnDeviceReplaced(std::function<void()> handler) {
    replacedHandlers_.push_back({++lastToken_, std::move(handler)});
    return lastToken_;
  }
  void RemoveDeviceReplaced(int token) {
    std::erase_if(replacedHandlers_, [token](const auto& h) { return h.first == token; });
  }

 private:
  Composition();
  winrt::com_ptr<ID2D1Device> CreateRenderingDevice();

  winrt::Windows::System::DispatcherQueueController queue_{nullptr};
  wuc::Compositor compositor_{nullptr};
  wuc::CompositionGraphicsDevice graphics_{nullptr};
  winrt::com_ptr<ID3D11Device> d3d_;
  winrt::com_ptr<ID2D1Device> d2d_;
  winrt::com_ptr<ID2D1Factory1> d2dFactory_;
  winrt::com_ptr<IDWriteFactory> dwrite_;
  std::vector<std::pair<int, std::function<void()>>> replacedHandlers_;
  int lastToken_ = 0;
};

}  // namespace vitrail::ui
