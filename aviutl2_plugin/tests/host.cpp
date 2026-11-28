// host.exe <plugin.auo2> <out.mp4> <width> <height> <frames> <fps> [device] [extra options] [target MB] [profile]: a
// stand-in for AviUtl2 (target MB: サイズ指定, default 0 = off; profile 1: 処理時間を測定する on, with the information
// window shown and its text written to <out.mp4>.info.txt in UTF-8 at the end).
// Loads the plugin DLL, takes its table through GetOutputPluginTable and calls func_output with a moving
// gradient (PA64) and a 1 kHz stereo sine at 48 kHz (PCM16) for the whole length. The settings come from an
// ini next to the output (CELV2_AVIUTL2_INI), so the user's own settings are neither read nor changed; only
// bin\celv2_test.auo2 reads that variable. The shipped celv2.auo2 ignores it and reads the user's settings.
// Exit code 0 when func_output returns true.
#include <windows.h>
#include <mmreg.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "output2.h"

static int g_w, g_h, g_n, g_arate = 48000, g_ach = 2, g_audioN;
static std::vector<uint16_t> g_frame;
static std::vector<int16_t> g_pcm;

static void* GetVideo(int frame, DWORD format) {
    if (format != MAKEFOURCC('P', 'A', '6', '4') || frame < 0 || frame >= g_n) return nullptr;
    g_frame.resize(size_t(g_w) * g_h * 4);
    for (int y = 0; y < g_h; y++)
        for (int x = 0; x < g_w; x++) {
            uint16_t* p = &g_frame[(size_t(y) * g_w + x) * 4];
            p[0] = uint16_t(((x + frame * 8) % g_w) * 65535 / g_w);
            p[1] = uint16_t(y * 65535 / g_h);
            p[2] = uint16_t((frame * 997) % 65536);
            p[3] = 65535;
        }
    return g_frame.data();
}

static void* GetAudio(int start, int length, int* readed, DWORD format) {
    *readed = 0;
    if (format != WAVE_FORMAT_PCM || start >= g_audioN) return nullptr;
    int n = std::min(length, g_audioN - start);
    g_pcm.resize(size_t(n) * g_ach);
    for (int i = 0; i < n; i++)
        for (int c = 0; c < g_ach; c++)
            g_pcm[size_t(i) * g_ach + c] = int16_t(8000 * std::sin(2 * 3.14159265358979 * 1000 * (start + i) / g_arate));
    *readed = n;
    return g_pcm.data();
}

static bool IsAbort() { return false; }
static ULONGLONG g_t0;
static void RestTime(int now, int total) {
    if (now % 100 == 0) std::printf("frame %d / %d at %.1f s\n", now, total, (GetTickCount64() - g_t0) / 1000.0), std::fflush(stdout);
}
static void SetBuffer(int, int) {}

int wmain(int argc, wchar_t** argv) {
    if (argc < 7) {
        std::fprintf(stderr, "usage: host.exe plugin.auo2 out.mp4 width height frames fps [device] [extra options] [target MB]\n");
        return 2;
    }
    std::wstring out = argv[2];
    g_w = _wtoi(argv[3]), g_h = _wtoi(argv[4]), g_n = _wtoi(argv[5]);
    const int fps = _wtoi(argv[6]);
    g_audioN = int(int64_t(g_n) * g_arate / fps);

    std::wstring ini = out + L".ini";
    DeleteFileW(ini.c_str());
    WritePrivateProfileStringW(L"celv2", L"Device", argc > 7 ? argv[7] : L"", ini.c_str());
    const bool profile = argc > 10 && std::wstring(argv[10]) == L"1";
    WritePrivateProfileStringW(L"celv2", L"ShowLog", profile ? L"1" : L"0", ini.c_str());
    if (profile) WritePrivateProfileStringW(L"celv2", L"opt-profile", L"1", ini.c_str());
    WritePrivateProfileStringW(L"celv2", L"Extra", argc > 8 ? argv[8] : L"", ini.c_str());
    WritePrivateProfileStringW(L"celv2", L"TargetSizeMB", argc > 9 ? argv[9] : L"0", ini.c_str());
    SetEnvironmentVariableW(L"CELV2_AVIUTL2_INI", ini.c_str());

    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) { std::fprintf(stderr, "LoadLibrary failed (%lu)\n", GetLastError()); return 3; }
    auto get = reinterpret_cast<OUTPUT_PLUGIN_TABLE* (*)()>(GetProcAddress(dll, "GetOutputPluginTable"));
    if (!get) { std::fprintf(stderr, "no GetOutputPluginTable\n"); return 3; }
    OUTPUT_PLUGIN_TABLE* t = get();
    std::wprintf(L"plugin: %ls, filter %ls, config: %ls\n", t->name, t->filefilter, t->func_get_config_text());

    OUTPUT_INFO o = {};
    o.flag = OUTPUT_INFO::FLAG_VIDEO | OUTPUT_INFO::FLAG_AUDIO;
    o.w = g_w, o.h = g_h, o.rate = fps, o.scale = 1, o.n = g_n;
    o.audio_rate = g_arate, o.audio_ch = g_ach, o.audio_n = g_audioN;
    o.savefile = out.c_str();
    o.func_get_video = GetVideo;
    o.func_get_audio = GetAudio;
    o.func_is_abort = IsAbort;
    o.func_rest_time_disp = RestTime;
    o.func_set_buffer_size = SetBuffer;
    g_t0 = GetTickCount64();
    bool ok = t->func_output(&o);
    std::printf("func_output: %s in %.1f s\n", ok ? "true" : "false", (GetTickCount64() - g_t0) / 1000.0);
    if (HWND w = profile ? FindWindowW(L"CelV2Aviutl2LogWindow", nullptr) : nullptr) {
        SendMessageW(w, WM_APP, 0, 0);  // logwindow.cpp's kRefresh: the window's text brought up to date first
        HWND edit = FindWindowExW(w, nullptr, L"EDIT", nullptr);
        std::wstring text(GetWindowTextLengthW(edit) + 1, L'\0');
        text.resize(GetWindowTextW(edit, &text[0], int(text.size())));
        std::string u(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), &u[0], int(u.size()), nullptr, nullptr);
        if (FILE* f = _wfopen((out + L".info.txt").c_str(), L"wb")) fwrite(u.data(), 1, u.size(), f), fclose(f);
    }
    DeleteFileW(ini.c_str());
    return ok ? 0 : 1;
}
