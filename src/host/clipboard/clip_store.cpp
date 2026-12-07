#include "clip_store.h"

#include <algorithm>
#include <cstring>

#include "../../shared/log.h"
#include "../../shared/paths.h"
#include "clip_capture.h"

namespace vitrail::clipboard {
namespace {

constexpr UINT32 kMagic = 0x31435456;  // "VTC1"
constexpr UINT64 kDay = 24ull * 3600 * 10000000;
constexpr size_t kMaxThumbs = 24;

struct Writer {
  Bytes data;
  void Raw(const void* p, size_t n) {
    const auto* b = static_cast<const BYTE*>(p);
    data.insert(data.end(), b, b + n);
  }
  template <typename T>
  void Put(const T& v) {
    Raw(&v, sizeof(v));
  }
};

struct Reader {
  const Bytes& data;
  size_t at = 0;
  bool ok = true;
  void Raw(void* p, size_t n) {
    if (!ok || data.size() - at < n) {
      ok = false;
      return;
    }
    if (n) memcpy(p, data.data() + at, n);
    at += n;
  }
  template <typename T>
  T Get() {
    T v{};
    Raw(&v, sizeof(v));
    return v;
  }
};

template <typename Fn>
void ForEachFile(const std::wstring& dir, Fn fn) {
  WIN32_FIND_DATAW found{};
  HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &found);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) fn(std::wstring(found.cFileName));
  } while (FindNextFileW(find, &found));
  FindClose(find);
}

}  // namespace

