#include "settings_window.h"

// windows.h defines GetCurrentTime as a macro, which clashes with WinRT headers.
#undef GetCurrentTime

#include <unknwn.h>

#include <dwmapi.h>
#include <shellapi.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Media.h>

#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "../shared/glass_settings.h"
#include "../shared/log.h"
#include "../shared/paths.h"
#include "icon.h"
#include "clipboard/clipboard_settings.h"
#include "monitor/monitor_settings.h"
#include "settings.h"

namespace vitrail {
namespace {

namespace wux = winrt::Windows::UI::Xaml;
namespace wuxc = winrt::Windows::UI::Xaml::Controls;
namespace wuxcp = winrt::Windows::UI::Xaml::Controls::Primitives;
namespace wuxh = winrt::Windows::UI::Xaml::Hosting;
namespace wuxm = winrt::Windows::UI::Xaml::Media;
using winrt::Windows::UI::Color;

constexpr UINT_PTR kSaveTimer = 1;
constexpr UINT kSaveDelayMs = 80;  // while dragging a slider: save (and so restyle) at most this often

Color ToColor(UINT32 argb) {
  return {static_cast<uint8_t>(argb >> 24), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8),
          static_cast<uint8_t>(argb)};
}

UINT32 FromColor(Color c) {
  return (static_cast<UINT32>(c.A) << 24) | (static_cast<UINT32>(c.R) << 16) | (static_cast<UINT32>(c.G) << 8) | c.B;
}

UINT32 WithAlpha(UINT32 argb, int percent) {
  const UINT32 a = static_cast<UINT32>(std::lround(std::clamp(percent, 0, 100) * 2.55));
  return (a << 24) | (argb & 0x00FFFFFFu);
}

int AlphaPercent(UINT32 argb) { return static_cast<int>(std::lround((argb >> 24) / 2.55)); }

bool AppsUseLightTheme() {
  DWORD value = 1, size = sizeof(value);
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
  return value != 0;
}

// ---------------------------------------------------------------------------------------------------
// The page, as XAML. Rows are a label (and a line of explanation) on the left, a control on the right.

std::wstring Attr(const wchar_t* name, const std::wstring& value) { return L" " + std::wstring(name) + L"=\"" + value + L"\""; }

std::wstring Row(const wchar_t* name, const wchar_t* label, const wchar_t* detail, const std::wstring& control) {
  std::wstring x = L"<Grid";
  if (name) x += Attr(L"x:Name", std::wstring(name) + L"Row");
  x += LR"( Padding="0,10" ColumnSpacing="20"><Grid.ColumnDefinitions><ColumnDefinition Width="*"/>)"
       LR"(<ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions><StackPanel VerticalAlignment="Center"><TextBlock)";
  if (name) x += Attr(L"x:Name", std::wstring(name) + L"Label");
  x += Attr(L"Text", label) + LR"( TextWrapping="Wrap"/>)";
  if (detail) {
    x += LR"(<TextBlock Style="{StaticResource CaptionTextBlockStyle}" Opacity="0.7" TextWrapping="Wrap")" +
         Attr(L"Text", detail) + L"/>";
  }
  x += LR"(</StackPanel><StackPanel Grid.Column="1" Orientation="Horizontal" Spacing="10" VerticalAlignment="Center">)" +
       control + L"</StackPanel></Grid>";
  return x;
}

std::wstring SliderXaml(const wchar_t* name, int min, int max) {
  return L"<Slider" + Attr(L"x:Name", name) + Attr(L"Minimum", std::to_wstring(min)) +
         Attr(L"Maximum", std::to_wstring(max)) + LR"( StepFrequency="1" Width="220" VerticalAlignment="Center"/>)" +
         L"<TextBlock" + Attr(L"x:Name", std::wstring(name) + L"Value") +
         LR"( Width="52" TextAlignment="Right" VerticalAlignment="Center"/>)";
}

std::wstring ToggleXaml(const wchar_t* name) {
  return L"<ToggleSwitch" + Attr(L"x:Name", name) + LR"( MinWidth="0" Margin="0,0,-40,0"/>)";
}

std::wstring ComboXaml(const wchar_t* name, std::initializer_list<const wchar_t*> items) {
  std::wstring x = L"<ComboBox" + Attr(L"x:Name", name) + LR"( Width="240">)";
  for (const auto* item : items) x += L"<ComboBoxItem" + Attr(L"Content", item) + L"/>";
  return x + L"</ComboBox>";
}

std::wstring SwatchXaml(const wchar_t* name) {
  return L"<Button" + Attr(L"x:Name", name) + LR"( Padding="3" MinWidth="0"><Border)" +
         Attr(L"x:Name", std::wstring(name) + L"Swatch") +
         LR"( Width="64" Height="26" CornerRadius="4" BorderThickness="1" BorderBrush="#50808080"/></Button>)";
}

std::wstring Card(const wchar_t* title, std::initializer_list<std::wstring> rows) {
  std::wstring x = LR"(<TextBlock Style="{StaticResource SubtitleTextBlockStyle}" Margin="0,26,0,8")" +
                   Attr(L"Text", title) +
                   LR"(/><Border Background="{ThemeResource CardBg}" BorderBrush="{ThemeResource CardStroke}" )"
                   LR"(BorderThickness="1" CornerRadius="8" Padding="18,4"><StackPanel>)";
  for (const auto& row : rows) x += row;
  return x + L"</StackPanel></Border>";
}

std::wstring PageXaml() {
  std::wstring x =
      LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" )"
      LR"(xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">)"
      LR"(<Grid.Resources><ResourceDictionary><ResourceDictionary.ThemeDictionaries>)"
      LR"(<ResourceDictionary x:Key="Dark"><SolidColorBrush x:Key="WindowBg" Color="#FF202020"/>)"
      LR"(<SolidColorBrush x:Key="CardBg" Color="#FF2B2B2B"/><SolidColorBrush x:Key="CardStroke" Color="#FF1D1D1D"/>)"
      LR"(</ResourceDictionary>)"
      LR"(<ResourceDictionary x:Key="Light"><SolidColorBrush x:Key="WindowBg" Color="#FFF3F3F3"/>)"
      LR"(<SolidColorBrush x:Key="CardBg" Color="#FFFBFBFB"/><SolidColorBrush x:Key="CardStroke" Color="#FFE5E5E5"/>)"
      LR"(</ResourceDictionary></ResourceDictionary.ThemeDictionaries></ResourceDictionary></Grid.Resources>)"
      LR"(<Grid.RowDefinitions><RowDefinition Height="*"/><RowDefinition Height="Auto"/></Grid.RowDefinitions>)"
      LR"(<Border Grid.RowSpan="2" Background="{ThemeResource WindowBg}"/>)"
      LR"(<ScrollViewer VerticalScrollBarVisibility="Auto"><StackPanel MaxWidth="720" Margin="36,26,36,36">)"
      LR"(<TextBlock Text="Vitrail settings" Style="{StaticResource TitleTextBlockStyle}"/>)"
      LR"(<TextBlock Text="Changes show on the taskbar as you make them." Opacity="0.7" Margin="0,4,0,0"/>)"
      // Preview: a pill over a colourful backdrop, so blur, tint, rim and outline are visible.
      LR"(<Grid Height="120" CornerRadius="8" Margin="0,18,0,0">)"
      LR"(<Grid.Background><LinearGradientBrush StartPoint="0,0" EndPoint="1,1">)"
      LR"(<GradientStop Color="#FF1F4E79" Offset="0"/><GradientStop Color="#FF6A3E8C" Offset="0.55"/>)"
      LR"(<GradientStop Color="#FFE07A5F" Offset="1"/></LinearGradientBrush></Grid.Background>)"
      LR"(<Ellipse Width="96" Height="96" Fill="#FFF2CC8F" HorizontalAlignment="Left" Margin="90,0,0,0"/>)"
      LR"(<Rectangle Width="140" Height="22" Fill="#FF81B29A" RadiusX="11" RadiusY="11" HorizontalAlignment="Right" )"
      LR"(Margin="0,0,110,0" RenderTransformOrigin="0.5,0.5"><Rectangle.RenderTransform><RotateTransform Angle="-18"/>)"
      LR"(</Rectangle.RenderTransform></Rectangle>)"
      LR"(<Grid x:Name="PreviewPill" Height="44" HorizontalAlignment="Center" VerticalAlignment="Center">)"
      LR"(<Border x:Name="PreviewBlur"/><Border x:Name="PreviewTint" BorderThickness="1"/><Border x:Name="PreviewOutline"/>)"
      LR"(<StackPanel x:Name="PreviewIcons" Orientation="Horizontal" Spacing="20" VerticalAlignment="Center">)"
      LR"(<FontIcon FontFamily="Segoe Fluent Icons" Glyph="&#xE782;" FontSize="20"/>)"
      LR"(<FontIcon FontFamily="Segoe Fluent Icons" Glyph="&#xE8B7;" FontSize="20"/>)"
      LR"(<FontIcon FontFamily="Segoe Fluent Icons" Glyph="&#xE774;" FontSize="20"/>)"
      LR"(<FontIcon FontFamily="Segoe Fluent Icons" Glyph="&#xE715;" FontSize="20"/>)"
      LR"(<FontIcon FontFamily="Segoe Fluent Icons" Glyph="&#xE8D6;" FontSize="20"/>)"
      LR"(</StackPanel></Grid>)"
      LR"(<TextBlock Text="Preview" Foreground="#CCFFFFFF" FontSize="12" Margin="12,8" HorizontalAlignment="Left" )"
      LR"(VerticalAlignment="Top"/></Grid>)";

