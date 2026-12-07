#include "clip_capture.h"

#include <objbase.h>

#include <algorithm>
#include <cstring>
#include <thread>

namespace vitrail::clipboard {
namespace {

constexpr size_t kMaxText = 1024 * 1024;      // characters
constexpr size_t kMaxPng = 48 * 1024 * 1024;  // bytes
constexpr UINT64 kMaxPixels = 40ull * 1000 * 1000;
constexpr UINT kThumbWidth = 640, kThumbHeight = 192;  // twice the size shown, for high-DPI screens

winrt::com_ptr<IWICImagingFactory> Wic() {
  winrt::com_ptr<IWICImagingFactory> wic;
  winrt::check_hresult(
      CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())));
  return wic;
}

// The frame reads from `file`, which must stay alive and unchanged.
winrt::com_ptr<IWICBitmapFrameDecode> OpenFrame(IWICImagingFactory* wic, Bytes& file) {
  winrt::com_ptr<IWICStream> stream;
  winrt::check_hresult(wic->CreateStream(stream.put()));
  winrt::check_hresult(stream->InitializeFromMemory(file.data(), static_cast<DWORD>(file.size())));
  winrt::com_ptr<IWICBitmapDecoder> decoder;
  winrt::check_hresult(
      wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()));
  winrt::com_ptr<IWICBitmapFrameDecode> frame;
  winrt::check_hresult(decoder->GetFrame(0, frame.put()));
  return frame;
}

// Encodes a PNG; `write` fills the frame.
template <typename Fn>
Bytes EncodePng(IWICImagingFactory* wic, UINT width, UINT height, const GUID& format, Fn write) {
  winrt::com_ptr<IStream> stream;
  winrt::check_hresult(CreateStreamOnHGlobal(nullptr, TRUE, stream.put()));
  winrt::com_ptr<IWICBitmapEncoder> encoder;
  winrt::check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()));
  winrt::check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
  winrt::com_ptr<IWICBitmapFrameEncode> frame;
  winrt::check_hresult(encoder->CreateNewFrame(frame.put(), nullptr));
  winrt::check_hresult(frame->Initialize(nullptr));
  winrt::check_hresult(frame->SetSize(width, height));
  WICPixelFormatGUID actual = format;
  winrt::check_hresult(frame->SetPixelFormat(&actual));
  if (actual != format) winrt::throw_hresult(WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT);
  write(frame.get());
  winrt::check_hresult(frame->Commit());
  winrt::check_hresult(encoder->Commit());

  STATSTG stat{};
  winrt::check_hresult(stream->Stat(&stat, STATFLAG_NONAME));
  HGLOBAL memory = nullptr;
  winrt::check_hresult(GetHGlobalFromStream(stream.get(), &memory));
  const auto* p = static_cast<const BYTE*>(GlobalLock(memory));
  if (!p) winrt::throw_last_error();
  Bytes bytes(p, p + static_cast<size_t>(stat.cbSize.QuadPart));
  GlobalUnlock(memory);
  return bytes;
}

struct GdiBitmap {
  HBITMAP handle = nullptr;
  UINT width = 0, height = 0;
  ~GdiBitmap() {
    if (handle) DeleteObject(handle);
  }
};

// A copy of the clipboard's bitmap, so the clipboard can be closed before the slow part.
bool CopyBitmap(HBITMAP source, const BITMAP& info, GdiBitmap& copy) {
  HDC screen = GetDC(nullptr);
  HDC from = CreateCompatibleDC(screen), to = CreateCompatibleDC(screen);
  copy.width = static_cast<UINT>(info.bmWidth);
  copy.height = static_cast<UINT>(info.bmHeight);
  copy.handle = CreateCompatibleBitmap(screen, info.bmWidth, info.bmHeight);
  bool ok = false;
  if (from && to && copy.handle) {
    const HGDIOBJ oldFrom = SelectObject(from, source), oldTo = SelectObject(to, copy.handle);
    ok = oldFrom && oldTo && BitBlt(to, 0, 0, info.bmWidth, info.bmHeight, from, 0, 0, SRCCOPY);
    if (oldFrom) SelectObject(from, oldFrom);
    if (oldTo) SelectObject(to, oldTo);
  }
  if (from) DeleteDC(from);
  if (to) DeleteDC(to);
  ReleaseDC(nullptr, screen);
  return ok;
}

