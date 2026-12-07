#pragma once

#include <map>
#include <memory>
#include <vector>

#include "../ui/winrt_host.h"
#include "vault.h"

#include <wincodec.h>

namespace vitrail::clipboard {

struct Clip {
  enum class Kind : BYTE { Text = 1, Image = 2 };
  UINT64 id = 0;
  Kind kind = Kind::Text;
  bool pinned = false;
  UINT64 time = 0;  // UTC FILETIME of the last copy
  Hash hash{};
  UINT64 size = 0;               // characters, or bytes of the PNG
  UINT32 width = 0, height = 0;  // images
  std::wstring text;             // the start of the text; all of it when size <= kPreview
};

// The clipboard history. Memory holds only a short record per item (texts up to kPreview characters);
// longer texts, images and their thumbnails are files in %LOCALAPPDATA%\Vitrail\clipboard, encrypted by
// Vault. Thumbnails are decoded while the panel is open and dropped when it closes.
// Used from the UI thread; the capture thread only writes files for an id nobody else knows yet.
class ClipStore {
 public:
  static constexpr size_t kPreview = 1024;
  static constexpr size_t kMaxPinned = 200;
  static constexpr UINT64 kMaxImageBytes = 200ull * 1024 * 1024;  // unpinned images on disk

  // Opens the folder, or sets an unreadable one aside (renamed, not deleted) and starts empty.
  bool Open();
  std::shared_ptr<const Vault> GetVault() const { return vault_; }

  // Newest first.
  const std::vector<Clip>& Items() const { return items_; }
  const Clip* Find(UINT64 id) const;

  // Takes effect at the next Prune(), so trying a setting out deletes nothing by itself.
  void SetLimits(int maxItems, int keepDays);
  void AddText(std::wstring text);
  // The image's files for `id` are already written (see clip_capture.h). Dropped again if it is a repeat.
  void AddImage(UINT64 id, const Hash& hash, UINT64 bytes, UINT32 width, UINT32 height);
  // Moves an unpinned item to the top, as if it had just been copied.
  void Touch(UINT64 id);
  bool SetPinned(UINT64 id, bool pinned);  // false: too many pinned already
  void Remove(UINT64 id);
  void Clear(bool pinnedToo);
  void Prune();

  bool ReadText(const Clip& clip, std::wstring& text) const;
  bool ReadImage(const Clip& clip, Bytes& png) const;
  IWICBitmapSource* Thumbnail(const Clip& clip);
  void ReleaseThumbnails() { thumbs_.clear(); }

  bool Dirty() const { return dirty_; }
  void Save();  // writes the index if it changed

  static UINT64 NewId();
  static UINT64 Now();
  static std::wstring Dir();
  static std::wstring FileFor(UINT64 id, const wchar_t* extension);
  // Deletes everything on disk; for when no store is open.
  static void DeleteAll();

 private:
  bool Load();
  bool Repeat(Clip::Kind kind, const Hash& hash);
  void DeleteFiles(const Clip& clip) const;
  void DeleteOrphans() const;

  std::shared_ptr<Vault> vault_;
  std::vector<Clip> items_;
  std::map<UINT64, winrt::com_ptr<IWICBitmapSource>> thumbs_;
  int maxItems_ = 200;
  int keepDays_ = 30;
  bool dirty_ = false;
};

}  // namespace vitrail::clipboard