  x += Card(L"Presets",
            {Row(nullptr, L"Look", L"Applies a preset's glass, colours and shape. Magnify and the highlights stay.",
                 LR"(<ComboBox x:Name="PresetBox" Width="240" PlaceholderText="Choose a preset"/>)"
                 LR"(<Button x:Name="DeletePreset" Content="Delete" IsEnabled="False"/>)"),
             Row(nullptr, L"Save the current look", nullptr,
                 LR"(<TextBox x:Name="PresetName" Width="240" PlaceholderText="Preset name" MaxLength="40"/>)"
                 LR"(<Button x:Name="SavePreset" Content="Save" IsEnabled="False"/>)")});

  x += Card(L"Glass",
            {Row(nullptr, L"Blur", L"Windows' acrylic is the lightest blur Windows allows.",
                 ComboXaml(L"BlurBox", {L"Windows acrylic", L"Acrylic plus extra blur", L"No blur"})),
             Row(L"BlurAmount", L"Extra blur",
                 L"Vitrail's own pills and panels only. The taskbar, Start and Quick Settings keep Windows' blur.",
                 SliderXaml(L"BlurAmount", 1, 60))});

  x += Card(L"Colour",
            {Row(nullptr, L"Tint colour from", nullptr,
                 ComboXaml(L"TintSourceBox", {L"A colour I pick", L"The Windows accent colour"})),
             Row(L"Tint", L"Tint", L"Laid over the blur. Its transparency sets how much shows through.",
                 SwatchXaml(L"Tint")),
             Row(L"TintOpacity", L"Tint opacity", L"How strongly the accent colour covers the blur.",
                 SliderXaml(L"TintOpacity", 0, 100)),
             Row(nullptr, L"Different tint in light mode", L"Switches automatically with Windows' light and dark mode.",
                 ToggleXaml(L"LightTintToggle")),
             Row(L"TintLight", L"Tint in light mode", nullptr, SwatchXaml(L"TintLight")),
             Row(L"TintLightOpacity", L"Tint opacity in light mode", nullptr, SliderXaml(L"TintLightOpacity", 0, 100)),
             Row(nullptr, L"Rim light", L"The light edge along the top of each pill.", SliderXaml(L"RimLight", 0, 100)),
             Row(nullptr, L"Rim light colour", nullptr, SwatchXaml(L"RimColor")),
             Row(nullptr, L"Outline", L"A border around each pill.", SliderXaml(L"OutlineWidth", 0, 4)),
             Row(L"OutlineColor", L"Outline colour", nullptr, SwatchXaml(L"OutlineColor"))});

  x += Card(L"Shape",
            {Row(nullptr, L"App buttons as a pill", L"Fully rounded ends. Off: the corner radius below.",
                 ToggleXaml(L"PillAppsToggle")),
             Row(nullptr, L"Widgets button as a pill", nullptr, ToggleXaml(L"PillWidgetsToggle")),
             Row(nullptr, L"Tray and clock as a pill", nullptr, ToggleXaml(L"PillTrayToggle")),
             Row(nullptr, L"System monitor and clipboard as pills", nullptr, ToggleXaml(L"PillMonitorToggle")),
             Row(nullptr, L"Media as a pill", nullptr, ToggleXaml(L"PillMediaToggle")),
             Row(L"Corner", L"Corner radius", L"For the parts that aren't pills, and the panels.",
                 SliderXaml(L"Corner", 0, 32)),
             Row(nullptr, L"Gap above and below", L"The floating look.", SliderXaml(L"Inset", 0, 16)),
             Row(nullptr, L"Space around the icons", nullptr, SliderXaml(L"Padding", 0, 24)),
             Row(nullptr, L"Split groups wider apart than", L"Icons further apart get separate pills.",
                 SliderXaml(L"GroupGap", 0, 200))});

  x += Card(L"Taskbar icons",
            {Row(nullptr, L"Magnify", L"Icons near the pointer grow and pop out, like the macOS Dock. 0 is off.",
                 SliderXaml(L"Magnify", 0, 150)),
             Row(nullptr, L"Round highlights", L"A circle behind the active app instead of Windows' square.",
                 ToggleXaml(L"RoundHighlightsToggle")),
             Row(nullptr, L"Hover highlight", L"Windows' lighter highlight while the pointer is over an app.",
                 ToggleXaml(L"HoverHighlightToggle")),
             Row(nullptr, L"Active app highlight",
                 L"The highlight behind the app in front. Off: only its running indicator shows it.",
                 ToggleXaml(L"ActiveHighlightToggle")),
             Row(nullptr, L"Hover indicator",
                 L"The indicator under the icon you point at grows into a bright bar. Needs Magnify.",
                 ToggleXaml(L"HoverIndicatorToggle")),
             Row(nullptr, L"Hover glow", L"A soft light behind the icon under the pointer. Needs Magnify.",
                 ToggleXaml(L"HoverGlowToggle"))});