// Encoded in strips, so Vitrail never holds the whole uncompressed image.
Bytes BitmapToPng(IWICImagingFactory* wic, const GdiBitmap& bitmap) {
  const UINT width = bitmap.width, height = bitmap.height, stride = (width * 3 + 3) & ~3u;
  return EncodePng(wic, width, height, GUID_WICPixelFormat24bppBGR, [&](IWICBitmapFrameEncode* frame) {
    constexpr UINT kRows = 64;
    Bytes strip(static_cast<size_t>(stride) * kRows);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = static_cast<LONG>(height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 24;
    HDC screen = GetDC(nullptr);
    HRESULT hr = S_OK;
    for (UINT y = 0; y < height && SUCCEEDED(hr); y += kRows) {
      // GetDIBits counts lines from the bottom: read each strip bottom-up and turn it over.
      const UINT rows = std::min(kRows, height - y);
      if (GetDIBits(screen, bitmap.handle, height - y - rows, rows, strip.data(), &info, DIB_RGB_COLORS) !=
          static_cast<int>(rows)) {
        hr = E_FAIL;
        break;
      }
      for (size_t a = 0, b = rows - 1; a < b; ++a, --b) {
        std::swap_ranges(&strip[a * stride], &strip[a * stride] + stride, &strip[b * stride]);
      }
      hr = frame->WritePixels(rows, stride, stride * rows, strip.data());
    }
    ReleaseDC(nullptr, screen);
    winrt::check_hresult(hr);
  });
}

Bytes MakeThumbnail(IWICImagingFactory* wic, IWICBitmapSource* image, UINT width, UINT height) {
  const double k =
      std::min({1.0, static_cast<double>(kThumbWidth) / width, static_cast<double>(kThumbHeight) / height});
  const UINT w = std::max(1u, static_cast<UINT>(width * k)), h = std::max(1u, static_cast<UINT>(height * k));
  winrt::com_ptr<IWICBitmapScaler> scaler;
  winrt::check_hresult(wic->CreateBitmapScaler(scaler.put()));
  winrt::check_hresult(scaler->Initialize(image, w, h, WICBitmapInterpolationModeFant));
  winrt::com_ptr<IWICFormatConverter> converter;
  winrt::check_hresult(wic->CreateFormatConverter(converter.put()));
  winrt::check_hresult(converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                             nullptr, 0, WICBitmapPaletteTypeCustom));
  return EncodePng(wic, w, h, GUID_WICPixelFormat32bppBGRA, [&](IWICBitmapFrameEncode* frame) {
    winrt::check_hresult(frame->WriteSource(converter.get(), nullptr));
  });
}

// Global memory can be a little longer than what was put in it. Cut a PNG after its end marker, so the
// same image always gives the same hash.
void TrimPng(Bytes& png) {
  static constexpr BYTE kEnd[] = {'I', 'E', 'N', 'D'};
  const size_t tail = std::min<size_t>(png.size(), 4096);
  const auto it = std::find_end(png.end() - static_cast<ptrdiff_t>(tail), png.end(), std::begin(kEnd), std::end(kEnd));
  if (png.end() - it >= 8) png.erase(it + 8, png.end());  // the marker and its checksum
}

bool OpenClipboardPatiently() {
  for (int i = 0; i < 20; ++i) {
    if (OpenClipboard(nullptr)) return true;
    Sleep(25);
  }
  return false;
}

// Password managers and other apps mark what should not be recorded. These are the formats Windows
// documents for that, and the older one clipboard tools agreed on.
bool MarkedPrivate() {
  static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
  static const UINT ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
  static const UINT include = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
  if (IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(ignore)) return true;
  if (!IsClipboardFormatAvailable(include)) return false;
  HANDLE data = GetClipboardData(include);
  if (!data || GlobalSize(data) < sizeof(DWORD)) return true;  // it says something about history: be careful
  const auto* value = static_cast<const DWORD*>(GlobalLock(data));
  const bool no = !value || *value == 0;
  if (value) GlobalUnlock(data);
  return no;
}

Captured Result(Captured::What what) {
  Captured c;
  c.what = what;
  return c;
}

Captured Read(const Vault& vault, bool images) {
  using What = Captured::What;
  static const UINT pngFormat = RegisterClipboardFormatW(L"PNG");
  Captured c;
  Bytes png;
  GdiBitmap bitmap;

  if (!OpenClipboardPatiently()) return Result(What::Failed);
  {
    struct Closer {
      ~Closer() { CloseClipboard(); }
    } closer;
    if (MarkedPrivate()) return Result(What::Private);
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
      HANDLE data = GetClipboardData(CF_UNICODETEXT);
      const auto* p = data ? static_cast<const wchar_t*>(GlobalLock(data)) : nullptr;
      if (!p) return Result(What::Failed);
      const size_t length = wcsnlen(p, GlobalSize(data) / sizeof(wchar_t));
      if (length <= kMaxText) c.text.assign(p, length);
      GlobalUnlock(data);
      if (length > kMaxText) return Result(What::TooBig);
      const bool blank = c.text.find_first_not_of(L" \t\r\n\x00A0") == std::wstring::npos;
      c.what = blank ? What::Nothing : What::Text;
      return c;
    }
    if (!images) return c;
    if (IsClipboardFormatAvailable(pngFormat)) {
      HANDLE data = GetClipboardData(pngFormat);
      const auto* p = data ? static_cast<const BYTE*>(GlobalLock(data)) : nullptr;
      if (p) {
        const size_t size = GlobalSize(data);
        if (size <= kMaxPng) png.assign(p, p + size);
        GlobalUnlock(data);
        if (size > kMaxPng) return Result(What::TooBig);
        TrimPng(png);
      }
    }
    if (png.empty()) {
      if (!IsClipboardFormatAvailable(CF_BITMAP)) return c;  // files, or a format only its own app knows
      const auto source = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
      BITMAP info{};
      if (!source || !GetObjectW(source, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0) {
        return Result(What::Failed);
      }
      if (static_cast<UINT64>(info.bmWidth) * info.bmHeight > kMaxPixels) return Result(What::TooBig);
      if (!CopyBitmap(source, info, bitmap)) return Result(What::Failed);
    }
  }

  const auto wic = Wic();
  if (bitmap.handle) png = BitmapToPng(wic.get(), bitmap);
  const auto frame = OpenFrame(wic.get(), png);
  winrt::check_hresult(frame->GetSize(&c.width, &c.height));
  if (c.width == 0 || c.height == 0) return Result(What::Failed);
  if (static_cast<UINT64>(c.width) * c.height > kMaxPixels) return Result(What::TooBig);
  const Bytes thumb = MakeThumbnail(wic.get(), frame.get(), c.width, c.height);
  c.id = ClipStore::NewId();
  c.hash = HashOf(png.data(), png.size());
  c.bytes = png.size();
  if (!vault.Write(ClipStore::FileFor(c.id, L"png"), png.data(), png.size()) ||
      !vault.Write(ClipStore::FileFor(c.id, L"thumb"), thumb.data(), thumb.size())) {
    DeleteFileW(ClipStore::FileFor(c.id, L"png").c_str());
    return Result(What::Failed);
  }
  c.what = What::Image;
  return c;
}

}  // namespace

