// CelV2 AV2 output plugin for AviUtl ExEdit2: the table AviUtl2 loads and the functions it calls.
#include <windows.h>

#include "dialog.h"
#include "encode.h"
#include "logwindow.h"
#include "output2.h"
#include "settings.h"

namespace {
void MessageBoxReport(const std::wstring& message, bool error) {
    MessageBoxW(nullptr, message.c_str(), L"CelV2 (AV2)", MB_OK | (error ? MB_ICONERROR : MB_ICONWARNING));
}

bool func_output(OUTPUT_INFO* oip) {
    try {  // nothing may be thrown back into AviUtl2
        celv2::Settings s = celv2::LoadSettings(celv2::DefaultIniPath());
        celv2::Log* log = nullptr;
        if (s.showLog) {
            celv2::LogWindow::Get().Open();
            log = &celv2::LogWindow::Get();
        }
        return celv2::Encode(oip, s, celv2::DllFolder(), MessageBoxReport, log);
    } catch (...) {
        MessageBoxReport(L"出力中に内部エラーが起きました。", true);
    }
    return false;
}

bool func_config(HWND hwnd, HINSTANCE dll_hinst) {
    try {  // nothing may be thrown back into AviUtl2
        std::wstring ini = celv2::DefaultIniPath();
        celv2::Settings s = celv2::LoadSettings(ini);
        if (!celv2::ShowConfigDialog(hwnd, dll_hinst, &s)) return false;
        if (celv2::SaveSettings(s, ini)) return true;
        MessageBoxReport(L"設定を保存できませんでした: " + ini, true);
    } catch (...) {
        MessageBoxReport(L"設定画面で内部エラーが起きました。", true);
    }
    return false;
}

LPCWSTR func_get_config_text() {
    static std::wstring text;  // valid until the next call, as output2.h asks
    text = celv2::ConfigText(celv2::LoadSettings(celv2::DefaultIniPath()));
    return text.c_str();
}

OUTPUT_PLUGIN_TABLE output_plugin_table = {
    OUTPUT_PLUGIN_TABLE::FLAG_VIDEO | OUTPUT_PLUGIN_TABLE::FLAG_AUDIO,
    L"CelV2 (AV2)",
    L"MP4 (*.mp4)\0*.mp4\0",
    L"CelV2 AV2 output plugin v1.1.1",
    func_output,
    func_config,
    func_get_config_text,
};
}  // namespace

EXTERN_C __declspec(dllexport) OUTPUT_PLUGIN_TABLE* GetOutputPluginTable(void) { return &output_plugin_table; }
