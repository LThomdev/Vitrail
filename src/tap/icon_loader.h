#pragma once

#include <string>

#include "winrt_includes.h"

namespace vitrail::tap {

// Loads an app's icon at `pixels` x `pixels` from the shell, by the app ID the taskbar button carries
// in its automation ID ("Appid: <AppUserModelID or known-folder path>"). The taskbar itself only
// holds 24 px bitmaps, which look soft when magnified. Returns nullptr if the shell has no icon.
// Runs on the calling (XAML) thread; usually a few milliseconds, served from the shell's icon cache.
wuxm::ImageSource LoadAppIcon(const std::wstring& appId, int pixels);

// The app ID from a taskbar button's automation ID, or empty for buttons that are not apps.
std::wstring AppIdFromAutomationId(const std::wstring& automationId);

}  // namespace vitrail::tap
