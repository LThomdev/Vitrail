#pragma once

// A Gaussian blur effect description for Windows.UI.Composition, so a CompositionEffectBrush can blur
// what lies behind a pill by an adjustable amount (without needing the Win2D library).

#include <d2d1effects.h>
#include <windows.graphics.effects.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Effects.h>

namespace vitrail {

struct GaussianBlurEffect
    : winrt::implements<GaussianBlurEffect, winrt::Windows::Graphics::Effects::IGraphicsEffect,
                        winrt::Windows::Graphics::Effects::IGraphicsEffectSource,
                        ABI::Windows::Graphics::Effects::IGraphicsEffectD2D1Interop> {
  GaussianBlurEffect(float standardDeviation, winrt::Windows::Graphics::Effects::IGraphicsEffectSource source)
      : deviation_(standardDeviation), source_(std::move(source)) {}

  // IGraphicsEffect
  winrt::hstring Name() const { return name_; }
  void Name(const winrt::hstring& name) { name_ = name; }

  // IGraphicsEffectD2D1Interop
  HRESULT __stdcall GetEffectId(GUID* id) noexcept override {
    *id = CLSID_D2D1GaussianBlur;
    return S_OK;
  }

  HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR name, UINT* index,
                                            ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING*
                                                mapping) noexcept override {
    if (_wcsicmp(name, L"BlurAmount") != 0) return E_INVALIDARG;
    *index = D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION;
    *mapping = ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
    return S_OK;
  }

  HRESULT __stdcall GetPropertyCount(UINT* count) noexcept override {
    *count = 3;
    return S_OK;
  }

  HRESULT __stdcall GetProperty(UINT index, ABI::Windows::Foundation::IPropertyValue** value) noexcept override {
    *value = nullptr;
    try {
      winrt::Windows::Foundation::IInspectable boxed;
      switch (index) {
        case D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION:
          boxed = winrt::Windows::Foundation::PropertyValue::CreateSingle(deviation_);
          break;
        case D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION:
          boxed = winrt::Windows::Foundation::PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED);
          break;
        case D2D1_GAUSSIANBLUR_PROP_BORDER_MODE:
          // Hard edges: no fade to transparent at the borders of the sampled area.
          boxed = winrt::Windows::Foundation::PropertyValue::CreateUInt32(D2D1_BORDER_MODE_HARD);
          break;
        default:
          return E_INVALIDARG;
      }
      *value = reinterpret_cast<ABI::Windows::Foundation::IPropertyValue*>(
          winrt::detach_abi(boxed.as<winrt::Windows::Foundation::IPropertyValue>()));
      return S_OK;
    } catch (...) {
      return winrt::to_hresult();
    }
  }

  HRESULT __stdcall GetSource(UINT index,
                              ABI::Windows::Graphics::Effects::IGraphicsEffectSource** source) noexcept override {
    if (index != 0) return E_INVALIDARG;
    winrt::copy_to_abi(source_, *reinterpret_cast<void**>(source));
    return S_OK;
  }

  HRESULT __stdcall GetSourceCount(UINT* count) noexcept override {
    *count = 1;
    return S_OK;
  }

 private:
  winrt::hstring name_;
  float deviation_;
  winrt::Windows::Graphics::Effects::IGraphicsEffectSource source_;
};

}  // namespace vitrail