UINT64 ClipStore::Now() {
  FILETIME ft;
  GetSystemTimePreciseAsFileTime(&ft);
  return (static_cast<UINT64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

UINT64 ClipStore::NewId() {
  static volatile LONG64 last = 0;
  for (;;) {
    const LONG64 before = last;
    const LONG64 id = std::max(before + 1, static_cast<LONG64>(Now()));
    if (InterlockedCompareExchange64(&last, id, before) == before) return static_cast<UINT64>(id);
  }
}

std::wstring ClipStore::Dir() { return DataFile(L"clipboard"); }

std::wstring ClipStore::FileFor(UINT64 id, const wchar_t* extension) {
  wchar_t name[64];
  swprintf_s(name, L"\\%016llx.%s", id, extension);
  return Dir() + name;
}

void ClipStore::DeleteAll() {
  const std::wstring dir = Dir();
  ForEachFile(dir, [&](const std::wstring& name) { DeleteFileW((dir + L"\\" + name).c_str()); });
  RemoveDirectoryW(dir.c_str());
}

bool ClipStore::Open() {
  for (int attempt = 0; attempt < 2; ++attempt) {
    CreateDirectoryW(Dir().c_str(), nullptr);
    vault_ = std::make_shared<Vault>();
    items_.clear();
    if (vault_->Open(Dir() + L"\\key.dat") && Load()) {
      DeleteOrphans();
      return true;
    }
    const std::wstring aside = Dir() + L"-unreadable-" + std::to_wstring(Now() / 10000000);
    Log(L"Clipboard: the stored history can't be read. Setting it aside as %s.", aside.c_str());
    if (!MoveFileExW(Dir().c_str(), aside.c_str(), 0)) break;
  }
  vault_.reset();
  return false;
}

bool ClipStore::Load() {
  const std::wstring path = Dir() + L"\\index.dat";
  if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return true;  // first run
  Bytes data;
  if (!vault_->Read(path, data)) return false;
  Reader in{data};
  if (in.Get<UINT32>() != kMagic) return false;
  const UINT32 count = in.Get<UINT32>();
  for (UINT32 i = 0; i < count && in.ok; ++i) {
    Clip c;
    c.id = in.Get<UINT64>();
    c.kind = in.Get<Clip::Kind>();
    c.pinned = in.Get<BYTE>() != 0;
    c.time = in.Get<UINT64>();
    c.hash = in.Get<Hash>();
    c.size = in.Get<UINT64>();
    c.width = in.Get<UINT32>();
    c.height = in.Get<UINT32>();
    const UINT32 length = in.Get<UINT32>();
    if (length > kPreview) return false;
    c.text.resize(length);
    in.Raw(c.text.data(), length * sizeof(wchar_t));
    if (in.ok) items_.push_back(std::move(c));
  }
  return in.ok;
}

void ClipStore::Save() {
  if (!dirty_ || !vault_) return;
  Writer out;
  out.Put(kMagic);
  out.Put(static_cast<UINT32>(items_.size()));
  for (const auto& c : items_) {
    out.Put(c.id);
    out.Put(c.kind);
    out.Put(static_cast<BYTE>(c.pinned));
    out.Put(c.time);
    out.Put(c.hash);
    out.Put(c.size);
    out.Put(c.width);
    out.Put(c.height);
    out.Put(static_cast<UINT32>(c.text.size()));
    out.Raw(c.text.data(), c.text.size() * sizeof(wchar_t));
  }
  if (vault_->Write(Dir() + L"\\index.dat", out.data.data(), out.data.size())) {
    dirty_ = false;
  } else {
    Log(L"Clipboard: saving the history failed (%lu).", GetLastError());
  }
}

// Files whose item never made it into the index (Vitrail was ended in between).
void ClipStore::DeleteOrphans() const {
  const std::wstring dir = Dir();
  ForEachFile(dir, [&](const std::wstring& name) {
    if (name == L"key.dat" || name == L"index.dat") return;
    const UINT64 id = _wcstoui64(name.c_str(), nullptr, 16);
    if (name.ends_with(L".tmp") || !Find(id)) DeleteFileW((dir + L"\\" + name).c_str());
  });
}

const Clip* ClipStore::Find(UINT64 id) const {
  const auto it = std::find_if(items_.begin(), items_.end(), [id](const Clip& c) { return c.id == id; });
  return it == items_.end() ? nullptr : &*it;
}

void ClipStore::SetLimits(int maxItems, int keepDays) {
  maxItems_ = maxItems;
  keepDays_ = keepDays;
}

bool ClipStore::Repeat(Clip::Kind kind, const Hash& hash) {
  const auto it =
      std::find_if(items_.begin(), items_.end(), [&](const Clip& c) { return c.kind == kind && c.hash == hash; });
  if (it == items_.end()) return false;
  Touch(it->id);
  return true;
}

void ClipStore::AddText(std::wstring text) {
  const Hash hash = HashOf(text.data(), text.size() * sizeof(wchar_t));
  if (Repeat(Clip::Kind::Text, hash)) return;
  Clip c;
  c.id = NewId();
  c.time = Now();
  c.hash = hash;
  c.size = text.size();
  if (text.size() > kPreview) {
    if (!vault_->Write(FileFor(c.id, L"txt"), text.data(), text.size() * sizeof(wchar_t))) {
      Log(L"Clipboard: storing a text failed (%lu).", GetLastError());
      return;
    }
    text.resize(kPreview);
    text.shrink_to_fit();
  }
  c.text = std::move(text);
  items_.insert(items_.begin(), std::move(c));
  dirty_ = true;
  Prune();
}

void ClipStore::AddImage(UINT64 id, const Hash& hash, UINT64 bytes, UINT32 width, UINT32 height) {
  Clip c;
  c.id = id;
  c.kind = Clip::Kind::Image;
  c.time = Now();
  c.hash = hash;
  c.size = bytes;
  c.width = width;
  c.height = height;
  if (Repeat(Clip::Kind::Image, hash)) {
    DeleteFiles(c);
    return;
  }
  items_.insert(items_.begin(), std::move(c));
  dirty_ = true;
  Prune();
}

void ClipStore::Touch(UINT64 id) {
  const auto it = std::find_if(items_.begin(), items_.end(), [id](const Clip& c) { return c.id == id; });
  if (it == items_.end()) return;
  it->time = Now();
  if (!it->pinned) std::rotate(items_.begin(), it, it + 1);  // pinned items keep their place
  dirty_ = true;
}

bool ClipStore::SetPinned(UINT64 id, bool pinned) {
  const auto it = std::find_if(items_.begin(), items_.end(), [id](const Clip& c) { return c.id == id; });
  if (it == items_.end() || it->pinned == pinned) return true;
  if (pinned) {
    const auto count = std::count_if(items_.begin(), items_.end(), [](const Clip& c) { return c.pinned; });
    if (static_cast<size_t>(count) >= kMaxPinned) return false;
  } else {
    it->time = Now();  // so that its age doesn't remove it the moment it is unpinned
  }
  it->pinned = pinned;
  std::rotate(items_.begin(), it, it + 1);
  dirty_ = true;
  return true;
}

void ClipStore::DeleteFiles(const Clip& clip) const {
  if (clip.kind == Clip::Kind::Image) {
    DeleteFileW(FileFor(clip.id, L"png").c_str());
    DeleteFileW(FileFor(clip.id, L"thumb").c_str());
  } else if (clip.size > kPreview) {
    DeleteFileW(FileFor(clip.id, L"txt").c_str());
  }
}

void ClipStore::Remove(UINT64 id) {
  const auto it = std::find_if(items_.begin(), items_.end(), [id](const Clip& c) { return c.id == id; });
  if (it == items_.end()) return;
  DeleteFiles(*it);
  thumbs_.erase(id);
  items_.erase(it);
  dirty_ = true;
}

void ClipStore::Clear(bool pinnedToo) {
  for (const auto& c : items_) {
    if (!c.pinned || pinnedToo) DeleteFiles(c);
  }
  std::erase_if(items_, [pinnedToo](const Clip& c) { return !c.pinned || pinnedToo; });
  thumbs_.clear();
  dirty_ = true;
  Save();  // now, not after the usual delay: the index holds the texts
}

void ClipStore::Prune() {
  const UINT64 now = Now();
  const size_t before = items_.size();
  int kept = 0;
  UINT64 imageBytes = 0;
  std::vector<Clip> keep;
  keep.reserve(items_.size() + 1);
  for (auto& c : items_) {
    if (!c.pinned) {
      const bool image = c.kind == Clip::Kind::Image;
      const bool old = keepDays_ > 0 && now > c.time && now - c.time > keepDays_ * kDay;
      if (kept >= maxItems_ || old || (image && imageBytes > 0 && imageBytes + c.size > kMaxImageBytes)) {
        DeleteFiles(c);
        thumbs_.erase(c.id);
        continue;
      }
      ++kept;
      if (image) imageBytes += c.size;
    }
    keep.push_back(std::move(c));
  }
  items_.swap(keep);
  if (items_.size() != before) dirty_ = true;
}

bool ClipStore::ReadText(const Clip& clip, std::wstring& text) const {
  if (clip.size <= kPreview) {
    text = clip.text;
    return true;
  }
  Bytes data;
  if (!vault_->Read(FileFor(clip.id, L"txt"), data)) return false;
  text.assign(reinterpret_cast<const wchar_t*>(data.data()), data.size() / sizeof(wchar_t));
  return true;
}

bool ClipStore::ReadImage(const Clip& clip, Bytes& png) const { return vault_->Read(FileFor(clip.id, L"png"), png); }

IWICBitmapSource* ClipStore::Thumbnail(const Clip& clip) {
  if (const auto it = thumbs_.find(clip.id); it != thumbs_.end()) return it->second.get();
  if (thumbs_.size() >= kMaxThumbs) thumbs_.clear();
  Bytes data;
  winrt::com_ptr<IWICBitmapSource> image;
  if (vault_->Read(FileFor(clip.id, L"thumb"), data)) image = DecodeImage(data);
  return (thumbs_[clip.id] = image).get();  // null is remembered too: no retry on every redraw
}

}  // namespace vitrail::clipboard