  x += Card(L"Full-screen apps",
            {Row(nullptr, L"Bottom edge of the screen",
                 L"What comes up over a full-screen app when you move the pointer there.",
                 ComboXaml(L"FullscreenBarBox", {L"Only the app icons", L"The whole taskbar", L"Nothing"}))});

  x += Card(L"Start and Quick Settings",
            {Row(nullptr, L"Glass on Start",
                 L"The same tint, rim light, outline and corners as the taskbar, on Windows' own blur (the extra "
                 L"blur can't apply there).",
                 ToggleXaml(L"StartGlassToggle")),
             Row(nullptr, L"Glass on Quick Settings", L"The panel that opens with Win+A.",
                 ToggleXaml(L"QuickSettingsGlassToggle"))});

  x += Card(L"System monitor",
            {Row(nullptr, L"Show the monitor pill", L"CPU, memory and network on the taskbar.",
                 ToggleXaml(L"MonitorToggle")),
             Row(L"MonitorPos", L"Position", nullptr, ComboXaml(L"MonitorPosBox", {L"Automatic", L"Right", L"Left"})),
             Row(nullptr, L"Folded", L"Shows only CPU and memory. The arrow on the pill switches this too.",
                 ToggleXaml(L"MonitorFoldedToggle"))});

  x += Card(L"Media",
            {Row(nullptr, L"Show the media pill",
                 L"Cover art, playback controls and the volume mixer, next to the Widgets button while an app plays.",
                 ToggleXaml(L"MediaToggle"))});

  x += Card(L"Clipboard history",
            {Row(nullptr, L"Keep a history", L"Text and images you copy, stored encrypted on this PC. Open it with Win+Alt+V.",
                 ToggleXaml(L"ClipToggle")),
             Row(nullptr, L"Show the clipboard button", L"On the taskbar, next to the monitor pill.",
                 ToggleXaml(L"ClipPillToggle")),
             Row(nullptr, L"Keep images", nullptr, ToggleXaml(L"ClipImagesToggle")),
             Row(nullptr, L"Paste when you choose an item", L"Off: it is only copied.", ToggleXaml(L"ClipPasteToggle")),
             Row(nullptr, L"Keep", L"Older items are deleted. Pinned items always stay.",
                 ComboXaml(L"ClipItemsBox", {L"The last 50 items", L"The last 100 items", L"The last 200 items",
                                             L"The last 500 items"})),
             Row(nullptr, L"For", nullptr,
                 ComboXaml(L"ClipDaysBox", {L"1 day", L"7 days", L"30 days", L"90 days", L"As long as they fit"})),
             Row(nullptr, L"Delete the history", L"Everything, pinned items too. This can't be undone.",
                 LR"(<Button x:Name="ClipClear" Content="Delete"/>)")});

  x += Card(L"Startup",
            {Row(nullptr, L"Start with Windows", L"Starts Vitrail when you sign in.", ToggleXaml(L"StartWithWindowsToggle")),
             Row(nullptr, L"Start in the tray", L"Off: this window opens whenever Vitrail starts.",
                 ToggleXaml(L"StartInTrayToggle"))});

  x += LR"(</StackPanel></ScrollViewer>)"
       LR"(<Border Grid.Row="1" Background="{ThemeResource CardBg}" BorderBrush="{ThemeResource CardStroke}" )"
       LR"(BorderThickness="0,1,0,0" Padding="36,12"><Grid ColumnSpacing="12">)"
       LR"(<Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>)"
       LR"(<TextBlock x:Name="Status" VerticalAlignment="Center" Opacity="0.7" TextTrimming="CharacterEllipsis"/>)"
       LR"(<StackPanel Grid.Column="1" Orientation="Horizontal" Spacing="8">)"
       LR"(<Button x:Name="EditIni" Content="Edit settings.ini"/>)"
       LR"(<Button x:Name="ResetAll" Content="Reset to defaults"/>)"
       LR"(<Button x:Name="UndoAll" Content="Undo changes" IsEnabled="False"/>)"
       LR"(</StackPanel></Grid></Border></Grid>)";
  return x;
}

// ---------------------------------------------------------------------------------------------------

constexpr int kClipItems[] = {50, 100, 200, 500};
constexpr int kClipDays[] = {1, 7, 30, 90, 0};

// The position of `value` in `choices`, or -1 (nothing selected) for a value set by hand in settings.ini.
template <size_t N>
int ChoiceOf(const int (&choices)[N], int value) {
  const auto it = std::find(std::begin(choices), std::end(choices), value);
  return it == std::end(choices) ? -1 : static_cast<int>(it - std::begin(choices));
}

struct Other {  // the settings outside [Glass] that the window edits
  bool monitorOn = true;
  int monitorPos = 0;  // 0 automatic, 1 right, 2 left
  bool monitorFolded = false;
  bool mediaOn = true;
  clipboard::ClipboardSettings clip;
  bool startWithWindows = true;
  bool startInTray = true;
  bool operator==(const Other&) const = default;

  static Other Load() {
    Other o;
    const auto monitor = monitor::MonitorSettings::Load();
    o.monitorOn = monitor.enabled;
    o.monitorPos = monitor.position == monitor::MonitorSettings::Position::Right  ? 1
                   : monitor.position == monitor::MonitorSettings::Position::Left ? 2
                                                                                  : 0;
    o.monitorFolded = monitor.folded;
    o.mediaOn = GetPrivateProfileIntW(L"Media", L"Enabled", 1, DataFile(L"settings.ini").c_str()) != 0;
    o.clip = clipboard::ClipboardSettings::Load();
    const auto general = Settings::Load();
    o.startWithWindows = general.startWithWindows;
    o.startInTray = general.startInTray;
    return o;
  }
  void SaveChanges(const Other& before) const {
    const std::wstring path = DataFile(L"settings.ini");
    auto put = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) {
      WritePrivateProfileStringW(section, key, value, path.c_str());
    };
    if (monitorOn != before.monitorOn) put(L"Monitor", L"Enabled", monitorOn ? L"1" : L"0");
    if (monitorPos != before.monitorPos) {
      put(L"Monitor", L"Position", monitorPos == 1 ? L"right" : monitorPos == 2 ? L"left" : L"auto");
    }
    if (monitorFolded != before.monitorFolded) put(L"Monitor", L"Folded", monitorFolded ? L"1" : L"0");
    if (mediaOn != before.mediaOn) put(L"Media", L"Enabled", mediaOn ? L"1" : L"0");
    auto putClip = [&](const wchar_t* key, int value, int old) {
      if (value != old) put(L"Clipboard", key, std::to_wstring(value).c_str());
    };
    putClip(L"Enabled", clip.enabled, before.clip.enabled);
    putClip(L"Pill", clip.pill, before.clip.pill);
    putClip(L"Images", clip.images, before.clip.images);
    putClip(L"PasteOnClick", clip.pasteOnClick, before.clip.pasteOnClick);
    putClip(L"MaxItems", clip.maxItems, before.clip.maxItems);
    putClip(L"KeepDays", clip.keepDays, before.clip.keepDays);
    if (startWithWindows != before.startWithWindows) put(L"General", L"StartWithWindows", startWithWindows ? L"1" : L"0");
    if (startInTray != before.startInTray) put(L"General", L"StartInTray", startInTray ? L"1" : L"0");
  }
};

