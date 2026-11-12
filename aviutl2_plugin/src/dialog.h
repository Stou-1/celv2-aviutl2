#pragma once
#include <windows.h>

#include "settings.h"

namespace celv2 {

// Shows the settings dialog (resource IDD_CONFIG in module); true and *s updated on OK.
bool ShowConfigDialog(HWND parent, HINSTANCE module, Settings* s);

}  // namespace celv2
