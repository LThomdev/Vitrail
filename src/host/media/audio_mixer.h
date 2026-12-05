#pragma once

#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wincodec.h>

#include <map>
#include <string>
#include <vector>

#include "../ui/winrt_host.h"

namespace vitrail::media {

// One row of the mixer: an app (all its audio sessions together) or the device's master volume.
struct VolumeRow {
  std::wstring key;   // identifies the app between snapshots (its program's path)
  std::wstring name;
  winrt::com_ptr<IWICBitmapSource> icon;  // the program's icon, or null (system sounds, the device)
  float volume = 1.0f;                     // 0-1
  bool muted = false;
};

// Per-app volume through Core Audio (IAudioSessionManager2 on the default output device). It is only
// used while the media panel is open: Snapshot() reads everything again (a few calls, well under a
// millisecond), so nothing runs or is registered while the panel is closed. Icons are read from each
// program's file (PrivateExtractIcons), not through the shell, which would load its icon caches and
// image lists into Vitrail for good.
class AudioMixer {
 public:
  // Reads the default output device and the apps that have audio sessions on it.
  bool Snapshot();
  const VolumeRow& Master() const { return master_; }
  const std::vector<VolumeRow>& Apps() const { return apps_; }
  // Drops the Core Audio objects when the panel closes. Names and icons stay cached.
  void Release();

  void SetMasterVolume(float volume);
  void SetMasterMute(bool mute);
  void SetAppVolume(const std::wstring& key, float volume);
  void SetAppMute(const std::wstring& key, bool mute);

 private:
  winrt::com_ptr<IWICBitmapSource> IconFor(const std::wstring& path);

  winrt::com_ptr<IMMDeviceEnumerator> enumerator_;
  winrt::com_ptr<IAudioEndpointVolume> endpoint_;
  std::map<std::wstring, std::vector<winrt::com_ptr<ISimpleAudioVolume>>> controls_;  // by row key
  VolumeRow master_;
  std::vector<VolumeRow> apps_;
  std::map<std::wstring, winrt::com_ptr<IWICBitmapSource>> icons_;
  std::map<std::wstring, std::wstring> names_;
  winrt::com_ptr<IWICImagingFactory> wic_;
};

}  // namespace vitrail::media