struct Preset {
  std::wstring name;
  bool builtIn = false;
  GlassSettings look;
};

std::vector<Preset> BuiltInPresets() {
  using B = GlassSettings::Blur;
  std::vector<Preset> list;
  auto add = [&](const wchar_t* name, const std::function<void(GlassSettings&)>& change) {
    GlassSettings g;
    change(g);
    g.Resolve();
    list.push_back({name, true, g});
  };
  add(L"Vitrail default", [](GlassSettings&) {});
  add(L"Clear", [](GlassSettings& g) {
    g.tintDark = 0x0A000000;
    g.rimLight = 40;
  });
  add(L"Frosted", [](GlassSettings& g) {
    g.blur = B::Gaussian;
    g.blurAmount = 30;
    g.tintDark = 0x30FFFFFF;
    g.lightTint = true;
    g.tintLight = 0x66FFFFFF;
    g.rimLight = 50;
    g.outlineWidth = 1;
    g.outlineColor = 0x26FFFFFF;
  });
  add(L"Smoke", [](GlassSettings& g) {
    g.tintDark = 0xA010101A;
    g.rimLight = 15;
  });
  add(L"Accent glow", [](GlassSettings& g) {
    g.tintSource = GlassSettings::TintSource::Accent;
    g.tintDark = 0x66000000;
    g.tintLight = 0x66000000;
    g.rimLight = 45;
    g.outlineWidth = 1;
    g.outlineColor = 0x33FFFFFF;
  });
  add(L"Outlined", [](GlassSettings& g) {
    g.tintDark = 0x1A000000;
    g.rimLight = 0;
    g.outlineWidth = 1;
    g.outlineColor = 0x73FFFFFF;
  });
  add(L"Solid", [](GlassSettings& g) {
    g.blur = B::None;
    g.tintDark = 0xF01C1C1F;
    g.lightTint = true;
    g.tintLight = 0xF0F3F3F3;
    g.rimLight = 10;
    g.cornerRadius = 10;
    g.pillApps = g.pillWidgets = g.pillTray = g.pillMonitor = g.pillMedia = false;
  });
  return list;
}

std::wstring PresetsPath() { return DataFile(L"presets.ini"); }

// Windows writes an ini file in the PC's old 8-bit code page unless it starts with a UTF-16 mark, and then
// a preset name in another script turns into question marks. Gives the file that mark, keeping its content.
void MakePresetsUnicode() {
  const std::wstring path = PresetsPath();
  std::string old;
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    LARGE_INTEGER size{};
    DWORD read = 0;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart < 16 * 1024 * 1024;
    if (ok) {
      old.resize(static_cast<size_t>(size.QuadPart));
      ok = ReadFile(file, old.data(), static_cast<DWORD>(old.size()), &read, nullptr) && read == old.size();
    }
    CloseHandle(file);
    if (!ok || old.starts_with("\xFF\xFE")) return;
  } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
    return;
  }
  std::wstring text(1, L'\xFEFF');
  if (!old.empty()) {
    const int length = MultiByteToWideChar(CP_ACP, 0, old.data(), static_cast<int>(old.size()), nullptr, 0);
    text.resize(1 + static_cast<size_t>(length));
    MultiByteToWideChar(CP_ACP, 0, old.data(), static_cast<int>(old.size()), text.data() + 1, length);
  }
  // Under another name first, so a full disk can't cost anyone their presets.
  const std::wstring temp = path + L".tmp";
  file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  const DWORD bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
  DWORD written = 0;
  const bool ok = WriteFile(file, text.data(), bytes, &written, nullptr) && written == bytes;
  CloseHandle(file);
  if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(temp.c_str());
}

std::vector<std::wstring> OwnPresetNames() {
  std::vector<wchar_t> buf(32768);
  const DWORD n = GetPrivateProfileSectionNamesW(buf.data(), static_cast<DWORD>(buf.size()), PresetsPath().c_str());
  std::vector<std::wstring> names;
  for (const wchar_t* p = buf.data(); p < buf.data() + n && *p; p += wcslen(p) + 1) names.emplace_back(p);
  return names;
}

// A preset name that works as an ini section: no brackets or control characters, trimmed.
std::wstring CleanName(std::wstring name) {
  std::erase_if(name, [](wchar_t c) { return c == L'[' || c == L']' || c < 32; });
  const auto first = name.find_first_not_of(L' ');
  if (first == std::wstring::npos) return {};
  return name.substr(first, name.find_last_not_of(L' ') - first + 1);
}

// ---------------------------------------------------------------------------------------------------

class SettingsWindow {
 public:
  int Run(HINSTANCE instance);

 private:
  static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

  template <typename T>
  T Find(const wchar_t* name) const {
    return root_.FindName(name).as<T>();
  }
  void Wire();
  void WireSlider(const wchar_t* name, std::function<void(int)> set);
  void WireToggle(const wchar_t* name, std::function<void(bool)> set);
  struct Picker {  // a colour picker, made the first time its flyout opens (they are heavy)
    wuxc::ColorPicker control{nullptr};
    bool alpha = true;
    std::function<UINT32()> get;
    std::function<void(UINT32)> set;
  };
  void WirePicker(const wchar_t* button, Picker& picker);
  void ShowValues();  // every control from the model
  void Refresh();     // what depends on the values: visibility, labels, swatches, preview
  void UpdatePreview();
  void Changed();     // the user changed the model: refresh, and save shortly
  void SaveNow();
  void ApplyTheme();
  void LoadPresets(const std::wstring& select = {});
  void SetStatus(const std::wstring& text);

  HWND hwnd_ = nullptr;
  HWND island_ = nullptr;
  HICON icon_ = nullptr;
  wuxh::WindowsXamlManager manager_{nullptr};
  wuxh::DesktopWindowXamlSource source_{nullptr};
  wuxc::Grid root_{nullptr};
  bool loading_ = false;  // setting controls from the model: their change events are ours
  bool savePending_ = false;

  GlassSettings glass_, saved_, original_;
  Other other_, savedOther_, originalOther_;
  std::vector<Preset> presets_;
  Picker tintPicker_, tintLightPicker_, rimPicker_, outlinePicker_;
};

