#include "audio_mixer.h"

#include <functiondiscoverykeys_devpkey.h>
#include <shellapi.h>

#include <algorithm>
#include <cwctype>

#include "../../shared/log.h"

namespace vitrail::media {
namespace {

constexpr wchar_t kSystemSounds[] = L"#system";

std::wstring ProcessPath(DWORD pid) {
  if (pid == 0) return {};
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t path[MAX_PATH * 2] = {};
  DWORD size = static_cast<DWORD>(std::size(path));
  const bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
  CloseHandle(process);
  return ok ? std::wstring(path, size) : std::wstring();
}

// The program's description ("Spotify", "Brave Browser"), else its file name without ".exe".
std::wstring ProgramName(const std::wstring& path) {
  DWORD ignored = 0;
  const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
  if (size > 0) {
    std::vector<BYTE> data(size);
    if (GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
      struct Translation {
        WORD language, codePage;
      }* translations = nullptr;
      UINT bytes = 0;
      if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes) &&
          bytes >= sizeof(Translation)) {
        wchar_t query[64];
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations[0].language,
                   translations[0].codePage);
        wchar_t* text = nullptr;
        UINT length = 0;
        if (VerQueryValueW(data.data(), query, reinterpret_cast<void**>(&text), &length) && length > 1 && text[0]) {
          return text;
        }
      }
    }
  }
  std::wstring name = path.substr(path.find_last_of(L'\\') + 1);
  if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
  return name;
}

std::wstring Lower(std::wstring s) {
  std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return s;
}

}  // namespace

winrt::com_ptr<IWICBitmapSource> AudioMixer::IconFor(const std::wstring& path) {
  auto found = icons_.find(path);
  if (found != icons_.end()) return found->second;
  winrt::com_ptr<IWICBitmapSource> result;
  HICON icon = nullptr;
  UINT id = 0;
  if (PrivateExtractIconsW(path.c_str(), 0, 32, 32, &icon, &id, 1, LR_DEFAULTCOLOR) == 1 && icon) {
    try {
      if (!wic_) {
        winrt::check_hresult(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_.put())));
      }
      winrt::com_ptr<IWICBitmap> raw;
      winrt::check_hresult(wic_->CreateBitmapFromHICON(icon, raw.put()));
      winrt::com_ptr<IWICFormatConverter> converter;
      winrt::check_hresult(wic_->CreateFormatConverter(converter.put()));
      winrt::check_hresult(converter->Initialize(raw.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                 nullptr, 0, WICBitmapPaletteTypeCustom));
      winrt::com_ptr<IWICBitmap> bitmap;
      winrt::check_hresult(wic_->CreateBitmapFromSource(converter.get(), WICBitmapCacheOnLoad, bitmap.put()));
      result = bitmap;
    } catch (...) {
    }
    DestroyIcon(icon);
  }
  icons_.emplace(path, result);
  return result;
}

void AudioMixer::Release() {
  controls_.clear();
  endpoint_ = nullptr;
  enumerator_ = nullptr;
}

bool AudioMixer::Snapshot() {
  try {
    if (!enumerator_) {
      winrt::check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                            IID_PPV_ARGS(enumerator_.put())));
    }
    controls_.clear();
    apps_.clear();
    endpoint_ = nullptr;
    master_ = {};
    master_.key = L"#master";
    winrt::com_ptr<IMMDevice> device;
    if (FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eMultimedia, device.put()))) {
      master_.name = L"No output device";
      return false;
    }
    winrt::com_ptr<IPropertyStore> props;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, props.put()))) {
      PROPVARIANT value;
      PropVariantInit(&value);
      if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) {
        master_.name = value.pwszVal;
      }
      PropVariantClear(&value);
    }
    if (master_.name.empty()) master_.name = L"Speakers";
    if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, endpoint_.put_void()))) {
      endpoint_->GetMasterVolumeLevelScalar(&master_.volume);
      BOOL muted = FALSE;
      endpoint_->GetMute(&muted);
      master_.muted = muted != FALSE;
    }

    winrt::com_ptr<IAudioSessionManager2> manager;
    winrt::check_hresult(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, manager.put_void()));
    winrt::com_ptr<IAudioSessionEnumerator> sessions;
    winrt::check_hresult(manager->GetSessionEnumerator(sessions.put()));
    int count = 0;
    sessions->GetCount(&count);
    std::vector<VolumeRow> rows;
    for (int i = 0; i < count; ++i) {
      winrt::com_ptr<IAudioSessionControl> control;
      if (FAILED(sessions->GetSession(i, control.put()))) continue;
      AudioSessionState state = AudioSessionStateExpired;
      control->GetState(&state);
      if (state == AudioSessionStateExpired) continue;
      const auto control2 = control.try_as<IAudioSessionControl2>();
      const auto volume = control.try_as<ISimpleAudioVolume>();
      if (!control2 || !volume) continue;
      std::wstring key, name, path;
      if (control2->IsSystemSoundsSession() == S_OK) {
        key = kSystemSounds;
        name = L"System sounds";
      } else {
        DWORD pid = 0;
        control2->GetProcessId(&pid);
        path = ProcessPath(pid);
        if (path.empty()) continue;  // the app has exited
        key = Lower(path);
        auto known = names_.find(key);
        name = known != names_.end() ? known->second : names_.emplace(key, ProgramName(path)).first->second;
      }
      float level = 1.0f;
      BOOL muted = FALSE;
      volume->GetMasterVolume(&level);
      volume->GetMute(&muted);
      auto row = std::find_if(rows.begin(), rows.end(), [&](const VolumeRow& r) { return r.key == key; });
      if (row == rows.end()) {
        VolumeRow r;
        r.key = key;
        r.name = name;
        if (!path.empty()) r.icon = IconFor(path);
        r.volume = level;
        r.muted = muted != FALSE;
        rows.push_back(std::move(r));
      } else if (!muted) {
        row->muted = false;  // an app shows as muted only if all its sessions are
      }
      controls_[key].push_back(volume);
    }
    // System sounds last, like Windows' own mixer.
    std::stable_partition(rows.begin(), rows.end(), [](const VolumeRow& r) { return r.key != kSystemSounds; });
    apps_ = std::move(rows);
    return true;
  } catch (...) {
    Log(L"Media: reading the volume mixer failed (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
    return false;
  }
}

void AudioMixer::SetMasterVolume(float volume) {
  if (!endpoint_) return;
  master_.volume = std::clamp(volume, 0.0f, 1.0f);
  endpoint_->SetMasterVolumeLevelScalar(master_.volume, nullptr);
}

void AudioMixer::SetMasterMute(bool mute) {
  if (!endpoint_) return;
  master_.muted = mute;
  endpoint_->SetMute(mute, nullptr);
}

void AudioMixer::SetAppVolume(const std::wstring& key, float volume) {
  volume = std::clamp(volume, 0.0f, 1.0f);
  for (auto& row : apps_) {
    if (row.key == key) row.volume = volume;
  }
  for (const auto& control : controls_[key]) control->SetMasterVolume(volume, nullptr);
}

void AudioMixer::SetAppMute(const std::wstring& key, bool mute) {
  for (auto& row : apps_) {
    if (row.key == key) row.muted = mute;
  }
  for (const auto& control : controls_[key]) control->SetMute(mute, nullptr);
}

}  // namespace vitrail::media
