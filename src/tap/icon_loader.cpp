#include "icon_loader.h"

#include <knownfolders.h>
#include <robuffer.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include <winrt/Windows.Storage.Streams.h>

namespace vitrail::tap {
namespace {

winrt::com_ptr<IShellItem> ItemFromPath(const std::wstring& path) {
  winrt::com_ptr<IShellItem> item;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(item.put())))) return nullptr;
  return item;
}

// "{GUID}\rest\of\path" with a known folder GUID (how the taskbar names desktop apps without an
// explicit app ID) becomes the real file path.
std::wstring ResolveKnownFolderPath(const std::wstring& id) {
  if (id.size() < 39 || id[0] != L'{' || id[37] != L'}') return {};
  GUID folder{};
  if (FAILED(CLSIDFromString(id.substr(0, 38).c_str(), &folder))) return {};
  PWSTR base = nullptr;
  if (FAILED(SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, nullptr, &base))) return {};
  std::wstring path = std::wstring(base) + id.substr(38);
  CoTaskMemFree(base);
  return path;
}

}  // namespace

std::wstring AppIdFromAutomationId(const std::wstring& automationId) {
  constexpr std::wstring_view prefix = L"Appid: ";
  if (automationId.size() <= prefix.size() || automationId.compare(0, prefix.size(), prefix) != 0) return {};
  return automationId.substr(prefix.size());
}

wuxm::ImageSource LoadAppIcon(const std::wstring& appId, int pixels) {
  if (appId.empty() || pixels <= 0) return nullptr;
  winrt::com_ptr<IShellItem> item = ItemFromPath(L"shell:AppsFolder\\" + appId);
  if (!item) {
    if (const auto path = ResolveKnownFolderPath(appId); !path.empty()) item = ItemFromPath(path);
  }
  if (!item) return nullptr;
  const auto factory = item.try_as<IShellItemImageFactory>();
  if (!factory) return nullptr;
  HBITMAP bitmap = nullptr;
  if (FAILED(factory->GetImage({pixels, pixels}, SIIGBF_ICONONLY | SIIGBF_RESIZETOFIT, &bitmap)) || !bitmap) {
    return nullptr;
  }

  BITMAP info{};
  GetObjectW(bitmap, sizeof(info), &info);
  const int w = info.bmWidth;
  const int h = std::abs(info.bmHeight);
  std::vector<uint8_t> pixelsBgra(static_cast<size_t>(w) * h * 4);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  HDC dc = GetDC(nullptr);
  const int lines = GetDIBits(dc, bitmap, 0, static_cast<UINT>(h), pixelsBgra.data(), &bi, DIB_RGB_COLORS);
  ReleaseDC(nullptr, dc);
  DeleteObject(bitmap);
  if (lines != h || w <= 0) return nullptr;

  // XAML wants premultiplied alpha. The shell usually returns straight alpha; a bitmap without any
  // alpha at all is opaque.
  bool anyAlpha = false, straight = false;
  for (size_t i = 0; i < pixelsBgra.size(); i += 4) {
    const uint8_t a = pixelsBgra[i + 3];
    if (a) anyAlpha = true;
    if (pixelsBgra[i] > a || pixelsBgra[i + 1] > a || pixelsBgra[i + 2] > a) straight = true;
  }
  for (size_t i = 0; i < pixelsBgra.size(); i += 4) {
    if (!anyAlpha) {
      pixelsBgra[i + 3] = 255;
    } else if (straight) {
      const unsigned a = pixelsBgra[i + 3];
      for (int c = 0; c < 3; ++c) pixelsBgra[i + c] = static_cast<uint8_t>((pixelsBgra[i + c] * a + 127) / 255);
    }
  }

  wuxm::Imaging::WriteableBitmap result(w, h);
  const auto buffer = result.PixelBuffer();
  uint8_t* dest = nullptr;
  if (FAILED(buffer.as<::Windows::Storage::Streams::IBufferByteAccess>()->Buffer(&dest)) || !dest) return nullptr;
  std::memcpy(dest, pixelsBgra.data(), std::min<size_t>(pixelsBgra.size(), buffer.Capacity()));
  result.Invalidate();
  return result;
}

}  // namespace vitrail::tap