int SettingsWindow::Run(HINSTANCE instance) {
  winrt::init_apartment(winrt::apartment_type::single_threaded);
  manager_ = wuxh::WindowsXamlManager::InitializeForCurrentThread();

  icon_ = CreateAppIcon(GetSystemMetricsForDpi(SM_CXICON, GetDpiForSystem()));
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = StaticWndProc;
  wc.hInstance = instance;
  wc.hIcon = icon_;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kSettingsWindowClass;
  RegisterClassExW(&wc);

  // About 760 x 900 DIPs, centred on the monitor under the pointer, no taller than its work area.
  POINT pt{};
  GetCursorPos(&pt);
  MONITORINFO mi{sizeof(mi)};
  GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
  const float scale = GetDpiForSystem() / 96.0f;
  const RECT work = mi.rcWork;
  const int w = std::min<int>(static_cast<int>(760 * scale), work.right - work.left);
  const int h = std::min<int>(static_cast<int>(900 * scale), work.bottom - work.top);
  const int x = work.left + (work.right - work.left - w) / 2;
  const int y = work.top + (work.bottom - work.top - h) / 2;
  if (!CreateWindowExW(0, kSettingsWindowClass, L"Vitrail settings", WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr,
                       nullptr, instance, this)) {
    Log(L"Settings window: CreateWindowEx failed (%lu).", GetLastError());
    return 1;
  }

  source_ = wuxh::DesktopWindowXamlSource();
  auto native = source_.as<IDesktopWindowXamlSourceNative>();
  winrt::check_hresult(native->AttachToWindow(hwnd_));
  winrt::check_hresult(native->get_WindowHandle(&island_));

  glass_ = saved_ = original_ = GlassSettings::Load();
  other_ = savedOther_ = originalOther_ = Other::Load();

  root_ = wux::Markup::XamlReader::Load(PageXaml()).as<wuxc::Grid>();
  ApplyTheme();
  Wire();
  LoadPresets();
  ShowValues();
  SetStatus(FindWindowW(kMainWindowClass, nullptr) ? L"Changes apply right away."
                                                   : L"Vitrail isn't running: changes apply when it starts.");
  source_.Content(root_);

  RECT client{};
  GetClientRect(hwnd_, &client);
  SetWindowPos(island_, nullptr, 0, 0, client.right, client.bottom, SWP_SHOWWINDOW | SWP_NOZORDER);
  ShowWindow(hwnd_, SW_SHOWNORMAL);
  SetForegroundWindow(hwnd_);
  Log(L"Settings window opened.");

  auto native2 = source_.as<IDesktopWindowXamlSourceNative2>();
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    BOOL handled = FALSE;
    native2->PreTranslateMessage(&msg, &handled);
    if (!handled) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  if (icon_) DestroyIcon(icon_);
  return 0;
}

LRESULT CALLBACK SettingsWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  SettingsWindow* self = nullptr;
  if (msg == WM_NCCREATE) {
    self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  } else {
    self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  }
  if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
  try {
    return self->WndProc(msg, wp, lp);
  } catch (...) {
    Log(L"Settings window: error 0x%08X (message %u).", static_cast<unsigned>(winrt::to_hresult()), msg);
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

LRESULT SettingsWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_SIZE:
      if (island_) SetWindowPos(island_, nullptr, 0, 0, LOWORD(lp), HIWORD(lp), SWP_NOZORDER);
      return 0;
    case WM_SETFOCUS:
      if (island_) SetFocus(island_);
      return 0;
    case WM_GETMINMAXINFO: {
      const float scale = GetDpiForWindow(hwnd_) / 96.0f;
      auto* info = reinterpret_cast<MINMAXINFO*>(lp);
      info->ptMinTrackSize = {static_cast<LONG>(640 * scale), static_cast<LONG>(480 * scale)};
      return 0;
    }
    case WM_DPICHANGED: {
      const auto* r = reinterpret_cast<const RECT*>(lp);
      SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
      return 0;
    }
    case WM_SETTINGCHANGE:
      if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0 && root_) {
        ApplyTheme();
        glass_.Resolve();
        Refresh();
      }
      return 0;
    case WM_DWMCOLORIZATIONCOLORCHANGED:
      if (root_) {
        glass_.Resolve();
        Refresh();
      }
      return 0;
    case WM_TIMER:
      if (wp == kSaveTimer) SaveNow();
      return 0;
    case WM_CLOSE:
      if (savePending_) SaveNow();
      DestroyWindow(hwnd_);
      return 0;
    case WM_DESTROY:
      if (source_) source_.Close();
      source_ = nullptr;
      island_ = nullptr;
      Log(L"Settings window closed.");
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

void SettingsWindow::ApplyTheme() {
  const bool light = AppsUseLightTheme();
  root_.RequestedTheme(light ? wux::ElementTheme::Light : wux::ElementTheme::Dark);
  const BOOL dark = light ? FALSE : TRUE;
  DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
}

void SettingsWindow::WireSlider(const wchar_t* name, std::function<void(int)> set) {
  Find<wuxc::Slider>(name).ValueChanged([this, set](const auto&, const wuxcp::RangeBaseValueChangedEventArgs& e) {
    if (loading_) return;
    set(static_cast<int>(std::lround(e.NewValue())));
    Changed();
  });
}

void SettingsWindow::WireToggle(const wchar_t* name, std::function<void(bool)> set) {
  auto toggle = Find<wuxc::ToggleSwitch>(name);
  toggle.Toggled([this, set, toggle](const auto&, const auto&) {
    if (loading_) return;
    set(toggle.IsOn());
    Changed();
  });
}

// A colour swatch button that opens a colour picker.
void SettingsWindow::WirePicker(const wchar_t* button, Picker& picker) {
  wuxc::Flyout flyout;
  flyout.Opening([this, &picker](const auto& sender, const auto&) {
    if (!picker.control) {
      const auto flyout = sender.template as<wuxc::Flyout>();
      wuxc::ColorPicker control;
      control.IsAlphaEnabled(picker.alpha);
      control.IsAlphaTextInputVisible(picker.alpha);
      control.IsAlphaSliderVisible(picker.alpha);
      control.IsMoreButtonVisible(false);
      control.IsColorChannelTextInputVisible(false);
      control.IsHexInputVisible(true);
      control.ColorChanged([this, &picker](const auto&, const wuxc::ColorChangedEventArgs& e) {
        if (loading_) return;
        picker.set(FromColor(e.NewColor()));
        Changed();
      });
      picker.control = control;
      flyout.Content(control);
    }
    loading_ = true;
    picker.control.Color(ToColor(picker.get()));
    loading_ = false;
  });
  Find<wuxc::Button>(button).Flyout(flyout);
}

