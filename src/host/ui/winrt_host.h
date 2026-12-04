#pragma once

// Headers for Vitrail's own composition-based windows (Windows.UI.Composition in a Win32 window,
// drawn with Direct2D and DirectWrite).

#include "../../shared/common.h"

// windows.h defines GetCurrentTime as a macro, which clashes with WinRT headers.
#undef GetCurrentTime

#include <unknwn.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <windows.ui.composition.interop.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>

namespace wf = winrt::Windows::Foundation;
namespace wfn = winrt::Windows::Foundation::Numerics;
namespace wuc = winrt::Windows::UI::Composition;
