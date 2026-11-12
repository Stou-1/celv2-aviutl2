#pragma once
// The 詳細設定 dialog: every AdvancedOptions() entry on its tab, each "既定" (not passed) until changed.
#include <windows.h>

#include <map>
#include <string>

namespace celv2 {

// values: Settings::advanced, changed only on OK. firstTab: the tab shown first.
bool ShowAdvancedDialog(HWND parent, HINSTANCE module, std::map<std::wstring, std::wstring>* values, int firstTab = 0);

}  // namespace celv2
