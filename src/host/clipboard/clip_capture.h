#pragma once

#include <mutex>
#include <optional>

#include "clip_store.h"

namespace vitrail::clipboard {

struct Captured {
  enum class What { Nothing, Text, Image, Private, TooBig, Failed };
  What what = What::Nothing;
  std::wstring text;
  // Image: its files are written under this id.
  UINT64 id = 0;
  Hash hash{};
  UINT64 bytes = 0;
  UINT32 width = 0, height = 0;
};

// Reads the clipboard on a thread of its own. Reading can wait on the app that copied (many apps only
// produce the data when asked), and a hung one must not freeze Vitrail's windows or its kill switch. The
// thread lasts for one read.
class Capture {
 public:
  // Posts `message` to `notify` when a read is done.
  Capture(HWND notify, UINT message) : notify_(notify), message_(message) {}
  // If a read is still running, another follows it.
  void Start(std::shared_ptr<const Vault> vault, bool images);
  // Call on `message`.
  std::optional<Captured> Take();

 private:
  struct Shared {  // outlives this object if a read hangs
    std::mutex lock;
    std::optional<Captured> result;
  };
  std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
  std::shared_ptr<const Vault> vault_;
  bool images_ = true;
  HWND notify_;
  UINT message_;
  bool running_ = false;
  bool again_ = false;
};

// A decoded copy of an image file's bytes (32-bit premultiplied), or null.
winrt::com_ptr<IWICBitmapSource> DecodeImage(Bytes& file);

// The image as a packed 24-bit DIB in global memory for CF_DIB, transparent parts on white. Null on failure.
HGLOBAL ImageToDib(Bytes& png);

}  // namespace vitrail::clipboard
