// Writes Vitrail's icon to an .ico file, drawn by the same code as the tray icon (icon.cpp). Run it again
// after changing that code:  build\Release\make_icon.exe src\host\vitrail.ico
#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../host/icon.h"

namespace {

using Bytes = std::vector<BYTE>;

template <typename T>
void Put(Bytes& out, const T& value) {
  const auto* p = reinterpret_cast<const BYTE*>(&value);
  out.insert(out.end(), p, p + sizeof(value));
}

// The icon's pixels, top row first. Files hold colours that aren't multiplied by their alpha.
Bytes Pixels(int size) {
  Bytes pixels(static_cast<size_t>(size) * size * 4);
  HICON icon = vitrail::CreateAppIcon(size);
  ICONINFO info{};
  if (!icon || !GetIconInfo(icon, &info)) return {};
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB};
  HDC screen = GetDC(nullptr);
  const int rows = GetDIBits(screen, info.hbmColor, 0, size, pixels.data(), &bi, DIB_RGB_COLORS);
  ReleaseDC(nullptr, screen);
  DeleteObject(info.hbmColor);
  DeleteObject(info.hbmMask);
  DestroyIcon(icon);
  if (rows != size) return {};
  for (size_t i = 0; i < pixels.size(); i += 4) {
    const int a = pixels[i + 3];
    for (size_t c = 0; a && c < 3; ++c) pixels[i + c] = static_cast<BYTE>(std::min(255, (pixels[i + c] * 255 + a / 2) / a));
  }
  return pixels;
}

// The classic format: a bitmap, bottom row first, then a 1-bit mask.
Bytes AsBitmap(const Bytes& pixels, int size) {
  Bytes out;
  Put(out, BITMAPINFOHEADER{sizeof(BITMAPINFOHEADER), size, size * 2, 1, 32, BI_RGB});
  const size_t stride = static_cast<size_t>(size) * 4, maskStride = static_cast<size_t>((size + 31) / 32) * 4;
  for (int y = size - 1; y >= 0; --y) out.insert(out.end(), pixels.begin() + y * stride, pixels.begin() + (y + 1) * stride);
  Bytes mask(maskStride * size);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      if (pixels[y * stride + x * 4 + 3] == 0) mask[(size - 1 - y) * maskStride + x / 8] |= 0x80 >> (x % 8);
    }
  }
  out.insert(out.end(), mask.begin(), mask.end());
  return out;
}

Bytes AsPng(Bytes& pixels, int size) {
  IWICImagingFactory* wic = nullptr;
  IStream* stream = nullptr;
  IWICBitmapEncoder* encoder = nullptr;
  IWICBitmapFrameEncode* frame = nullptr;
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  Bytes out;
  if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
      SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) &&
      SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
      SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
      SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
      SUCCEEDED(frame->SetSize(size, size)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
      format == GUID_WICPixelFormat32bppBGRA &&
      SUCCEEDED(frame->WritePixels(size, size * 4, static_cast<UINT>(pixels.size()), pixels.data())) &&
      SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())) {
    STATSTG stat{};
    stream->Stat(&stat, STATFLAG_NONAME);
    out.resize(static_cast<size_t>(stat.cbSize.QuadPart));
    stream->Seek({}, STREAM_SEEK_SET, nullptr);
    ULONG read = 0;
    stream->Read(out.data(), static_cast<ULONG>(out.size()), &read);
    if (read != out.size()) out.clear();
  }
  return out;  // the process ends right after, so nothing is released
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    wprintf(L"Usage: make_icon.exe <file.ico>\n");
    return 1;
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
  // Small icons, list, tiles and large icons at 100% to 200% scaling.
  const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 96, 128, 256};
  const WORD count = static_cast<WORD>(std::size(sizes));
  Bytes header, images;
  Put(header, WORD{0});
  Put(header, WORD{1});
  Put(header, count);
  for (int size : sizes) {
    Bytes pixels = Pixels(size);
    const Bytes image = pixels.empty() ? Bytes{} : size >= 96 ? AsPng(pixels, size) : AsBitmap(pixels, size);
    if (image.empty()) {
      wprintf(L"Drawing the %d px icon failed.\n", size);
      return 1;
    }
    const BYTE side = static_cast<BYTE>(size == 256 ? 0 : size);
    for (BYTE b : {side, side, BYTE{0}, BYTE{0}}) header.push_back(b);
    Put(header, WORD{1});
    Put(header, WORD{32});
    Put(header, static_cast<DWORD>(image.size()));
    Put(header, static_cast<DWORD>(6 + 16 * count + images.size()));
    images.insert(images.end(), image.begin(), image.end());
  }
  FILE* file = nullptr;
  if (_wfopen_s(&file, argv[1], L"wb") != 0 || !file) return 1;
  const bool ok = fwrite(header.data(), 1, header.size(), file) == header.size() &&
                  fwrite(images.data(), 1, images.size(), file) == images.size();
  if (fclose(file) != 0 || !ok) return 1;
  wprintf(L"%zu bytes, %d sizes.\n", header.size() + images.size(), count);
  return 0;
}
