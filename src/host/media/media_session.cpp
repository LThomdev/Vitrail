#include "media_session.h"

#include <knownfolders.h>
#include <shcore.h>
#include <shlobj.h>

#include <algorithm>
#include <utility>

#include <winrt/Windows.Storage.Streams.h>

#include "../../shared/log.h"

namespace vitrail::media {
namespace {

namespace wmc = winrt::Windows::Media::Control;
namespace wss = winrt::Windows::Storage::Streams;

constexpr WPARAM kManagerReady = 1;  // lParam: ManagerBox* to take over
constexpr WPARAM kRefresh = 2;       // lParam: 1 = Windows' current session changed
constexpr WPARAM kProperties = 3;    // lParam: Properties* to take over
constexpr UINT kCoverPixels = 192;   // cover art is decoded at most this big (pill and panel need less)

// WinRT objects can't be allocated with new: wrap the manager to post it between threads.
struct ManagerBox {
  wmc::GlobalSystemMediaTransportControlsSessionManager manager;
};

struct Properties {
  uint64_t generation = 0;
  std::wstring title, artist;
  winrt::com_ptr<IWICBitmapSource> cover;
};

double Seconds(wf::TimeSpan t) { return std::chrono::duration<double>(t).count(); }

// Decodes cover art into memory, scaled down to kCoverPixels. Runs on a worker thread.
winrt::com_ptr<IWICBitmapSource> DecodeCover(const wss::IRandomAccessStream& stream) {
  winrt::com_ptr<IStream> source;
  winrt::check_hresult(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(source.put())));
  winrt::com_ptr<IWICImagingFactory> wic;
  winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())));
  winrt::com_ptr<IWICBitmapDecoder> decoder;
  winrt::check_hresult(wic->CreateDecoderFromStream(source.get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.put()));
  winrt::com_ptr<IWICBitmapFrameDecode> frame;
  winrt::check_hresult(decoder->GetFrame(0, frame.put()));
  UINT w = 0, h = 0;
  frame->GetSize(&w, &h);
  if (w == 0 || h == 0) return nullptr;
  winrt::com_ptr<IWICBitmapSource> current = frame;
  if (std::max(w, h) > kCoverPixels) {
    const double k = static_cast<double>(kCoverPixels) / std::max(w, h);
    winrt::com_ptr<IWICBitmapScaler> scaler;
    winrt::check_hresult(wic->CreateBitmapScaler(scaler.put()));
    winrt::check_hresult(scaler->Initialize(current.get(), std::max(1u, static_cast<UINT>(w * k)),
                                            std::max(1u, static_cast<UINT>(h * k)), WICBitmapInterpolationModeFant));
    current = scaler;
  }
  winrt::com_ptr<IWICFormatConverter> converter;
  winrt::check_hresult(wic->CreateFormatConverter(converter.put()));
  winrt::check_hresult(converter->Initialize(current.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                             nullptr, 0, WICBitmapPaletteTypeCustom));
  winrt::com_ptr<IWICBitmap> bitmap;  // decoded now, so the stream can go
  winrt::check_hresult(wic->CreateBitmapFromSource(converter.get(), WICBitmapCacheOnLoad, bitmap.put()));
  return bitmap;
}

}  // namespace

double MediaState::PositionNow() const {
  double p = position;
  if (playing && updatedAt) p += (GetTickCount64() - updatedAt) / 1000.0;
  return duration > 0 ? std::clamp(p, 0.0, duration) : std::max(0.0, p);
}

