#include "composition.h"

#include <DispatcherQueue.h>
#include <dxgi1_3.h>

#include "../../shared/log.h"

namespace vitrail::ui {

Composition& Composition::Get() {
  static Composition* instance = new Composition();  // lives until the process exits
  return *instance;
}

Composition::Composition() {
  // Windows.UI.Composition needs a DispatcherQueue on the thread that owns the windows.
  DispatcherQueueOptions options{sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
  ABI::Windows::System::IDispatcherQueueController* controller = nullptr;
  winrt::check_hresult(CreateDispatcherQueueController(options, &controller));
  queue_ = {controller, winrt::take_ownership_from_abi};

  compositor_ = wuc::Compositor();
  D2D1_FACTORY_OPTIONS factoryOptions{};
  winrt::check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &factoryOptions,
                                         d2dFactory_.put_void()));
  winrt::check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                           reinterpret_cast<::IUnknown**>(dwrite_.put())));

  const auto device = CreateRenderingDevice();
  auto interop = compositor_.as<ABI::Windows::UI::Composition::ICompositorInterop>();
  winrt::com_ptr<ABI::Windows::UI::Composition::ICompositionGraphicsDevice> graphics;
  winrt::check_hresult(interop->CreateGraphicsDevice(device.get(), graphics.put()));
  graphics_ = graphics.as<wuc::CompositionGraphicsDevice>();
  Log(L"Composition ready.");
}

winrt::com_ptr<ID2D1Device> Composition::CreateRenderingDevice() {
  const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  winrt::com_ptr<ID3D11Device> d3d;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                                 d3d.put(), nullptr, nullptr);
  if (FAILED(hr)) {
    Log(L"No hardware Direct3D device (0x%08X); using WARP.", static_cast<unsigned>(hr));
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                           D3D11_SDK_VERSION, d3d.put(), nullptr, nullptr));
  }
  winrt::com_ptr<ID2D1Device> d2d;
  winrt::check_hresult(d2dFactory_->CreateDevice(d3d.as<IDXGIDevice>().get(), d2d.put()));
  d3d_ = d3d;
  d2d_ = d2d;
  return d2d;
}

void Composition::Trim() {
  if (!d3d_ || !d2d_) return;
  d2d_->ClearResources();
  winrt::com_ptr<ID3D11DeviceContext> context;
  d3d_->GetImmediateContext(context.put());
  context->Flush();  // Direct3D frees released objects only now
  if (const auto dxgi = d3d_.try_as<IDXGIDevice3>()) dxgi->Trim();
}

bool Composition::RecoverFromDrawError(HRESULT hr) {
  if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET && hr != D2DERR_RECREATE_TARGET) return false;
  Log(L"The graphics device was lost (0x%08X). Recreating it.", static_cast<unsigned>(hr));
  try {
    const auto device = CreateRenderingDevice();
    graphics_.as<ABI::Windows::UI::Composition::ICompositionGraphicsDeviceInterop>()->SetRenderingDevice(device.get());
  } catch (...) {
    Log(L"Recreating the graphics device failed (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
    return false;
  }
  const auto handlers = replacedHandlers_;  // a handler may unregister itself
  for (const auto& handler : handlers) handler.second();
  return true;
}

}  // namespace vitrail::ui