void Capture::Start(std::shared_ptr<const Vault> vault, bool images) {
  vault_ = std::move(vault);
  images_ = images;
  if (running_) {
    again_ = true;
    return;
  }
  std::thread([shared = shared_, vault = vault_, images, notify = notify_, message = message_] {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Captured result;
    try {
      result = Read(*vault, images);
    } catch (...) {
      result = Result(Captured::What::Failed);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    {
      const std::lock_guard guard(shared->lock);
      shared->result = std::move(result);
    }
    PostMessageW(notify, message, 0, 0);
  }).detach();
  running_ = true;  // only now: if there was no thread to be had, the next copy tries again
}

std::optional<Captured> Capture::Take() {
  std::optional<Captured> result;
  {
    const std::lock_guard guard(shared_->lock);
    result.swap(shared_->result);
  }
  if (!result) return result;
  running_ = false;
  if (again_) {
    again_ = false;
    Start(vault_, images_);
  }
  return result;
}

winrt::com_ptr<IWICBitmapSource> DecodeImage(Bytes& file) {
  try {
    const auto wic = Wic();
    const auto frame = OpenFrame(wic.get(), file);
    winrt::com_ptr<IWICFormatConverter> converter;
    winrt::check_hresult(wic->CreateFormatConverter(converter.put()));
    winrt::check_hresult(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                               nullptr, 0, WICBitmapPaletteTypeCustom));
    winrt::com_ptr<IWICBitmap> bitmap;
    winrt::check_hresult(wic->CreateBitmapFromSource(converter.get(), WICBitmapCacheOnLoad, bitmap.put()));
    return bitmap;
  } catch (...) {
    return nullptr;
  }
}

HGLOBAL ImageToDib(Bytes& png) {
  HGLOBAL memory = nullptr;
  try {
    const auto wic = Wic();
    const auto frame = OpenFrame(wic.get(), png);
    winrt::com_ptr<IWICFormatConverter> converter;
    winrt::check_hresult(wic->CreateFormatConverter(converter.put()));
    winrt::check_hresult(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                               nullptr, 0, WICBitmapPaletteTypeCustom));
    UINT width = 0, height = 0;
    winrt::check_hresult(converter->GetSize(&width, &height));
    const size_t stride = (static_cast<size_t>(width) * 3 + 3) & ~size_t{3};
    memory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + stride * height);
    auto* base = memory ? static_cast<BYTE*>(GlobalLock(memory)) : nullptr;
    if (!base) winrt::throw_last_error();
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = static_cast<LONG>(width);
    header.biHeight = static_cast<LONG>(height);  // bottom-up, which every app understands
    header.biPlanes = 1;
    header.biBitCount = 24;
    header.biSizeImage = static_cast<DWORD>(stride * height);
    memcpy(base, &header, sizeof(header));
    Bytes row(static_cast<size_t>(width) * 4);
    HRESULT hr = S_OK;
    for (UINT y = 0; y < height && SUCCEEDED(hr); ++y) {
      const WICRect line{0, static_cast<INT>(y), static_cast<INT>(width), 1};
      hr = converter->CopyPixels(&line, width * 4, width * 4, row.data());
      BYTE* out = base + sizeof(header) + stride * (height - 1 - y);
      for (size_t x = 0; x < width; ++x) {
        const BYTE* p = &row[x * 4];
        const int white = 255 - p[3];
        for (size_t i = 0; i < 3; ++i) out[x * 3 + i] = static_cast<BYTE>(std::min(255, p[i] + white));
      }
    }
    GlobalUnlock(memory);
    winrt::check_hresult(hr);
    return memory;
  } catch (...) {
    if (memory) GlobalFree(memory);
    return nullptr;
  }
}

}  // namespace vitrail::clipboard
