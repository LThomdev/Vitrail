#pragma once

#include <wincodec.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../ui/winrt_host.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

namespace vitrail::media {

// What the media pill and panel show: one app's media session (title, artist, cover art, position)
// and the list of all apps that have one.
struct MediaState {
  struct Entry {
    std::wstring appId;
    std::wstring appName;
    bool playing = false;
  };

  bool present = false;  // some app has a media session
  std::wstring appId;
  std::wstring appName;
  std::wstring title;
  std::wstring artist;
  bool playing = false;
  bool canPrevious = false, canNext = false, canPlayPause = false, canSeek = false;
  double position = 0;      // seconds into the track, as of updatedAt
  double duration = 0;      // seconds, 0 = unknown (a live stream)
  ULONGLONG updatedAt = 0;  // GetTickCount64() when position was read
  winrt::com_ptr<IWICBitmapSource> cover;  // decoded cover art (premultiplied BGRA), or null
  std::vector<Entry> sessions;
  int selected = -1;  // index into sessions

  // The position now, moving on from `position` while playing.
  double PositionNow() const;
};

// Follows Windows' media sessions (GlobalSystemMediaTransportControlsSessionManager, the API behind
// the media controls in Windows' own volume flyout). Event driven: Windows calls back when a session
// starts, stops or changes track; nothing is polled. By default it follows the session Windows treats
// as current; Select() picks another until Windows' current session changes.
//
// Windows' callbacks arrive on worker threads. They only post `message` to `notify`; the owner of that
// window passes the message to HandleMessage on the UI thread, which updates State() and calls
// onChanged.
class MediaSessions {
 public:
  MediaSessions(HWND notify, UINT message);
  ~MediaSessions();
  MediaSessions(const MediaSessions&) = delete;
  MediaSessions& operator=(const MediaSessions&) = delete;

  const MediaState& State() const { return state_; }
  void HandleMessage(WPARAM wp, LPARAM lp);

  void Previous();
  void PlayPause();
  void Next();
  void Seek(double seconds);
  void Select(int index);

  std::function<void()> onChanged;

 private:
  using Manager = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
  using Session = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;

  void Refresh(bool currentChanged);
  void Watch(const Session& session);
  void RequestProperties(const Session& session);
  void Post(WPARAM what, LPARAM data = 0) const;
  const std::wstring& AppName(const std::wstring& appId);

  HWND hwnd_;
  UINT message_;
  Manager manager_{nullptr};
  Session session_{nullptr};  // the one shown
  std::vector<Session> listed_;  // the sessions in state_.sessions, in the same order
  Session override_{nullptr};    // chosen with Select()
  std::wstring overrideId_;      // its app, to find the app's next session once this one has ended
  winrt::event_token currentToken_{}, sessionsToken_{};
  winrt::event_token propsToken_{}, playbackToken_{}, timelineToken_{};
  void Unwatch();
  std::shared_ptr<std::atomic<bool>> pending_ = std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> propsDirty_ = std::make_shared<std::atomic<bool>>(true);
  uint64_t generation_ = 0;  // of the latest properties request
  std::map<std::wstring, std::wstring> appNames_;
  MediaState state_;
};

}  // namespace vitrail::media