MediaSessions::MediaSessions(HWND notify, UINT message) : hwnd_(notify), message_(message) {
  try {
    const auto op = Manager::RequestAsync();
    op.Completed([hwnd = hwnd_, message = message_](const auto& async, wf::AsyncStatus status) {
      if (status != wf::AsyncStatus::Completed) return;
      auto manager = std::make_unique<ManagerBox>(ManagerBox{async.GetResults()});
      if (PostMessageW(hwnd, message, kManagerReady, reinterpret_cast<LPARAM>(manager.get()))) manager.release();
    });
  } catch (...) {
    Log(L"Media: Windows' media sessions are not available (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

MediaSessions::~MediaSessions() {
  try {
    Unwatch();
    if (manager_) {
      manager_.CurrentSessionChanged(currentToken_);
      manager_.SessionsChanged(sessionsToken_);
    }
  } catch (...) {
  }
}

void MediaSessions::Post(WPARAM what, LPARAM data) const { PostMessageW(hwnd_, message_, what, data); }

void MediaSessions::HandleMessage(WPARAM wp, LPARAM lp) {
  try {
    switch (wp) {
      case kManagerReady: {
        std::unique_ptr<ManagerBox> box(reinterpret_cast<ManagerBox*>(lp));
        manager_ = box->manager;
        const auto hwnd = hwnd_;
        const auto message = message_;
        currentToken_ = manager_.CurrentSessionChanged([hwnd, message](const auto&, const auto&) {
          PostMessageW(hwnd, message, kRefresh, 1);
        });
        auto pending = pending_;
        sessionsToken_ = manager_.SessionsChanged([hwnd, message, pending](const auto&, const auto&) {
          if (!pending->exchange(true)) PostMessageW(hwnd, message, kRefresh, 0);
        });
        Log(L"Media: following Windows' media sessions.");
        Refresh(true);
        break;
      }
      case kRefresh:
        pending_->store(false);
        Refresh(lp == 1);
        break;
      case kProperties: {
        std::unique_ptr<Properties> props(reinterpret_cast<Properties*>(lp));
        if (props->generation != generation_ || !state_.present) return;
        state_.title = std::move(props->title);
        state_.artist = std::move(props->artist);
        state_.cover = std::move(props->cover);
        if (onChanged) onChanged();
        break;
      }
    }
  } catch (...) {
    Log(L"Media: reading the media sessions failed (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

void MediaSessions::Unwatch() {
  if (!session_) return;
  const Session session = std::exchange(session_, nullptr);
  try {
    session.MediaPropertiesChanged(propsToken_);
    session.PlaybackInfoChanged(playbackToken_);
    session.TimelinePropertiesChanged(timelineToken_);
  } catch (...) {
    // The app or Windows' media service is gone, and the callbacks with it.
  }
}

void MediaSessions::Watch(const Session& session) {
  Unwatch();
  session_ = session;
  if (!session_) return;
  const auto hwnd = hwnd_;
  const auto message = message_;
  auto pending = pending_;
  auto dirty = propsDirty_;
  auto changed = [hwnd, message, pending](const auto&, const auto&) {
    if (!pending->exchange(true)) PostMessageW(hwnd, message, kRefresh, 0);
  };
  propsToken_ = session_.MediaPropertiesChanged([hwnd, message, pending, dirty](const auto&, const auto&) {
    dirty->store(true);
    if (!pending->exchange(true)) PostMessageW(hwnd, message, kRefresh, 0);
  });
  playbackToken_ = session_.PlaybackInfoChanged(changed);
  timelineToken_ = session_.TimelinePropertiesChanged(changed);
}

void MediaSessions::Refresh(bool currentChanged) {
  if (!manager_) return;
  if (currentChanged) {
    override_ = nullptr;
    overrideId_.clear();
  }
  std::vector<Session> sessions;
  for (const auto& s : manager_.GetSessions()) sessions.push_back(s);
  const Session current = manager_.GetCurrentSession();

  MediaState next;
  next.present = !sessions.empty();
  int chosen = -1;
  for (size_t i = 0; i < sessions.size(); ++i) {
    MediaState::Entry e;
    e.appId = sessions[i].SourceAppUserModelId();
    e.appName = AppName(e.appId);
    try {
      e.playing = sessions[i].GetPlaybackInfo().PlaybackStatus() ==
                  wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
    } catch (...) {
    }
    next.sessions.push_back(std::move(e));
  }
  // An app can have several sessions, and Windows' current one is a different object from the one in the
  // list, so only the app says which it is. Prefers one that plays, then the one shown already.
  const auto find = [&](const std::wstring& appId) {
    int best = -1, bestRank = -1;
    for (size_t i = 0; i < sessions.size(); ++i) {
      if (next.sessions[i].appId != appId) continue;
      const int rank = (next.sessions[i].playing ? 2 : 0) + (session_ && session_ == sessions[i] ? 1 : 0);
      if (rank < bestRank) continue;
      best = static_cast<int>(i);
      bestRank = rank;
    }
    return best;
  };
  if (override_) {
    const auto it = std::find(sessions.begin(), sessions.end(), override_);
    if (it != sessions.end()) chosen = static_cast<int>(it - sessions.begin());
  }
  if (chosen < 0 && !overrideId_.empty()) chosen = find(overrideId_);
  if (chosen < 0 && current) chosen = find(std::wstring{current.SourceAppUserModelId()});
  if (chosen < 0) {  // no current one: a playing session, else the first
    for (size_t i = 0; i < next.sessions.size() && chosen < 0; ++i) {
      if (next.sessions[i].playing) chosen = static_cast<int>(i);
    }
    if (chosen < 0 && !next.sessions.empty()) chosen = 0;
  }
  if (chosen < 0) {
    if (session_) Log(L"Media: no app is playing media now.");
    Unwatch();
    ++generation_;
    listed_.clear();
    state_ = std::move(next);
    if (onChanged) onChanged();
    return;
  }

  const Session session = sessions[chosen];
  next.selected = chosen;
  next.appId = next.sessions[chosen].appId;
  next.appName = next.sessions[chosen].appName;
  if (!session_ || session_ != session) {
    Watch(session);
    propsDirty_->store(true);
  }
  if (state_.appId != next.appId) {
    Log(L"Media: showing %s.", next.appName.c_str());
  } else {
    // Same session: keep what was loaded until new properties arrive.
    next.title = state_.title;
    next.artist = state_.artist;
    next.cover = state_.cover;
  }

  const auto info = session.GetPlaybackInfo();
  next.playing = info.PlaybackStatus() == wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
  const auto controls = info.Controls();
  next.canPrevious = controls.IsPreviousEnabled();
  next.canNext = controls.IsNextEnabled();
  next.canPlayPause = controls.IsPlayPauseToggleEnabled() || controls.IsPlayEnabled() || controls.IsPauseEnabled();
  next.canSeek = controls.IsPlaybackPositionEnabled();

  const auto timeline = session.GetTimelineProperties();
  const double start = Seconds(timeline.StartTime());
  next.duration = std::max(0.0, Seconds(timeline.EndTime()) - start);
  next.position = Seconds(timeline.Position()) - start;
  const auto updated = timeline.LastUpdatedTime();
  if (next.playing && updated.time_since_epoch().count() > 0) {
    const double since = std::chrono::duration<double>(winrt::clock::now() - updated).count();
    if (since > 0 && since < 24 * 3600) next.position += since;
  }
  if (next.duration > 0) next.position = std::clamp(next.position, 0.0, next.duration);
  next.updatedAt = GetTickCount64();

  state_ = std::move(next);
  listed_ = std::move(sessions);
  if (propsDirty_->exchange(false)) RequestProperties(session);
  if (onChanged) onChanged();
}

void MediaSessions::RequestProperties(const Session& session) {
  const uint64_t generation = ++generation_;
  const auto op = session.TryGetMediaPropertiesAsync();
  op.Completed([hwnd = hwnd_, message = message_, generation](const auto& async, wf::AsyncStatus status) {
    if (status != wf::AsyncStatus::Completed) return;
    auto props = std::make_unique<Properties>();
    props->generation = generation;
    try {
      const auto result = async.GetResults();
      props->title = result.Title();
      props->artist = result.Artist();
      if (const auto thumbnail = result.Thumbnail()) {
        // A worker thread (multithreaded apartment): waiting here is allowed.
        props->cover = DecodeCover(thumbnail.OpenReadAsync().get());
      }
    } catch (...) {
      // No cover art (or no properties yet): show what there is.
    }
    if (PostMessageW(hwnd, message, kProperties, reinterpret_cast<LPARAM>(props.get()))) props.release();
  });
}

// The app may have gone a moment ago, and then these throw. The list is updated right after.
void MediaSessions::Previous() {
  try {
    if (session_) session_.TrySkipPreviousAsync();
  } catch (...) {
  }
}

void MediaSessions::PlayPause() {
  try {
    if (session_) session_.TryTogglePlayPauseAsync();
  } catch (...) {
  }
}

void MediaSessions::Next() {
  try {
    if (session_) session_.TrySkipNextAsync();
  } catch (...) {
  }
}

void MediaSessions::Seek(double seconds) {
  if (!session_ || !state_.canSeek) return;
  try {
    const double start = Seconds(session_.GetTimelineProperties().StartTime());
    session_.TryChangePlaybackPositionAsync(static_cast<int64_t>((start + seconds) * 10'000'000.0));
    state_.position = seconds;  // show it at once; Windows confirms with a timeline change
    state_.updatedAt = GetTickCount64();
  } catch (...) {
  }
}

void MediaSessions::Select(int index) {
  if (index < 0 || index >= static_cast<int>(listed_.size()) || index == state_.selected) return;
  override_ = listed_[index];
  overrideId_ = state_.sessions[index].appId;
  try {
    Refresh(false);
  } catch (...) {
    Log(L"Media: switching to another app failed (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

// A readable name for an app: its Start menu name for packaged and registered apps, else the
// program's file name.
const std::wstring& MediaSessions::AppName(const std::wstring& appId) {
  auto found = appNames_.find(appId);
  if (found != appNames_.end()) return found->second;
  std::wstring name;
  winrt::com_ptr<IShellItem> item;
  if (SUCCEEDED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, KF_FLAG_DONT_VERIFY, appId.c_str(),
                                          IID_PPV_ARGS(item.put())))) {
    PWSTR display = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &display))) {
      name = display;
      CoTaskMemFree(display);
    }
  }
  if (name.empty() || name == appId) {
    name = appId.substr(appId.find_last_of(L"\\/") == std::wstring::npos ? 0 : appId.find_last_of(L"\\/") + 1);
    if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
    if (!name.empty()) name[0] = towupper(name[0]);
  }
  return appNames_.emplace(appId, name).first->second;
}

}  // namespace vitrail::media
