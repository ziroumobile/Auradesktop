// Windows.UI.Composition (C++/WinRT), in-process: one Compositor on the UI thread's dispatcher queue.
#pragma once
#include "../core/internal.h"
#include <unknwn.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <windows.ui.composition.interop.h>
#include <DispatcherQueue.h>

namespace dgn {
extern winrt::Windows::UI::Composition::Compositor g_comp;
void CompInit();
winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget MakeTarget(HWND h);
}