void SettingsWindow::Wire() {
  using B = GlassSettings::Blur;
  Find<wuxc::ComboBox>(L"BlurBox").SelectionChanged([this](const auto& sender, const auto&) {
    if (loading_) return;
    const int i = sender.template as<wuxc::ComboBox>().SelectedIndex();
    glass_.blur = i == 1 ? B::Gaussian : i == 2 ? B::None : B::Acrylic;
    Changed();
  });
  WireSlider(L"BlurAmount", [this](int v) { glass_.blurAmount = v; });

  Find<wuxc::ComboBox>(L"TintSourceBox").SelectionChanged([this](const auto& sender, const auto&) {
    if (loading_) return;
    glass_.tintSource = sender.template as<wuxc::ComboBox>().SelectedIndex() == 1 ? GlassSettings::TintSource::Accent
                                                                                 : GlassSettings::TintSource::Custom;
    Changed();
  });
  tintPicker_ = {nullptr, true, [this] { return glass_.tintDark; }, [this](UINT32 c) { glass_.tintDark = c; }};
  tintLightPicker_ = {nullptr, true, [this] { return glass_.tintLight; }, [this](UINT32 c) { glass_.tintLight = c; }};
  rimPicker_ = {nullptr, false, [this] { return glass_.rimColor; },
                [this](UINT32 c) { glass_.rimColor = c | 0xFF000000u; }};
  outlinePicker_ = {nullptr, true, [this] { return glass_.outlineColor; },
                    [this](UINT32 c) { glass_.outlineColor = c; }};
  WirePicker(L"Tint", tintPicker_);
  WirePicker(L"TintLight", tintLightPicker_);
  WirePicker(L"RimColor", rimPicker_);
  WirePicker(L"OutlineColor", outlinePicker_);
  WireSlider(L"TintOpacity", [this](int v) { glass_.tintDark = WithAlpha(glass_.tintDark, v); });
  WireSlider(L"TintLightOpacity", [this](int v) { glass_.tintLight = WithAlpha(glass_.tintLight, v); });
  WireToggle(L"LightTintToggle", [this](bool on) { glass_.lightTint = on; });
  WireSlider(L"RimLight", [this](int v) { glass_.rimLight = v; });
  WireSlider(L"OutlineWidth", [this](int v) { glass_.outlineWidth = v; });

  WireToggle(L"PillAppsToggle", [this](bool on) { glass_.pillApps = on; });
  WireToggle(L"PillWidgetsToggle", [this](bool on) { glass_.pillWidgets = on; });
  WireToggle(L"PillTrayToggle", [this](bool on) { glass_.pillTray = on; });
  WireToggle(L"PillMonitorToggle", [this](bool on) { glass_.pillMonitor = on; });
  WireToggle(L"PillMediaToggle", [this](bool on) { glass_.pillMedia = on; });
  WireSlider(L"Corner", [this](int v) { glass_.cornerRadius = v; });
  WireSlider(L"Inset", [this](int v) { glass_.inset = v; });
  WireSlider(L"Padding", [this](int v) { glass_.padding = v; });
  WireSlider(L"GroupGap", [this](int v) { glass_.groupGap = v; });

  WireSlider(L"Magnify", [this](int v) { glass_.magnify = v; });
  WireToggle(L"RoundHighlightsToggle", [this](bool on) { glass_.roundHighlights = on; });
  WireToggle(L"HoverHighlightToggle", [this](bool on) { glass_.hoverHighlight = on; });
  WireToggle(L"ActiveHighlightToggle", [this](bool on) { glass_.activeHighlight = on; });
  WireToggle(L"HoverGlowToggle", [this](bool on) { glass_.hoverGlow = on; });
  WireToggle(L"HoverIndicatorToggle", [this](bool on) { glass_.hoverIndicator = on; });
  Find<wuxc::ComboBox>(L"FullscreenBarBox").SelectionChanged([this](const auto& sender, const auto&) {
    const int i = sender.template as<wuxc::ComboBox>().SelectedIndex();
    if (loading_ || i < 0) return;
    glass_.fullscreenBar = i == 1   ? BarOverFullscreen::Whole
                           : i == 2 ? BarOverFullscreen::Off
                                    : BarOverFullscreen::Apps;
    Changed();
  });
  WireToggle(L"StartGlassToggle", [this](bool on) { glass_.startGlass = on; });
  WireToggle(L"QuickSettingsGlassToggle", [this](bool on) { glass_.quickSettingsGlass = on; });

  WireToggle(L"MonitorToggle", [this](bool on) { other_.monitorOn = on; });
  Find<wuxc::ComboBox>(L"MonitorPosBox").SelectionChanged([this](const auto& sender, const auto&) {
    if (loading_) return;
    other_.monitorPos = std::max(0, sender.template as<wuxc::ComboBox>().SelectedIndex());
    Changed();
  });
  WireToggle(L"MonitorFoldedToggle", [this](bool on) { other_.monitorFolded = on; });
  WireToggle(L"MediaToggle", [this](bool on) { other_.mediaOn = on; });
  WireToggle(L"ClipToggle", [this](bool on) { other_.clip.enabled = on; });
  WireToggle(L"ClipPillToggle", [this](bool on) { other_.clip.pill = on; });
  WireToggle(L"ClipImagesToggle", [this](bool on) { other_.clip.images = on; });
  WireToggle(L"ClipPasteToggle", [this](bool on) { other_.clip.pasteOnClick = on; });
  Find<wuxc::ComboBox>(L"ClipItemsBox").SelectionChanged([this](const auto& sender, const auto&) {
    const int i = sender.template as<wuxc::ComboBox>().SelectedIndex();
    if (loading_ || i < 0) return;
    other_.clip.maxItems = kClipItems[i];
    Changed();
  });
  Find<wuxc::ComboBox>(L"ClipDaysBox").SelectionChanged([this](const auto& sender, const auto&) {
    const int i = sender.template as<wuxc::ComboBox>().SelectedIndex();
    if (loading_ || i < 0) return;
    other_.clip.keepDays = kClipDays[i];
    Changed();
  });
  // Two clicks: the first one asks.
  auto clear = Find<wuxc::Button>(L"ClipClear");
  clear.Click([this, clear, asked = false](const auto&, const auto&) mutable {
    asked = !asked;
    clear.Content(winrt::box_value(asked ? L"Delete everything?" : L"Delete"));
    if (asked) return;
    if (HWND host = FindWindowW(kMainWindowClass, nullptr)) {
      PostMessageW(host, WM_VITRAIL_COMMAND, static_cast<WPARAM>(RemoteCommand::ClearClipboard), 0);
      SetStatus(L"Clipboard history deleted.");
    } else {
      SetStatus(L"Vitrail isn't running, so nothing was deleted.");
    }
  });
  WireToggle(L"StartWithWindowsToggle", [this](bool on) { other_.startWithWindows = on; });
  WireToggle(L"StartInTrayToggle", [this](bool on) { other_.startInTray = on; });

  // Presets.
  Find<wuxc::ComboBox>(L"PresetBox").SelectionChanged([this](const auto& sender, const auto&) {
    const int i = sender.template as<wuxc::ComboBox>().SelectedIndex();
    Find<wuxc::Button>(L"DeletePreset").IsEnabled(i >= 0 && !presets_[i].builtIn);
    if (loading_ || i < 0) return;
    glass_.TakeLook(presets_[i].look);
    ShowValues();
    Changed();
    SetStatus(L"Applied the preset “" + presets_[i].name + L"”.");
  });
  Find<wuxc::TextBox>(L"PresetName").TextChanged([this](const auto& sender, const auto&) {
    const std::wstring name = CleanName(std::wstring(sender.template as<wuxc::TextBox>().Text()));
    Find<wuxc::Button>(L"SavePreset").IsEnabled(!name.empty());
  });
  Find<wuxc::Button>(L"SavePreset").Click([this](const auto&, const auto&) {
    auto box = Find<wuxc::TextBox>(L"PresetName");
    const std::wstring name = CleanName(std::wstring(box.Text()));
    if (name.empty()) return;
    const std::wstring path = PresetsPath();
    MakePresetsUnicode();
    WritePrivateProfileStringW(name.c_str(), nullptr, nullptr, path.c_str());  // replace, not merge
    glass_.SaveTo(path, name.c_str(), nullptr, true);
    box.Text(L"");
    LoadPresets(name);
    SetStatus(L"Saved the preset “" + name + L"”.");
  });
  Find<wuxc::Button>(L"DeletePreset").Click([this](const auto&, const auto&) {
    const int i = Find<wuxc::ComboBox>(L"PresetBox").SelectedIndex();
    if (i < 0 || presets_[i].builtIn) return;
    const std::wstring name = presets_[i].name;
    WritePrivateProfileStringW(name.c_str(), nullptr, nullptr, PresetsPath().c_str());
    LoadPresets();
    SetStatus(L"Deleted the preset “" + name + L"”.");
  });

  // Footer.
  Find<wuxc::Button>(L"EditIni").Click([this](const auto&, const auto&) {
    if (savePending_) SaveNow();
    ShellExecuteW(hwnd_, L"open", DataFile(L"settings.ini").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  });
  Find<wuxc::Button>(L"ResetAll").Click([this](const auto&, const auto&) {
    glass_ = GlassSettings{};
    glass_.Resolve();
    const Other defaults;
    other_.monitorOn = defaults.monitorOn;
    other_.monitorPos = defaults.monitorPos;  // startup choices stay as they are
    other_.monitorFolded = defaults.monitorFolded;
    other_.mediaOn = defaults.mediaOn;
    other_.clip = defaults.clip;
    ShowValues();
    Changed();
    SetStatus(L"Back to the defaults. Undo changes restores yours.");
  });
  Find<wuxc::Button>(L"UndoAll").Click([this](const auto&, const auto&) {
    glass_ = original_;
    glass_.Resolve();
    other_ = originalOther_;
    ShowValues();
    Changed();
    SetStatus(L"Undone: back to how things were.");
  });
}

void SettingsWindow::LoadPresets(const std::wstring& select) {
  presets_ = BuiltInPresets();
  for (const auto& name : OwnPresetNames()) {
    presets_.push_back({name, false, GlassSettings::LoadFrom(PresetsPath(), name.c_str())});
  }
  auto box = Find<wuxc::ComboBox>(L"PresetBox");
  loading_ = true;
  box.Items().Clear();
  int selected = -1;
  for (size_t i = 0; i < presets_.size(); ++i) {
    const auto& p = presets_[i];
    box.Items().Append(winrt::box_value(p.builtIn ? p.name : p.name + L"  (yours)"));
    if (!p.builtIn && p.name == select) selected = static_cast<int>(i);
  }
  box.SelectedIndex(selected);
  loading_ = false;
  Find<wuxc::Button>(L"DeletePreset").IsEnabled(selected >= 0);
}

void SettingsWindow::ShowValues() {
  using B = GlassSettings::Blur;
  loading_ = true;
  Find<wuxc::ComboBox>(L"BlurBox").SelectedIndex(glass_.blur == B::Gaussian ? 1 : glass_.blur == B::None ? 2 : 0);
  Find<wuxc::Slider>(L"BlurAmount").Value(glass_.blurAmount);
  Find<wuxc::ComboBox>(L"TintSourceBox").SelectedIndex(glass_.tintSource == GlassSettings::TintSource::Accent ? 1 : 0);
  for (auto* picker : {&tintPicker_, &tintLightPicker_, &rimPicker_, &outlinePicker_}) {
    if (picker->control) picker->control.Color(ToColor(picker->get()));
  }
  Find<wuxc::Slider>(L"TintOpacity").Value(AlphaPercent(glass_.tintDark));
  Find<wuxc::Slider>(L"TintLightOpacity").Value(AlphaPercent(glass_.tintLight));
  Find<wuxc::ToggleSwitch>(L"LightTintToggle").IsOn(glass_.lightTint);
  Find<wuxc::Slider>(L"RimLight").Value(glass_.rimLight);
  Find<wuxc::Slider>(L"OutlineWidth").Value(glass_.outlineWidth);
  Find<wuxc::ToggleSwitch>(L"PillAppsToggle").IsOn(glass_.pillApps);
  Find<wuxc::ToggleSwitch>(L"PillWidgetsToggle").IsOn(glass_.pillWidgets);
  Find<wuxc::ToggleSwitch>(L"PillTrayToggle").IsOn(glass_.pillTray);
  Find<wuxc::ToggleSwitch>(L"PillMonitorToggle").IsOn(glass_.pillMonitor);
  Find<wuxc::ToggleSwitch>(L"PillMediaToggle").IsOn(glass_.pillMedia);
  Find<wuxc::Slider>(L"Corner").Value(glass_.cornerRadius);
  Find<wuxc::Slider>(L"Inset").Value(glass_.inset);
  Find<wuxc::Slider>(L"Padding").Value(glass_.padding);
  Find<wuxc::Slider>(L"GroupGap").Value(glass_.groupGap);
  Find<wuxc::Slider>(L"Magnify").Value(glass_.magnify);
  Find<wuxc::ToggleSwitch>(L"RoundHighlightsToggle").IsOn(glass_.roundHighlights);
  Find<wuxc::ToggleSwitch>(L"HoverHighlightToggle").IsOn(glass_.hoverHighlight);
  Find<wuxc::ToggleSwitch>(L"ActiveHighlightToggle").IsOn(glass_.activeHighlight);
  Find<wuxc::ToggleSwitch>(L"HoverGlowToggle").IsOn(glass_.hoverGlow);
  Find<wuxc::ToggleSwitch>(L"HoverIndicatorToggle").IsOn(glass_.hoverIndicator);
  Find<wuxc::ComboBox>(L"FullscreenBarBox")
      .SelectedIndex(glass_.fullscreenBar == BarOverFullscreen::Whole ? 1
                     : glass_.fullscreenBar == BarOverFullscreen::Off ? 2
                                                                      : 0);
  Find<wuxc::ToggleSwitch>(L"StartGlassToggle").IsOn(glass_.startGlass);
  Find<wuxc::ToggleSwitch>(L"QuickSettingsGlassToggle").IsOn(glass_.quickSettingsGlass);
  Find<wuxc::ToggleSwitch>(L"MonitorToggle").IsOn(other_.monitorOn);
  Find<wuxc::ComboBox>(L"MonitorPosBox").SelectedIndex(other_.monitorPos);
  Find<wuxc::ToggleSwitch>(L"MonitorFoldedToggle").IsOn(other_.monitorFolded);
  Find<wuxc::ToggleSwitch>(L"MediaToggle").IsOn(other_.mediaOn);
  Find<wuxc::ToggleSwitch>(L"ClipToggle").IsOn(other_.clip.enabled);
  Find<wuxc::ToggleSwitch>(L"ClipPillToggle").IsOn(other_.clip.pill);
  Find<wuxc::ToggleSwitch>(L"ClipImagesToggle").IsOn(other_.clip.images);
  Find<wuxc::ToggleSwitch>(L"ClipPasteToggle").IsOn(other_.clip.pasteOnClick);
  Find<wuxc::ComboBox>(L"ClipItemsBox").SelectedIndex(ChoiceOf(kClipItems, other_.clip.maxItems));
  Find<wuxc::ComboBox>(L"ClipDaysBox").SelectedIndex(ChoiceOf(kClipDays, other_.clip.keepDays));
  Find<wuxc::ToggleSwitch>(L"StartWithWindowsToggle").IsOn(other_.startWithWindows);
  Find<wuxc::ToggleSwitch>(L"StartInTrayToggle").IsOn(other_.startInTray);
  loading_ = false;
  Refresh();
}

void SettingsWindow::Refresh() {
  const auto show = [this](const wchar_t* row, bool visible) {
    Find<wux::FrameworkElement>(row).Visibility(visible ? wux::Visibility::Visible : wux::Visibility::Collapsed);
  };
  const auto value = [this](const wchar_t* name, const std::wstring& text) {
    Find<wuxc::TextBlock>(name).Text(text);
  };
  const auto swatch = [this](const wchar_t* name, UINT32 argb) {
    Find<wuxc::Border>(name).Background(wuxm::SolidColorBrush(ToColor(argb)));
  };
  const bool accent = glass_.tintSource == GlassSettings::TintSource::Accent;
  const auto px = [](int v) { return std::to_wstring(v) + L" px"; };
  const auto pct = [](int v) { return std::to_wstring(v) + L"%"; };

  show(L"BlurAmountRow", glass_.blur == GlassSettings::Blur::Gaussian);
  show(L"TintRow", !accent);
  show(L"TintOpacityRow", accent);
  show(L"TintLightRow", glass_.lightTint && !accent);
  show(L"TintLightOpacityRow", glass_.lightTint && accent);
  Find<wuxc::TextBlock>(L"TintLabel").Text(glass_.lightTint ? L"Tint in dark mode" : L"Tint");
  Find<wuxc::TextBlock>(L"TintOpacityLabel").Text(glass_.lightTint ? L"Tint opacity in dark mode" : L"Tint opacity");
  show(L"OutlineColorRow", glass_.outlineWidth > 0);
  Find<wuxc::ComboBox>(L"MonitorPosBox").IsEnabled(other_.monitorOn);
  Find<wuxc::ToggleSwitch>(L"MonitorFoldedToggle").IsEnabled(other_.monitorOn);
  for (const wchar_t* name : {L"ClipPillToggle", L"ClipImagesToggle", L"ClipPasteToggle", L"ClipItemsBox", L"ClipDaysBox"}) {
    Find<wuxc::Control>(name).IsEnabled(other_.clip.enabled);
  }

  value(L"BlurAmountValue", px(glass_.blurAmount));
  value(L"TintOpacityValue", pct(AlphaPercent(glass_.tintDark)));
  value(L"TintLightOpacityValue", pct(AlphaPercent(glass_.tintLight)));
  value(L"RimLightValue", pct(glass_.rimLight));
  value(L"OutlineWidthValue", glass_.outlineWidth > 0 ? px(glass_.outlineWidth) : L"Off");
  value(L"CornerValue", px(glass_.cornerRadius));
  value(L"InsetValue", px(glass_.inset));
  value(L"PaddingValue", px(glass_.padding));
  value(L"GroupGapValue", px(glass_.groupGap));
  value(L"MagnifyValue", glass_.magnify > 0 ? pct(glass_.magnify) : L"Off");
  swatch(L"TintSwatch", glass_.tintDark);
  swatch(L"TintLightSwatch", glass_.tintLight);
  swatch(L"RimColorSwatch", glass_.rimColor);
  swatch(L"OutlineColorSwatch", glass_.outlineColor);

  Find<wuxc::Button>(L"UndoAll").IsEnabled(!(glass_ == original_) || !(other_ == originalOther_));
  UpdatePreview();
}

// Roughly how a taskbar pill looks with these settings: the same layers (blur, tint with the rim light
// as its edge, outline) over a colourful backdrop. The extra Gaussian blur is not shown.
void SettingsWindow::UpdatePreview() {
  const double height = 44;
  const double radius = glass_.pillApps ? height / 2 : std::min<double>(glass_.cornerRadius, height / 2);
  const wux::CornerRadius corners{radius, radius, radius, radius};

  auto blur = Find<wuxc::Border>(L"PreviewBlur");
  if (glass_.blur == GlassSettings::Blur::None) {
    blur.Background(nullptr);
  } else {
    wuxm::AcrylicBrush acrylic;
    acrylic.BackgroundSource(wuxm::AcrylicBackgroundSource::Backdrop);
    acrylic.TintColor(ToColor(0xFF808080));
    acrylic.TintOpacity(0.0);
    acrylic.TintLuminosityOpacity(winrt::Windows::Foundation::IReference<double>(0.0));
    acrylic.FallbackColor(ToColor(0x00000000));
    blur.Background(acrylic);
  }
  blur.CornerRadius(corners);

  auto tint = Find<wuxc::Border>(L"PreviewTint");
  tint.Background(wuxm::SolidColorBrush(ToColor(glass_.tint)));
  wuxm::LinearGradientBrush rim;
  rim.StartPoint({0, 0});
  rim.EndPoint({0, 1});
  const double strength = glass_.rimLight / 100.0;
  for (const auto& [offset, opacity] : {std::pair{0.0, strength}, {0.45, strength * 0.25}, {1.0, strength * 0.12}}) {
    wuxm::GradientStop stop;
    stop.Offset(offset);
    stop.Color(ToColor(WithAlpha(glass_.rimColor, static_cast<int>(std::lround(opacity * 100)))));
    rim.GradientStops().Append(stop);
  }
  tint.BorderBrush(rim);
  tint.CornerRadius(corners);

  auto outline = Find<wuxc::Border>(L"PreviewOutline");
  const double w = glass_.outlineWidth;
  outline.BorderThickness({w, w, w, w});
  outline.BorderBrush(wuxm::SolidColorBrush(ToColor(glass_.outlineColor)));
  outline.CornerRadius(corners);

  auto icons = Find<wuxc::StackPanel>(L"PreviewIcons");
  const double side = 12 + glass_.padding + (glass_.pillApps ? 6 : 0);
  icons.Margin({side, 0, side, 0});
  const auto ink = wuxm::SolidColorBrush(ToColor(GlassSettings::SystemLightTheme() ? 0xFF1A1A1A : 0xFFF5F5F5));
  for (const auto& child : icons.Children()) child.as<wuxc::FontIcon>().Foreground(ink);
}

void SettingsWindow::Changed() {
  glass_.Resolve();
  Refresh();
  savePending_ = true;
  SetTimer(hwnd_, kSaveTimer, kSaveDelayMs, nullptr);
}

void SettingsWindow::SaveNow() {
  KillTimer(hwnd_, kSaveTimer);
  savePending_ = false;
  glass_.SaveTo(DataFile(L"settings.ini"), L"Glass", &saved_);
  saved_ = glass_;
  other_.SaveChanges(savedOther_);
  savedOther_ = other_;
  // The host would notice the file change by itself, after a short delay; tell it to apply now.
  if (HWND host = FindWindowW(kMainWindowClass, nullptr)) {
    PostMessageW(host, WM_VITRAIL_COMMAND, static_cast<WPARAM>(RemoteCommand::SettingsChanged), 0);
  }
}

void SettingsWindow::SetStatus(const std::wstring& text) { Find<wuxc::TextBlock>(L"Status").Text(text); }

}  // namespace

int RunSettingsWindow(HINSTANCE instance) {
  if (HWND open = FindWindowW(kSettingsWindowClass, nullptr)) {
    if (IsIconic(open)) ShowWindow(open, SW_RESTORE);
    SetForegroundWindow(open);
    return 0;
  }
  try {
    SettingsWindow window;
    return window.Run(instance);
  } catch (const winrt::hresult_error& e) {
    Log(L"Settings window failed: 0x%08X %s", static_cast<unsigned>(e.code()), e.message().c_str());
    MessageBoxW(nullptr, L"The settings window couldn't open. Details are in vitrail.log.", kAppName,
                MB_OK | MB_ICONERROR);
    return 1;
  }
}

}  // namespace vitrail
