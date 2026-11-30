// tests.exe <repoRoot> [toolsDir]: the plugin's tests. Exit code = number of failed checks.
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "check.h"
#include "../src/aac.h"
#include "../src/advanced.h"
#include "../src/child.h"
#include "../src/convert.h"
#include "../src/dialog.h"
#include "../src/encode.h"
#include "../src/log.h"
#include "../src/logwindow.h"
#include "../src/mux.h"
#include "../src/settings.h"

using namespace celv2;
using V = std::vector<std::wstring>;

static std::wstring g_repo, g_tools;

// A new empty folder under %TEMP%; the name has Japanese and a space on purpose.
static std::wstring TempDir(const std::wstring& name) {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    std::wstring d = std::wstring(t) + L"celv2-aviutl2-tests\\" + name;
    CreateDirectoryW((std::wstring(t) + L"celv2-aviutl2-tests").c_str(), nullptr);
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

static void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = f.cFileName;
            if (n == L"." || n == L"..") continue;
            std::wstring p = dir + L"\\" + n;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(p); else DeleteFileW(p.c_str());
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

static std::string ReadFileBytes(const std::wstring& path) {
    std::string s;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return s;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

// --- convert ---

// Converts a 2x2 frame of one RGBA colour; returns {y, u, v} of its first samples.
static std::vector<int> Convert2x2(uint16_t r, uint16_t g, uint16_t b, uint16_t a) {
    std::vector<uint16_t> in, out(I010FrameBytes(2, 2) / 2);
    for (int i = 0; i < 4; i++) { in.push_back(r); in.push_back(g); in.push_back(b); in.push_back(a); }
    Pa64ToI010(in.data(), 2, 2, out.data());
    return { out[0], out[4], out[5] };
}

static void TestY4mHeader() {
    CHECK_EQ(Y4mHeader(1920, 1080, 30000, 1001), std::string("YUV4MPEG2 W1920 H1080 F30000:1001 Ip A1:1 C420p10\n"));
    CHECK_EQ(I010FrameBytes(64, 32), size_t(64 * 32 * 3));
}

static void TestPa64White() { CHECK(Convert2x2(65535, 65535, 65535, 65535) == (std::vector<int>{ 940, 512, 512 })); }
static void TestPa64Black() { CHECK(Convert2x2(0, 0, 0, 65535) == (std::vector<int>{ 64, 512, 512 })); }
static void TestPa64Transparent() { CHECK(Convert2x2(0, 0, 0, 0) == (std::vector<int>{ 64, 512, 512 })); }

static void TestPa64Red() {
    auto c = Convert2x2(65535, 0, 0, 65535);
    CHECK(std::abs(c[0] - 250) <= 1);
    CHECK(std::abs(c[1] - 409) <= 1);
    CHECK(std::abs(c[2] - 960) <= 1);
}

// Left column red, right column black: chroma comes from the mean RGB (32767.5, 0, 0) of the 2x2 block.
static void TestPa64ChromaAverage() {
    std::vector<uint16_t> in, out(I010FrameBytes(2, 2) / 2);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 2; x++) {
            uint16_t px[4] = { uint16_t(x == 0 ? 65535 : 0), 0, 0, 65535 };
            in.insert(in.end(), px, px + 4);
        }
    Pa64ToI010(in.data(), 2, 2, out.data());
    CHECK(std::abs(out[0] - 250) <= 1);  // red
    CHECK_EQ(int(out[1]), 64);           // black
    CHECK(std::abs(out[4] - 461) <= 1);  // 512 - 896 * 0.5 * 0.2126 / 1.8556
    CHECK(std::abs(out[5] - 736) <= 1);  // 512 + 896 * 0.5 * 0.7874 / 1.5748
}

// --- settings ---

// The GUI's defaults that differ from celv2enc's come after the presets: --workers auto, --priority below.
static void TestEncoderArgsPresets() {
    Settings s;
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"170", L"--refs", L"7", L"--workers", L"auto", L"--priority", L"below" }));
    s.quality = Quality::High;
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"60", L"--keyint", L"240", L"--refs", L"7",
                                          L"--workers", L"auto", L"--priority", L"below" }));
    s.quality = Quality::Small;
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"200", L"--refs", L"7", L"--workers", L"auto", L"--priority", L"below" }));
}

static void TestEncoderArgsDeviceTune() {
    Settings s;
    s.device = L"vulkan";
    s.tune = Tune::Animation;
    s.extra = L"--bq 20";
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"170", L"--refs", L"7", L"--device", L"vulkan",
                                          L"--tune", L"animation", L"--workers", L"auto", L"--priority", L"below",
                                          L"--bq", L"20" }));
    s.tune = Tune::Film;
    CHECK(EncoderArgs(s, L"t.ivf")[16] == L"film");
    s.tune = Tune::Still;
    CHECK(EncoderArgs(s, L"t.ivf")[16] == L"still");
}

// 速度 "とても遅い（小さく）": --preset max after the presets, before the extra options (which still win).
// The 画質 choice still counts with it: --preset max leaves --qindex alone.
static void TestEncoderArgsMaxEffort() {
    Settings s;
    s.tune = Tune::Animation;
    s.speed = Speed::Max;
    s.extra = L"--bq 20";
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"170", L"--refs", L"7", L"--tune", L"animation",
                                          L"--preset", L"max", L"--workers", L"auto", L"--priority", L"below", L"--bq", L"20" }));
    // 速い: --preset fast in the same place, and one --preset only (none for 標準); --preset in the extra options comes last and wins.
    s.speed = Speed::Fast;
    s.extra = L"--preset max";
    V f = EncoderArgs(s, L"t.ivf");
    CHECK(f == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                   L"--qindex", L"170", L"--refs", L"7", L"--tune", L"animation",
                   L"--preset", L"fast", L"--workers", L"auto", L"--priority", L"below", L"--preset", L"max" }));
    s.extra.clear();
    for (Speed sp : { Speed::Fast, Speed::Standard, Speed::Max }) {
        s.speed = sp;
        V a = EncoderArgs(s, L"t.ivf");
        CHECK_EQ(size_t(std::count(a.begin(), a.end(), std::wstring(L"--preset"))), size_t(sp == Speed::Standard ? 0 : 1));
    }
    s.speed = Speed::Max;
    s.quality = Quality::High;
    CHECK(EncoderArgs(s, L"t.ivf")[10] == L"60");
}

// 詳細設定: each set option after --preset, in the table's order, before the extra options; "" = celv2enc's default.
// A set 場面ごとの並列 or CPU の優先度 replaces the GUI's default rather than repeating the option.
static void TestEncoderArgsAdvanced() {
    Settings s;
    s.speed = Speed::Max;
    s.extra = L"--bq 20";
    s.advanced = { { L"priority", L"normal" }, { L"workers", L"2" }, { L"cdef", L"0" }, { L"bframes", L"3" }, { L"kq", L"" },
                   { L"tile-columns", L"1" } };
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"170", L"--refs", L"7", L"--preset", L"max",
                                          L"--bframes", L"3", L"--cdef", L"0", L"--tile-columns", L"1", L"--workers", L"2",
                                          L"--priority", L"normal", L"--bq", L"20" }));
}

// 処理時間を測定する: --profile with its level (settings.cpp's kProfileLevel, 2) after CPU の優先度, only when on ("1",
// as the check box saves it).
static void TestEncoderArgsProfile() {
    Settings s;
    s.extra = L"--bq 20";
    const V off = EncoderArgs(s, L"t.ivf");
    CHECK(std::find(off.begin(), off.end(), L"--profile") == off.end());
    for (const wchar_t* v : { L"", L"0", L"2" }) {
        s.advanced = { { L"profile", v } };
        CHECK(EncoderArgs(s, L"t.ivf") == off);
    }
    s.advanced = { { L"profile", L"1" }, { L"priority", L"normal" } };
    CHECK(EncoderArgs(s, L"t.ivf") == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                                          L"--qindex", L"170", L"--refs", L"7", L"--workers", L"auto",
                                          L"--priority", L"normal", L"--profile", L"2", L"--bq", L"20" }));
}

// サイズ指定: off (0) passes exactly what it did before; the passes add their options after everything else (the extra
// options included), as the GUI's EncodeArgs does.
static void TestEncoderArgsPasses() {
    Settings s;
    s.extra = L"--bq 20";
    const V off = EncoderArgs(s, L"t.ivf");
    CHECK(off == (V{ L"-i", L"-", L"-o", L"t.ivf", L"--colour", L"709", L"--range", L"limited", L"--progress",
                     L"--qindex", L"170", L"--refs", L"7", L"--workers", L"auto", L"--priority", L"below", L"--bq", L"20" }));
    s.targetSizeMB = 0;
    CHECK(EncoderArgs(s, L"t.ivf", PassArgs()) == off);
    s.targetSizeMB = 10;  // the setting alone changes nothing: Encode asks for the passes
    CHECK(EncoderArgs(s, L"t.ivf") == off);
    V p1 = off;
    p1.insert(p1.end(), { L"--pass", L"1", L"--stats", L"s.stats" });
    CHECK(EncoderArgs(s, L"t.ivf", { 1, L"s.stats", 0 }) == p1);
    V p2 = off;
    p2.insert(p2.end(), { L"--pass", L"2", L"--stats", L"s.stats", L"--target-size", L"9000000" });
    CHECK(EncoderArgs(s, L"t.ivf", { 2, L"s.stats", 9000000 }) == p2);
}

// The GUI's サイズ指定 numbers (gui/tests/CommandTests.cs), with the plugin's AAC rates and MP4.
static void TestSizeHelpers() {
    Settings s;
    CHECK_EQ(TargetBytes(s), 0LL);
    s.targetSizeMB = 12.5;
    CHECK_EQ(TargetBytes(s), 12500000LL);  // 1 MB = 1,000,000 bytes
    s.targetSizeMB = 0.1;
    CHECK_EQ(TargetBytes(s), 100000LL);
    // The audio at most 1/8 of the target, as Windows' encoder takes it; 0 = as set.
    CHECK_EQ(AudioKbpsForSize(1400000, 60, AacKind::LC, 192), 96);        // the GUI: 32; AAC-LC's lowest here is 96
    CHECK_EQ(AudioKbpsForSize(4000000, 30, AacKind::LC, 192), 128);       // 133 kbps: the highest within it
    CHECK_EQ(AudioKbpsForSize(1400000, 30, AacKind::HE, 64), 32);         // 46 kbps
    CHECK_EQ(AudioKbpsForSize(1400000, 600, AacKind::HEv2, 48), 24);      // the GUI: 12; HE-AACv2's lowest is 24
    CHECK_EQ(AudioKbpsForSize(100000000, 60, AacKind::LC, 192), 0);       // a large target keeps the setting
    CHECK_EQ(AudioKbpsForSize(1400000, 60, AacKind::LC, 96), 0);          // already the lowest
    CHECK_EQ(AudioKbpsForSize(1400000, 0, AacKind::LC, 192), 0);          // no duration: as set
    CHECK_EQ(CoarsestBytes("celv2-stats 1 64 64 231 2\n600\n1400\n"), 32LL + 24 + 1000);
    CHECK_EQ(CoarsestBytes("celv2-stats 1 64 64 231 3\n600\n1400\n"), -1LL);  // short
    CHECK_EQ(CoarsestBytes("garbage"), -1LL);
    CHECK_EQ(CoarsestBytes(""), -1LL);
    CHECK_EQ(RetryBudget(1000000, 2000), 1000000LL - 30000);           // a small excess: 3% less
    CHECK_EQ(RetryBudget(1000000, 50000), 1000000LL - 50000 - 10000);  // a large one: the excess and 1% less
    CHECK(ContainerBytes(1) > 1200 && ContainerBytes(900) > ContainerBytes(60));
    CHECK_EQ(ParseTargetSizeMB(L""), 0.0);
    CHECK_EQ(ParseTargetSizeMB(L" 12.5 "), 12.5);
    CHECK_EQ(ParseTargetSizeMB(L"700"), 700.0);
    CHECK_EQ(ParseTargetSizeMB(L"0.05"), 0.1);   // 0.1 MB steps, as the GUI's control
    CHECK_EQ(ParseTargetSizeMB(L"0.04"), -1.0);  // would round to 0 = off: not taken
    CHECK_EQ(ParseTargetSizeMB(L"0"), 0.0);
    CHECK_EQ(ParseTargetSizeMB(L"-1"), -1.0);
    CHECK_EQ(ParseTargetSizeMB(L"100001"), -1.0);
    CHECK_EQ(ParseTargetSizeMB(L"12MB"), -1.0);
    CHECK_EQ(MbText(0), std::wstring(L"0"));
    CHECK_EQ(MbText(12.5), std::wstring(L"12.5"));
    CHECK_EQ(MbText(700), std::wstring(L"700"));
}

static const AdvancedOption* FindAdvanced(const wchar_t* name) {
    for (const auto& o : AdvancedOptions()) if (std::wstring(o.name) == name) return &o;
    CheckFail(__FILE__, __LINE__, "no advanced option " + CheckShow(std::wstring(name)));
    return nullptr;
}

static void TestAdvancedCheck() {
    auto bad = [](const wchar_t* name, const wchar_t* v) { auto o = FindAdvanced(name); return o && !CheckAdvanced(*o, v).empty(); };
    auto ok = [](const wchar_t* name, const wchar_t* v) { auto o = FindAdvanced(name); return o && CheckAdvanced(*o, v).empty(); };
    CHECK(ok(L"bframes", L"") && ok(L"bframes", L"15") && ok(L"bframes", L" 0 "));
    CHECK(bad(L"bframes", L"16") && bad(L"bframes", L"-1") && bad(L"bframes", L"abc") && bad(L"bframes", L"1.5"));
    CHECK(ok(L"qindex", L"1") && ok(L"qindex", L"255") && bad(L"qindex", L"0"));
    CHECK(ok(L"grain", L"0") && ok(L"grain", L"50") && bad(L"grain", L"51") && bad(L"grain", L"-1"));
    CHECK(ok(L"workers", L"4") && bad(L"workers", L"auto") && bad(L"workers", L"3"));  // 自動 is the default (not passed)
    CHECK(ok(L"tile-columns", L"2") && bad(L"tile-columns", L"4"));  // log2 of the GUI's 1 / 2 / 4
    CHECK(ok(L"priority", L"normal") && bad(L"priority", L"below"));
    CHECK(ok(L"deblock-delta", L"-16") && bad(L"deblock-delta", L"16"));
    CHECK(ok(L"cdef", L"0") && ok(L"cdef", L"1") && bad(L"cdef", L"2"));
    CHECK(ok(L"parallel-b", L"0") && bad(L"parallel-b", L"auto"));
    CHECK(ok(L"profile", L"1") && bad(L"profile", L"0") && bad(L"profile", L"2"));
    // The GUI's rows only, with the GUI's names (gui/CelV2.Ui/AdvancedDialog.cs).
    std::vector<std::wstring> names, labels;
    for (const auto& o : AdvancedOptions()) names.push_back(o.name), labels.push_back(o.label);
    CHECK(names == (std::vector<std::wstring>{ L"qindex", L"keyint", L"scenecut", L"bframes", L"refs", L"bq", L"aq", L"kq",
                                               L"deblock-delta", L"cdef", L"grain", L"tile-columns", L"tile-rows", L"threads",
                                               L"parallel-b", L"workers", L"priority", L"profile" }));
    CHECK(labels[1] == L"キーフレーム間隔（枚）" && labels[5] == L"B フレームの qindex 差" && labels[8] == L"デブロック強度" &&
          labels[14] == L"B フレームの並列処理" && labels[15] == L"場面ごとの並列" && labels[16] == L"CPU の優先度" &&
          labels[17] == L"処理時間を測定する");
    CHECK(AdvancedOptions()[17].tab == 3);  // 速度・処理, after CPU の優先度
    CHECK(ChoiceItems(AdvancedOptions()[17]) ==
          (std::vector<std::pair<std::wstring, std::wstring>>{ { L"1", L"オン = 終わりに処理時間の内訳を情報ウインドウに出す。約 2 割遅くなる。出力は同じ" } }));
    CHECK(AdvancedTabs().size() == 4 && std::wstring(AdvancedTabs()[0]) == L"画質" && std::wstring(AdvancedTabs()[3]) == L"速度・処理");
    for (const auto& o : AdvancedOptions()) CHECK(o.tab >= 0 && o.tab < int(AdvancedTabs().size()));
}

static void TestSplitArgs() {
    CHECK(SplitArgs(L"").empty());
    CHECK(SplitArgs(L"   ").empty());
    CHECK(SplitArgs(L"  --mdcv \"G(1,2) B(3,4)\"  --x 1 ") == (V{ L"--mdcv", L"G(1,2) B(3,4)", L"--x", L"1" }));
}

static void TestConfigText() {
    Settings s;
    CHECK_EQ(ConfigText(s), std::wstring(L"標準 / 自動 / なし"));
    s.quality = Quality::High;
    s.device = L"gpu";
    s.tune = Tune::Film;
    s.extra = L"--x 1";
    CHECK_EQ(ConfigText(s), std::wstring(L"高画質 / gpu / 実写 +追加"));
    s.quality = Quality::Small;
    s.tune = Tune::Still;
    s.extra = L"  ";
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / 静止画多め"));
    s.tune = Tune::Animation;
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ"));
    s.speed = Speed::Fast;
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / 速い"));
    s.speed = Speed::Max;
    s.extra = L"--x 1";
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い +追加"));
    s.advanced = { { L"kq", L"" } };
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い +追加"));
    s.advanced = { { L"kq", L"-8" } };
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い +詳細 +追加"));
    s.audioKbps = 96;  // shown only when not the default AAC 192
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い / 音声 AAC 96 kbps +詳細 +追加"));
    s.aacKind = AacKind::HEv2;
    s.audioKbps = 32;
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い / 音声 HE-AACv2 32 kbps +詳細 +追加"));
    s.targetSizeMB = 8.5;
    CHECK_EQ(ConfigText(s), std::wstring(L"小容量 / gpu / アニメ / とても遅い / サイズ 8.5 MB / 音声 HE-AACv2 32 kbps +詳細 +追加"));
}

static void TestParseDeviceList() {
    auto d = ParseDeviceList("gpu\tNVIDIA GeForce RTX 4090\r\nvulkan\tIntel(R) Arc(TM) Pro B50\nnoise line\n");
    CHECK_EQ(d.size(), size_t(2));
    if (d.size() == 2) {
        CHECK_EQ(d[0].value, std::wstring(L"gpu"));
        CHECK_EQ(d[0].name, std::wstring(L"NVIDIA GeForce RTX 4090"));
        CHECK_EQ(d[1].value, std::wstring(L"vulkan"));
        CHECK_EQ(d[1].name, std::wstring(L"Intel(R) Arc(TM) Pro B50"));
    }
}

static void TestIniRoundTrip() {
    std::wstring dir = TempDir(L"設定 テスト");
    std::wstring ini = dir + L"\\sub\\settings.ini";
    Settings d = LoadSettings(ini);  // missing file: defaults
    CHECK(d.quality == Quality::Standard && d.device.empty() && d.tune == Tune::None && d.extra.empty() && d.showLog && d.speed == Speed::Standard && d.audioKbps == 192);
    CHECK_EQ(d.targetSizeMB, 0.0);  // サイズ指定 off by default
    Settings s;
    s.quality = Quality::Small;
    s.device = L"vulkan2";
    s.tune = Tune::Still;
    s.extra = L"--bq 20 --mdcv \"G(1,2)\"";
    s.showLog = false;
    s.speed = Speed::Max;
    s.advanced = { { L"grain", L"10" }, { L"workers", L"2" }, { L"kq", L"-8" }, { L"bq", L"" } };
    s.aacKind = AacKind::HEv2;
    s.audioKbps = 32;
    s.targetSizeMB = 8.5;
    CHECK(SaveSettings(s, ini));
    Settings r = LoadSettings(ini);
    CHECK_EQ(r.targetSizeMB, 8.5);
    CHECK(r.aacKind == AacKind::HEv2);
    CHECK_EQ(r.audioKbps, 32);
    CHECK(r.speed == Speed::Max);
    CHECK(r.advanced == (std::map<std::wstring, std::wstring>{ { L"grain", L"10" }, { L"workers", L"2" }, { L"kq", L"-8" } }));
    CHECK(r.quality == Quality::Small);
    CHECK_EQ(r.device, s.device);
    CHECK(r.tune == Tune::Still);
    CHECK_EQ(r.extra, s.extra);
    CHECK(!r.showLog);
    s.audioKbps = 192;  // HE-AACv2 at 192 kbps is not one Windows' encoder takes: the default AAC 192
    CHECK(SaveSettings(s, ini));
    CHECK(LoadSettings(ini).aacKind == AacKind::LC && LoadSettings(ini).audioKbps == 192);
    CHECK(SaveSettings(Settings(), ini));  // saving again overwrites
    CHECK(LoadSettings(ini).speed == Speed::Standard);
    s.speed = Speed::Fast;
    CHECK(SaveSettings(s, ini));
    CHECK(LoadSettings(ini).speed == Speed::Fast);
    // An ini from before 速い has MaxEffort only: 1 = とても遅い, 0 = 標準.
    CHECK(WritePrivateProfileStringW(L"celv2", L"Speed", nullptr, ini.c_str()));
    CHECK(WritePrivateProfileStringW(L"celv2", L"MaxEffort", L"1", ini.c_str()));
    CHECK(LoadSettings(ini).speed == Speed::Max);
    CHECK(WritePrivateProfileStringW(L"celv2", L"MaxEffort", L"0", ini.c_str()));
    CHECK(LoadSettings(ini).speed == Speed::Standard);
    CHECK(SaveSettings(Settings(), ini));
    CHECK_EQ(LoadSettings(ini).targetSizeMB, 0.0);
    CHECK(WritePrivateProfileStringW(L"celv2", L"TargetSizeMB", L"0.04", ini.c_str()));
    CHECK_EQ(LoadSettings(ini).targetSizeMB, 0.0);  // under 0.05 in the ini: off, as anything not taken
    // 処理時間を測定する: saved as opt-profile; the released v1.0.0's ini (its keys only, no opt-profile) loads with it off.
    s.advanced = { { L"profile", L"1" } };
    CHECK(SaveSettings(s, ini));
    CHECK(LoadSettings(ini).advanced == s.advanced);
    const std::wstring old = dir + L"\\v1.0.0.ini";
    for (auto kv : { std::pair<const wchar_t*, const wchar_t*>{ L"opt-priority", L"\"normal\"" }, { L"Quality", L"\"high\"" },
                     { L"Device", L"\"\"" }, { L"Tune", L"\"none\"" }, { L"Extra", L"\"\"" }, { L"ShowLog", L"\"1\"" },
                     { L"MaxEffort", L"\"0\"" }, { L"AudioCodec", L"\"aac\"" }, { L"AudioKbps", L"\"192\"" },
                     { L"TargetSizeMB", L"\"0\"" } })
        CHECK(WritePrivateProfileStringW(L"celv2", kv.first, kv.second, old.c_str()));
    Settings o = LoadSettings(old);
    CHECK(o.quality == Quality::High && o.advanced == (std::map<std::wstring, std::wstring>{ { L"priority", L"normal" } }));
    V oa = EncoderArgs(o, L"t.ivf");
    CHECK(std::find(oa.begin(), oa.end(), L"--profile") == oa.end());
    RemoveTree(dir);
}

// Every option name the plugin can pass must be one celv2enc's parser knows (src/main.cpp: k == "--name").
static void TestOptionNamesExist() {
    std::string main = ReadFileBytes(g_repo + L"\\src\\main.cpp");
    if (main.empty()) {
        std::printf("SKIP: TestOptionNamesExist (no celv2 source at %s\\src\\main.cpp)\n", CheckShow(g_repo).c_str());
        return;
    }
    std::set<std::wstring> names;
    for (Quality q : { Quality::High, Quality::Standard, Quality::Small })
        for (Tune t : { Tune::None, Tune::Animation, Tune::Film, Tune::Still })
            for (const wchar_t* dev : { L"", L"cpu" })
                for (Speed sp : { Speed::Fast, Speed::Standard, Speed::Max }) {
                    Settings s;
                    s.quality = q; s.tune = t; s.device = dev; s.speed = sp;
                    for (const auto& a : EncoderArgs(s, L"t.ivf", { 2, L"s.stats", 1000 }))
                        if (a.size() > 1 && a[0] == L'-') names.insert(a);
                }
    // The --preset values the plugin passes (速い / とても遅い) are the ones celv2enc takes.
    CHECK(main.find("a.preset != \"max\" && a.preset != \"fast\"") != std::string::npos);
    for (const auto& o : AdvancedOptions()) names.insert(std::wstring(L"--") + o.name);
    for (const auto& n : names) {
        std::string k = "k == \"" + CheckShow(n) + "\"";
        if (main.find(k) == std::string::npos) CheckFail(__FILE__, __LINE__, "celv2enc has no option " + CheckShow(n));
    }
}

// --- mux ---

static void WriteFileBytes(const std::wstring& path, const std::string& bytes) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (f) { fwrite(bytes.data(), 1, bytes.size(), f); fclose(f); }
}

static bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// The bundled DLL\celv2 first, then the DLL's folder; both tools from one folder.
static void TestFindTools() {
    std::wstring b = TempDir(L"dll B"), sub = b + L"\\celv2";
    CHECK(ToolFolders(b) == (V{ sub, b }));
    CHECK(ToolFolders(L"").empty());
    auto is = [](const Tools& t, const std::wstring& folder) {
        return t.celv2enc == folder + L"\\celv2enc.exe" && t.av2mux == folder + L"\\av2_mux.exe";
    };
    CreateDirectoryW(sub.c_str(), nullptr);
    WriteFileBytes(sub + L"\\celv2enc.exe", "x");  // celv2enc in DLL\celv2, av2_mux in the DLL's folder: never mixed
    WriteFileBytes(b + L"\\av2_mux.exe", "x");
    Tools none = FindTools(b);
    CHECK(none.celv2enc.empty() && none.av2mux.empty());
    WriteFileBytes(b + L"\\celv2enc.exe", "x");  // both in the DLL's folder
    CHECK(is(FindTools(b), b));
    WriteFileBytes(sub + L"\\av2_mux.exe", "x");  // the bundled subfolder first
    CHECK(is(FindTools(b), sub));
    RemoveTree(b);
}

static void Put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; i++) s += char((v >> (8 * i)) & 0xFF); }

// celv2enc's IVF: 32-byte header, then per frame a u32 size and a u64 pts.
static std::string Ivf(uint32_t rate, uint32_t scale, const std::vector<std::string>& frames) {
    std::string s = "DKIF";
    s += '\0'; s += '\0'; s += char(32); s += '\0';
    s += "AV02";
    s += char(64); s += '\0'; s += char(64); s += '\0';
    Put32(s, rate); Put32(s, scale); Put32(s, uint32_t(frames.size())); Put32(s, 0);
    uint32_t pts = 0;
    for (const auto& f : frames) { Put32(s, uint32_t(f.size())); Put32(s, pts++); Put32(s, 0); s += f; }
    return s;
}

static void TestIvfToObu() {
    std::wstring d = TempDir(L"ivf テスト");
    WriteFileBytes(d + L"\\a.ivf", Ivf(30000, 1001, { "abc", "de" }));
    int rate = 0, scale = 0;
    bool threw = false;
    try { IvfToObu(d + L"\\a.ivf", d + L"\\a.obu", &rate, &scale); } catch (const std::exception&) { threw = true; }
    CHECK(!threw);
    CHECK_EQ(ReadFileBytes(d + L"\\a.obu"), std::string("abcde"));
    CHECK_EQ(rate, 30000);
    CHECK_EQ(scale, 1001);
    RemoveTree(d);
}

static void TestIvfToObuBad() {
    std::wstring d = TempDir(L"ivf bad");
    int rate, scale;
    std::string bad = Ivf(30, 1, { "abc" });
    bad[0] = 'X';
    WriteFileBytes(d + L"\\a.ivf", bad);
    bool threw = false;
    try { IvfToObu(d + L"\\a.ivf", d + L"\\a.obu", &rate, &scale); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    std::string cut = Ivf(30, 1, { "abcdef" });
    cut.resize(cut.size() - 2);  // the frame says 6 bytes, 4 are left
    WriteFileBytes(d + L"\\b.ivf", cut);
    threw = false;
    try { IvfToObu(d + L"\\b.ivf", d + L"\\b.obu", &rate, &scale); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    CHECK(!Exists(d + L"\\b.obu"));
    threw = false;
    try { IvfToObu(d + L"\\missing.ivf", d + L"\\c.obu", &rate, &scale); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    RemoveTree(d);
}

static void TestMuxArgs() {
    CHECK_EQ(FpsText(30000, 1001), std::wstring(L"29.97002997002997"));
    CHECK_EQ(FpsText(60, 1), std::wstring(L"60"));
    CHECK_EQ(FpsText(24000, 1001), std::wstring(L"23.976023976023978"));
    CHECK(Av2MuxArgs(L"a.obu", L"o.mp4", 24, 1) == (V{ L"a.obu", L"-o", L"o.mp4", L"--fps", L"24", L"--colr-override", L"1:1:1:0" }));
}

// Not an MP4, or no file: an error, never a crash.
static void TestAddAudioBad() {
    std::wstring d = TempDir(L"add audio");
    WriteFileBytes(d + L"\\v.mp4", std::string("\0\0\0\x10" "ftypisom\0\0\0\0", 16));
    WriteFileBytes(d + L"\\a.m4a", "not an mp4 at all");
    for (const wchar_t* m4a : { L"a.m4a", L"missing.m4a" }) {
        bool threw = false;
        try { AddAudioTrack(d + L"\\v.mp4", d + L"\\" + m4a); } catch (const std::runtime_error&) { threw = true; }
        CHECK(threw);
    }
    RemoveTree(d);
}

// --- aac ---

static void TestAacSupported() {
    CHECK(AacSupported(48000, 2) && AacSupported(44100, 1));
    CHECK(!AacSupported(32000, 2));
    CHECK(!AacSupported(48000, 6));
}

// 1 kHz sine, interleaved 16-bit.
static std::vector<int16_t> Sine(int rate, int channels, int frames, int start) {
    std::vector<int16_t> s;
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < channels; c++) s.push_back(int16_t(8000 * std::sin(6.283185307 * 1000.0 * (start + i) / rate)));
    return s;
}

static void TestAacWrite() {
    std::wstring d = TempDir(L"aac テスト");
    std::wstring m4a = d + L"\\音 声.m4a", low = d + L"\\96k.m4a", err;
    for (int kbps : { 192, 96 }) {
        AacWriter w;
        CHECK(w.Open(kbps == 192 ? m4a : low, 48000, 2, AacKind::LC, kbps, &err));
        for (int i = 0; i < 20; i++) {
            auto s = Sine(48000, 2, 4800, i * 4800);
            CHECK(w.Write(s.data(), 4800, &err));
        }
        CHECK(w.Close(&err));
    }
    std::string b = ReadFileBytes(m4a);
    CHECK(b.size() > 10000);
    size_t lowSize = ReadFileBytes(low).size();  // 2 s: about 48 KB at 192 kbps, 24 KB at 96
    CHECK(lowSize > 10000 && lowSize < b.size() * 7 / 10);
    CHECK(b.size() > 8 && b.substr(4, 4) == "ftyp");
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, L"ffprobe.exe", nullptr, MAX_PATH, found, nullptr)) {
        Child c;
        CHECK(c.Start(found, { L"-v", L"error", L"-show_entries", L"stream=codec_name,sample_rate,channels:format=duration",
                               L"-of", L"default=nw=1", m4a }, false, &err));
        CHECK_EQ(c.Wait(), 0);
        std::string o = c.Output();
        CHECK(o.find("codec_name=aac") != std::string::npos);
        CHECK(o.find("sample_rate=48000") != std::string::npos);
        CHECK(o.find("channels=2") != std::string::npos);
        size_t p = o.find("duration=");
        CHECK(p != std::string::npos && std::abs(std::atof(o.c_str() + p + 9) - 2.0) < 0.1);
    } else {
        std::printf("skip: ffprobe check of the m4a (no ffprobe on PATH)\n");
    }
    RemoveTree(d);
}
// ffprobe's "key=value" lines for the first audio stream of a file, or "" without ffprobe.
static std::string ProbeAudio(const std::wstring& file) {
    wchar_t found[MAX_PATH];
    if (!SearchPathW(nullptr, L"ffprobe.exe", nullptr, MAX_PATH, found, nullptr)) return "";
    Child c;
    std::wstring err;
    if (!c.Start(found, { L"-v", L"error", L"-select_streams", L"a:0", L"-show_entries",
                          L"stream=codec_name,profile,sample_rate,channels:format=duration", L"-of", L"default=nw=1", file },
                 false, &err))
        return "";
    c.Wait();
    return c.Output();
}

// Windows' encoder writes HE-AACv2 (stereo, 24 / 32 / 48 kbps) and HE-AAC; a mono source goes in as stereo.
static void TestAacHe() {
    std::wstring d = TempDir(L"he-aac");
    std::wstring err;
    struct Case { AacKind kind; int kbps, channels; const wchar_t* file; const char* profile; };
    for (const Case& k : { Case{ AacKind::HEv2, 32, 2, L"\\v2.m4a", "profile=HE-AACv2" },
                           Case{ AacKind::HEv2, 24, 1, L"\\v2 mono.m4a", "profile=HE-AACv2" },
                           Case{ AacKind::HE, 64, 2, L"\\he.m4a", "profile=HE-AAC" } }) {
        std::wstring m4a = d + k.file;
        {
            AacWriter w;
            CHECK(w.Open(m4a, 48000, k.channels, k.kind, k.kbps, &err));
            for (int i = 0; i < 20; i++) {
                auto s = Sine(48000, k.channels, 4800, i * 4800);
                CHECK(w.Write(s.data(), 4800, &err));
            }
            CHECK(w.Close(&err));
        }
        size_t bytes = ReadFileBytes(m4a).size();  // 2 s
        CHECK(bytes > 3000 && bytes < size_t(k.kbps) * 1000 / 8 * 2 * 13 / 10);
        std::string o = ProbeAudio(m4a);
        if (o.empty()) { std::printf("skip: ffprobe check of HE-AAC (no ffprobe on PATH)\n"); continue; }
        CHECK(o.find(k.profile) != std::string::npos);
        CHECK(k.kind == AacKind::HEv2 || o.find("HE-AACv2") == std::string::npos);
        CHECK(o.find("channels=2") != std::string::npos);
        size_t p = o.find("duration=");
        CHECK(p != std::string::npos && std::abs(std::atof(o.c_str() + p + 9) - 2.0) < 0.15);
    }
    RemoveTree(d);
}

static void TestAacChoices() {
    CHECK(AacChoices().size() >= 10);
    CHECK(AacChoices()[0].kind == AacKind::LC && AacChoices()[0].kbps == 192);  // the default first
    CHECK(AacChoiceValid(AacKind::HEv2, 32) && AacChoiceValid(AacKind::LC, 96) && AacChoiceValid(AacKind::HE, 48));
    CHECK(!AacChoiceValid(AacKind::HEv2, 192) && !AacChoiceValid(AacKind::LC, 32) && !AacChoiceValid(AacKind::HEv2, 64));
}

// --- child ---

static std::wstring SelfExe() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}

static void TestQuoteArg() {
    CHECK_EQ(QuoteArg(L"plain"), std::wstring(L"plain"));
    CHECK_EQ(QuoteArg(L""), std::wstring(L"\"\""));
    CHECK_EQ(QuoteArg(L"a b"), std::wstring(L"\"a b\""));
    CHECK_EQ(QuoteArg(L"C:\\出力 先\\"), std::wstring(L"\"C:\\出力 先\\\\\""));
    CHECK_EQ(QuoteArg(L"say \"hi\""), std::wstring(L"\"say \\\"hi\\\"\""));
    CHECK_EQ(QuoteArg(L"a\\\\\"b"), std::wstring(L"\"a\\\\\\\\\\\"b\""));
}

// --- log (the information window's feed) ---

static void TestLineSplitter() {
    std::vector<std::string> got;
    LineSplitter sp([&](const std::string& l) { got.push_back(l); });
    sp.Feed("ab", 2);
    sp.Feed("c\r\nde\n", 6);
    sp.Feed("f", 1);
    CHECK(got == (std::vector<std::string>{ "abc", "de" }));
    sp.Flush();
    CHECK(got == (std::vector<std::string>{ "abc", "de", "f" }));
    sp.Flush();  // nothing left
    CHECK_EQ(got.size(), size_t(3));
}

// The information window keeps celv2enc's --profile summaries whole past its 3000 lines (サイズ指定: pass 1's, then
// pass 2's frame lines and its own), fed as encode.cpp feeds it: celv2enc's bytes split into lines. No window (no Open).
static void TestLogWindowKeepsProfile() {
    const std::string block = "celv2: profile begin\nwall                   9.2 s   4 frames, 2297 ms a frame\n"
                              "CPU by stage (% of the process CPU)\n  alt q              20.8 %\n  other              14.5 %\n"
                              "top wait          coder rows (wait for the RD pass's rows), 92 % of the frame wall\ncelv2: profile end\n";
    std::string bytes = "> celv2enc --profile 2\n" + block;
    for (int i = 0; i < 3500; i++) bytes += "celv2: frame " + std::to_string(i) + " C\n";
    bytes += block + "speed: 4 frames";
    LogWindow& w = LogWindow::Get();
    LineSplitter sp([&](const std::string& l) { w.Line(std::wstring(l.begin(), l.end())); });
    for (size_t p = 0; p < bytes.size(); p += 4096) sp.Feed(bytes.data() + p, std::min<size_t>(4096, bytes.size() - p));
    sp.Flush();
    std::wstring t = w.Text(), b;
    for (char c : block) b += c == '\n' ? std::wstring(L"\r\n") : std::wstring(1, wchar_t(c));
    const size_t first = t.find(b);
    CHECK(first == 0);  // pass 1's, now the oldest lines
    CHECK(first != std::wstring::npos && t.find(b, first + 1) != std::wstring::npos);
    CHECK_EQ(size_t(std::count(t.begin(), t.end(), L'\n')), size_t(3000));  // 3000 lines, each with its \r\n (no status line)
    // 3516 lines: the oldest 516 but the summary's gone, the command line and frames 0-514.
    CHECK(t.find(L"celv2: frame 514 C\r\n") == std::wstring::npos && t.find(L"\r\ncelv2: frame 515 C\r\n") != std::wstring::npos);
    // A summary that never ends keeps no more than 3000 lines either.
    w.Line(L"celv2: profile begin");
    for (int i = 0; i < 3100; i++) w.Line(L"x");
    t = w.Text();
    CHECK_EQ(size_t(std::count(t.begin(), t.end(), L'\n')), size_t(3000));
}

static void TestElapsedText() {
    CHECK_EQ(ElapsedText(0), std::wstring(L"0:00"));
    CHECK_EQ(ElapsedText(65999), std::wstring(L"1:05"));
    CHECK_EQ(ElapsedText(3723000), std::wstring(L"1:02:03"));
}

// The status line: the rest estimated from the average time per frame so far, and the clock time it ends.
static void TestProgressText() {
    SYSTEMTIME now = {};
    now.wYear = 2026; now.wMonth = 11; now.wDay = 1; now.wHour = 15; now.wMinute = 40;
    CHECK_EQ(ProgressText(0, 300, 5000, now), std::wstring(L"符号化 0 / 300 フレーム（経過 0:05）"));
    CHECK_EQ(ProgressText(100, 300, 60000, now),
             std::wstring(L"符号化 100 / 300 フレーム（経過 1:00、残り約 2:00、終了予定 15:42）"));
    CHECK_EQ(ProgressText(300, 300, 90000, now), std::wstring(L"符号化 300 / 300 フレーム（経過 1:30）"));
    now.wHour = 23; now.wMinute = 59;
    CHECK_EQ(ProgressText(1, 3, 60000, now),
             std::wstring(L"符号化 1 / 3 フレーム（経過 1:00、残り約 2:00、終了予定 翌日 0:01）"));
}

static void TestChildOnOutput() {
    Child c;
    std::string seen;
    std::mutex mu;
    c.OnOutput([&](const char* p, size_t n) { std::lock_guard<std::mutex> l(mu); seen.append(p, n); });
    std::wstring err;
    CHECK(c.Start(SelfExe(), { L"--child-echo", L"0" }, true, &err));
    c.CloseStdin();
    CHECK_EQ(c.Wait(), 0);
    CHECK(!seen.empty());
    CHECK(seen == c.Output());
}

static void TestChildPipe() {
    Child c;
    std::wstring err;
    CHECK(c.Start(SelfExe(), { L"--child-echo", L"7", L"引数 あり" }, true, &err));
    std::vector<char> mb(1 << 20, 'x');
    CHECK(c.Write(mb.data(), mb.size()));
    c.CloseStdin();
    CHECK_EQ(c.Wait(), 7);
    std::string out = c.Output();
    CHECK(out.find("read 1048576") != std::string::npos);
    CHECK(out.find("out line") != std::string::npos);
    CHECK(out.find("args 4") != std::string::npos);  // the exe, the two words and the spaced Japanese one
    std::wstring t = c.Tail(1);
    CHECK(t == L"out line" || t == L"read 1048576" || t == L"args 4");
}

static void TestChildEarlyExit() {
    Child c;
    std::wstring err;
    CHECK(c.Start(SelfExe(), { L"--child-echo-noread", L"3" }, true, &err));
    std::vector<char> mb(1 << 20, 'x');
    bool failed = false;
    for (int i = 0; i < 64 && !failed; i++) failed = !c.Write(mb.data(), mb.size());
    CHECK(failed);
    CHECK_EQ(c.Wait(), 3);
    CHECK_EQ(c.Tail(4), std::wstring(L"bye"));
}

// Review fix: celv2enc and av2_mux write UTF-8 (their manifests set the UTF-8 code page).
static void TestChildTailUtf8() {
    Child c;
    std::wstring err;
    CHECK(c.Start(SelfExe(), { L"--child-echo-utf8", L"0" }, false, &err));
    c.Wait();
    CHECK_EQ(c.Tail(1), std::wstring(L"エラー: 出力 先"));
}
// Finding 1 of the v0.4.1 review: with --profile the over line and a real error come before 40 timing lines.
static void TestChildTiming() {
    for (const wchar_t* last : { L"celv2enc: over --target-size by 5 bytes", L"celv2enc: over --target-size by 5 bytes even at qindex 255",
                                 L"celv2enc: error: bad input" }) {
        Child c;
        std::wstring err;
        CHECK(c.Start(SelfExe(), { L"--child-echo-timing", L"3", last }, false, &err));
        CHECK_EQ(c.Wait(), 3);
        CHECK_EQ(c.LastLine(L"celv2enc: over --target-size"), std::wstring(last).find(L"over") != std::wstring::npos ? std::wstring(last) : L"");
        CHECK_EQ(c.Tail(2), L"speed: 1 fps\n" + std::wstring(last));
    }
}

static void TestChildMissingExe() {
    Child c;
    std::wstring err;
    CHECK(!c.Start(L"C:\\no\\such\\tool.exe", {}, false, &err));
    CHECK(!err.empty());
}

// 40 lines of celv2enc --profile timing, as it prints them after its last line (vk-times from the engines'
// destructors, then the summary at exit).
static void PrintTiming() {
    for (int i = 0; i < 14; i++) std::fprintf(stderr, "celv2enc: vk-times: engine %d 1.0 ms\n", i);
    std::fprintf(stderr, "celv2enc: profile: 2\ncelv2: profile begin\n");
    for (int i = 0; i < 22; i++) std::fprintf(stderr, "  stage %d  1.0 %%\n", i);
    std::fprintf(stderr, "celv2: profile end\ncelv2enc: vk-times: total 1.0 ms\n");
}

// Modes the child tests run this exe in.
static int ChildMode(int argc, wchar_t** argv) {
    std::wstring mode = argv[1];
    int code = _wtoi(argv[2]);
    if (mode == L"--child-echo-utf8") {
        std::fprintf(stderr, "%s\n", u8"エラー: 出力 先");
        return code;
    }
    if (mode == L"--child-echo-noread") {
        std::fprintf(stderr, "bye\n");
        return code;
    }
    if (mode == L"--child-echo-timing") {  // argv[3], then --profile's timing
        std::fprintf(stderr, "speed: 1 fps\n%s\n", CheckShow(std::wstring(argv[3])).c_str());
        PrintTiming();
        return code;
    }
    size_t total = 0, n;
    char buf[65536];
    while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) total += n;
    std::fprintf(stderr, "read %zu\n", total);
    std::printf("out line\nargs %d\n", argc);
    return code;
}

// --- encode (func_output) ---

// A fake AviUtl2: a gradient that moves with the frame number, a 1 kHz sine.
static int g_fw, g_fh, g_fetched, g_abortAt;
static int g_arate, g_ach;
static std::vector<uint16_t> g_frame;
static std::vector<int16_t> g_pcm;
static std::vector<std::pair<std::wstring, bool>> g_reports;

static void* FakeVideo(int frame, DWORD format) {
    if (format != MAKEFOURCC('P', 'A', '6', '4')) return nullptr;
    g_fetched++;
    g_frame.assign(size_t(g_fw) * g_fh * 4, 65535);
    for (int y = 0; y < g_fh; y++)
        for (int x = 0; x < g_fw; x++) {
            uint16_t* p = &g_frame[(size_t(y) * g_fw + x) * 4];
            p[0] = uint16_t(((x + frame * 3) % g_fw) * 65535 / g_fw);
            p[1] = uint16_t(y * 65535 / g_fh);
            p[2] = uint16_t(32768);
        }
    return g_frame.data();
}
static int g_audioN;
static void* FakeAudio(int start, int length, int* readed, DWORD format) {
    *readed = 0;
    if (format != WAVE_FORMAT_PCM || start >= g_audioN) return nullptr;
    int n = std::min(length, g_audioN - start);
    g_pcm = Sine(g_arate, g_ach, n, start);
    *readed = n;
    return g_pcm.data();
}
static bool FakeAbort() { return g_abortAt >= 0 && g_fetched >= g_abortAt; }
static void FakeRest(int, int) {}
static void FakeBuffer(int, int) {}
static void Record(const std::wstring& m, bool error) { g_reports.push_back({ m, error }); }

// What Encode writes to the information window. Status comes from celv2enc's reader thread.
struct FakeLog : Log {
    std::mutex mu;
    std::vector<std::wstring> lines, statuses;
    void Line(const std::wstring& l) override { std::lock_guard<std::mutex> g(mu); lines.push_back(l); }
    void Status(const std::wstring& s) override { std::lock_guard<std::mutex> g(mu); statuses.push_back(s); }
    bool Has(const std::wstring& t) {
        for (auto& l : lines) if (l.find(t) != std::wstring::npos) return true;
        return false;
    }
    bool LastStarts(const std::wstring& t) { return !lines.empty() && lines.back().rfind(t, 0) == 0; }
};

static OUTPUT_INFO FakeInfo(int w, int h, int n, int rate, int scale, int arate, int ach, int audioN, const std::wstring& out) {
    static std::wstring save;
    save = out;
    g_fw = w; g_fh = h; g_fetched = 0; g_abortAt = -1; g_arate = arate; g_ach = ach; g_audioN = audioN;
    g_reports.clear();
    OUTPUT_INFO o = {};
    o.flag = OUTPUT_INFO::FLAG_VIDEO | (audioN > 0 ? OUTPUT_INFO::FLAG_AUDIO : 0);
    o.w = w; o.h = h; o.rate = rate; o.scale = scale; o.n = n;
    o.audio_rate = arate; o.audio_ch = ach; o.audio_n = audioN;
    o.savefile = save.c_str();
    o.func_get_video = FakeVideo;
    o.func_get_audio = FakeAudio;
    o.func_is_abort = FakeAbort;
    o.func_rest_time_disp = FakeRest;
    o.func_set_buffer_size = FakeBuffer;
    return o;
}

static bool ReportHas(const std::wstring& text) {
    for (auto& r : g_reports) if (r.first.find(text) != std::wstring::npos) return true;
    return false;
}
static bool NoTempLeft(const std::wstring& dir) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((dir + L"\\.celv2-*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return true;
    FindClose(h);
    std::printf("left behind: %s\n", CheckShow(std::wstring(f.cFileName)).c_str());
    return false;
}
static bool IsMp4(const std::wstring& path) {
    std::string b = ReadFileBytes(path);
    return b.size() > 8 && b.substr(4, 4) == "ftyp";
}
static bool HaveTools(const char* test) {
    Tools t = FindTools(g_tools);
    if (!g_tools.empty() && !t.celv2enc.empty() && !t.av2mux.empty()) return true;
    std::printf("skip: %s (no toolsDir with celv2enc.exe and av2_mux.exe)\n", test);
    return false;
}
// Settings that decide on the CPU (works on every PC); the encode tests pass toolsDir as the plugin's folder.
static Settings ToolSettings() {
    Settings s;
    s.device = L"cpu";
    return s;
}

static void TestEncodeOddSize() {
    std::wstring d = TempDir(L"odd");
    OUTPUT_INFO o = FakeInfo(65, 64, 2, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    CHECK(!Encode(&o, ToolSettings(), g_tools, Record));
    CHECK(ReportHas(L"偶数"));
    CHECK(g_fetched == 0);
    RemoveTree(d);
}

static void TestEncodeMissingTools() {
    std::wstring d = TempDir(L"no tools");
    OUTPUT_INFO o = FakeInfo(64, 64, 2, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    Settings s;
    CHECK(!Encode(&o, s, d, Record));  // a plugin folder with no celv2 subfolder and no tools
    CHECK(ReportHas(L"celv2enc.exe"));
    CHECK(!g_reports.empty() && g_reports[0].second);
    RemoveTree(d);
}

static void TestEncodeVideoOnly() {
    if (!HaveTools("TestEncodeVideoOnly")) return;
    std::wstring d = TempDir(L"出力 先");
    std::wstring out = d + L"\\動画 1.mp4";
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30000, 1001, 0, 0, 0, out);
    FakeLog log;
    CHECK(Encode(&o, ToolSettings(), g_tools, Record, &log));
    CHECK(g_reports.empty());
    CHECK(log.Has(L"--progress"));  // the celv2enc command line
    CHECK(log.Has(L"speed:"));      // celv2enc's own output
    CHECK(log.Has(L"av2_mux"));
    CHECK(!log.statuses.empty() && log.statuses.back().find(L"符号化 10 / 10 フレーム") != std::wstring::npos);
    CHECK(!log.Has(L"progress frame="));  // progress goes to the status line only
    CHECK(log.LastStarts(L"完了"));
    for (auto& r : g_reports) std::printf("report: %s\n", CheckShow(r.first).c_str());
    CHECK(IsMp4(out));
    CHECK_EQ(g_fetched, 10);
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// 詳細設定 and the extra options reach the real celv2enc: --psnr (an extra option) makes it print its PSNR, which the
// log shows; the GUI's --workers auto stays when 場面ごとの並列 is not set, --priority below gives way to normal.
static void TestEncodeAdvanced() {
    if (!HaveTools("TestEncodeAdvanced")) return;
    std::wstring d = TempDir(L"advanced");
    OUTPUT_INFO o = FakeInfo(64, 64, 6, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    Settings s = ToolSettings();
    s.advanced = { { L"priority", L"normal" }, { L"bframes", L"3" }, { L"cdef", L"0" } };
    s.extra = L"--psnr";
    FakeLog log;
    CHECK(Encode(&o, s, g_tools, Record, &log));
    CHECK(log.Has(L"--workers auto --bframes 3 --cdef 0 --priority normal --psnr"));
    CHECK(log.Has(L"psnr: "));
    CHECK(IsMp4(d + L"\\o.mp4"));
    RemoveTree(d);
}

static void TestEncodeTwiceSamePath() {
    if (!HaveTools("TestEncodeTwiceSamePath")) return;
    std::wstring d = TempDir(L"twice");
    std::wstring out = d + L"\\o.mp4";
    for (int i = 0; i < 2; i++) {
        OUTPUT_INFO o = FakeInfo(64, 64, 4, 24, 1, 0, 0, 0, out);
        CHECK(Encode(&o, ToolSettings(), g_tools, Record));
        CHECK(IsMp4(out));
    }
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// HE-AACv2 through the whole route: AviUtl2's PCM -> Windows' encoder -> AddAudioTrack -> the MP4.
static void TestEncodeHeAacV2() {
    if (!HaveTools("TestEncodeHeAacV2")) return;
    std::wstring d = TempDir(L"he-aac v2");
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 48000, 2, 16000, d + L"\\o.mp4");
    Settings s = ToolSettings();
    s.aacKind = AacKind::HEv2;
    s.audioKbps = 32;
    CHECK(Encode(&o, s, g_tools, Record));
    CHECK(g_reports.empty());
    std::string a = ProbeAudio(d + L"\\o.mp4");
    if (a.empty()) std::printf("skip: ffprobe check of TestEncodeHeAacV2 (no ffprobe on PATH)\n");
    else CHECK(a.find("profile=HE-AACv2") != std::string::npos);
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// The audio goes into the MP4 itself: both streams, the same length, nothing next to it.
static void TestEncodeAudio48k() {
    if (!HaveTools("TestEncodeAudio48k")) return;
    std::wstring d = TempDir(L"音声 48k");
    std::wstring out = d + L"\\o.mp4";
    OUTPUT_INFO o = FakeInfo(64, 64, 30, 30, 1, 48000, 2, 48000, out);
    FakeLog log;
    CHECK(Encode(&o, ToolSettings(), g_tools, Record, &log));
    CHECK(g_reports.empty());
    CHECK(log.Has(L"音声を MP4 に入れました"));
    CHECK(IsMp4(out));
    CHECK(!Exists(d + L"\\o.m4a"));
    wchar_t ffprobe[MAX_PATH];
    if (SearchPathW(nullptr, L"ffprobe.exe", nullptr, MAX_PATH, ffprobe, nullptr)) {
        Child c;
        std::wstring err;
        CHECK(c.Start(ffprobe, { L"-v", L"error", L"-show_entries", L"stream=codec_name,codec_type,duration", L"-of", L"csv=p=0", out },
                      false, &err));
        CHECK_EQ(c.Wait(), 0);
        std::string p = c.Output();  // a video line, and "aac,audio,1.0xx"
        CHECK(p.find("video") != std::string::npos);
        size_t at = p.find("aac,audio,");
        CHECK(at != std::string::npos && std::abs(std::atof(p.c_str() + at + 10) - 1.0) < 0.1);
    } else {
        std::printf("skip: ffprobe check of TestEncodeAudio48k (no ffprobe on PATH)\n");
    }
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

static void TestEncodeAudio32k() {
    if (!HaveTools("TestEncodeAudio32k")) return;
    std::wstring d = TempDir(L"32k");
    OUTPUT_INFO o = FakeInfo(64, 64, 4, 30, 1, 32000, 2, 4000, d + L"\\o.mp4");
    CHECK(Encode(&o, ToolSettings(), g_tools, Record));
    CHECK(ReportHas(L"32000 Hz"));
    CHECK(IsMp4(d + L"\\o.mp4"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

static void TestEncodeAbort() {
    if (!HaveTools("TestEncodeAbort")) return;
    std::wstring d = TempDir(L"abort");
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 48000, 2, 16000, d + L"\\o.mp4");
    g_abortAt = 3;
    FakeLog log;
    CHECK(!Encode(&o, ToolSettings(), g_tools, Record, &log));
    CHECK(log.LastStarts(L"中止"));
    CHECK(g_reports.empty());
    CHECK_EQ(g_fetched, 3);
    CHECK(!Exists(d + L"\\o.mp4"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

static void TestEncodeBadExtra() {
    if (!HaveTools("TestEncodeBadExtra")) return;
    std::wstring d = TempDir(L"bad extra");
    Settings s = ToolSettings();
    s.extra = L"--bogus 1";
    // Large frames so the pipe fills before celv2enc's error ends it.
    OUTPUT_INFO o = FakeInfo(1920, 1080, 60, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    ULONGLONG t0 = GetTickCount64();
    FakeLog log;
    CHECK(!Encode(&o, s, g_tools, Record, &log));
    CHECK(GetTickCount64() - t0 < 8000);
    CHECK(ReportHas(L"unknown option --bogus"));
    CHECK(log.Has(L"エラー: celv2enc が失敗しました"));
    CHECK(log.LastStarts(L"失敗"));
    CHECK(!Exists(d + L"\\o.mp4"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}
// Review fix: an abort pressed while celv2enc codes its last frames stops it.
static void TestEncodeAbortWhileFlushing() {
    if (!HaveTools("TestEncodeAbortWhileFlushing")) return;
    std::wstring d = TempDir(L"abort flush");
    OUTPUT_INFO o = FakeInfo(64, 64, 8, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    g_abortAt = 8;  // true from the moment the last frame has been handed over
    CHECK(!Encode(&o, ToolSettings(), g_tools, Record));
    CHECK(g_reports.empty());
    CHECK_EQ(g_fetched, 8);
    CHECK(!Exists(d + L"\\o.mp4"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// Review fix: an exception (out of memory, a throwing host callback) must not reach AviUtl2.
static void* ThrowingVideo(int frame, DWORD format) {
    if (frame == 2) throw std::runtime_error("boom");
    return FakeVideo(frame, format);
}
static void TestEncodeThrows() {
    if (!HaveTools("TestEncodeThrows")) return;
    std::wstring d = TempDir(L"throws");
    OUTPUT_INFO o = FakeInfo(64, 64, 4, 30, 1, 0, 0, 0, d + L"\\o.mp4");
    o.func_get_video = ThrowingVideo;
    bool escaped = false, ok = true;
    try { ok = Encode(&o, ToolSettings(), g_tools, Record); } catch (...) { escaped = true; }
    CHECK(!escaped);
    CHECK(!ok);
    CHECK(!g_reports.empty() && g_reports[0].second);
    CHECK(!Exists(d + L"\\o.mp4"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// --- サイズ指定 ---

static std::map<std::string, double> StreamDurations(const std::wstring& file);
static long long SizeOf(const std::wstring& path) { return (long long)ReadFileBytes(path).size(); }
// The number right after `key` in the first log line that has it; -1 when none.
static long long LoggedNumber(FakeLog& log, const std::wstring& key) {
    for (auto& l : log.lines) {
        size_t at = l.find(key);
        if (at != std::wstring::npos) return _wtoi64(l.c_str() + at + key.size());
    }
    return -1;
}

// Two runs over the timeline (pass 1, then pass 2 at the video's budget: the target less the audio and the MP4's boxes),
// the audio lowered to fit 1/8 of the target, both runs' progress in the log, and the MP4 within the target.
static void TestEncodeTargetSize() {
    if (!HaveTools("TestEncodeTargetSize")) return;
    std::wstring d = TempDir(L"サイズ 指定"), out = d + L"\\o.mp4";
    OUTPUT_INFO o = FakeInfo(64, 64, 30, 30, 1, 48000, 2, 48000, out);  // 1 s of audio
    Settings s = ToolSettings();
    s.targetSizeMB = 0.1;  // 100 kbps over the second: AAC 192 -> 96
    FakeLog log;
    CHECK(Encode(&o, s, g_tools, Record, &log));
    for (auto& r : g_reports) std::printf("report: %s\n", CheckShow(r.first).c_str());
    CHECK(g_reports.empty());
    CHECK(IsMp4(out));
    const long long size = SizeOf(out);
    std::printf("target size: %lld of 100000 bytes\n", size);
    CHECK(size > 0 && size <= 100000);
    CHECK_EQ(g_fetched, 60);  // the timeline twice
    CHECK(log.Has(L"音声 AAC 96 kbps（サイズ指定に合わせて）"));
    CHECK(log.Has(L"下調べ（1 回目）"));
    CHECK(log.Has(L"--priority below --pass 1 --stats "));
    CHECK(log.Has(L"本番（2 回目）"));
    CHECK(log.Has(L"--priority below --pass 2 --stats "));
    CHECK(log.Has(L"target-size: "));  // celv2enc's own line
    CHECK(log.Has(L"音声を MP4 に入れました"));
    CHECK(log.LastStarts(L"完了"));
    // The budget: the target less the m4a and ContainerBytes (the first pass 2; a retry would lower it).
    const long long budget = LoggedNumber(log, L"--target-size "), m4a = LoggedNumber(log, L"バイト、音声 ");
    CHECK(m4a > 0);
    CHECK_EQ(budget, 100000 - m4a - ContainerBytes(30));
    // ContainerBytes on the safe side of the real MP4's boxes: MP4 - IVF - m4a.
    const long long video = LoggedNumber(log, L"%）、映像 ");
    std::printf("target size: MP4 - IVF - m4a = %lld (ContainerBytes %lld)\n", size - video - m4a, ContainerBytes(30));
    CHECK(video > 0 && size - video - m4a <= ContainerBytes(30));
    bool pass1 = false, pass2 = false;
    for (auto& st : log.statuses) {
        pass1 |= st.rfind(L"下調べ（1 回目） 符号化 ", 0) == 0;
        pass2 |= st.rfind(L"本番（2 回目） 符号化 ", 0) == 0;
    }
    CHECK(pass1 && pass2);
    auto dur = StreamDurations(out);
    if (!dur.empty()) CHECK(dur.count("video") && dur.count("audio"));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// The gradient with noise on it, new in each frame: the bytes a size target has to hold down.
static void* NoisyVideo(int frame, DWORD format) {
    void* p = FakeVideo(frame, format);
    uint32_t x = 2463534242u + uint32_t(frame) * 7919u;
    for (size_t i = 0; i < g_frame.size(); i += 4)
        for (int c = 0; c < 3; c++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            g_frame[i + c] = uint16_t(std::min(65535u, g_frame[i + c] / 2u + (x & 0x7FFF)));
        }
    return p;
}

// A target under what the settings' qindex gives: pass 2 codes coarser to fit it.
static void TestEncodeTargetShrinks() {
    if (!HaveTools("TestEncodeTargetShrinks")) return;
    std::wstring d = TempDir(L"target shrinks"), out = d + L"\\o.mp4";
    OUTPUT_INFO o = FakeInfo(128, 128, 10, 30, 1, 0, 0, 0, out);
    o.func_get_video = NoisyVideo;
    Settings s = ToolSettings();
    s.quality = Quality::High;
    CHECK(Encode(&o, s, g_tools, Record));
    const long long free = SizeOf(out);
    s.targetSizeMB = free * 0.7 / 1e6;
    const long long target = TargetBytes(s);
    o = FakeInfo(128, 128, 10, 30, 1, 0, 0, 0, out);
    o.func_get_video = NoisyVideo;
    FakeLog log;
    CHECK(Encode(&o, s, g_tools, Record, &log));
    for (auto& r : g_reports) std::printf("report: %s\n", CheckShow(r.first).c_str());
    CHECK(g_reports.empty());
    const long long size = SizeOf(out);
    std::printf("target size: %lld of %lld bytes (%lld at qindex 60)\n", size, target, free);
    CHECK(size <= target && size > target / 2);
    CHECK(log.Has(L"サイズ指定: "));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

// Too small: stopped before pass 2 when nothing is left for the video after the audio and ContainerBytes, with the
// GUI's message when even qindex 255 cannot fit, or when the audio alone is over. Nothing is left, the MP4 included.
static void TestEncodeTargetTooSmall() {
    if (!HaveTools("TestEncodeTargetTooSmall")) return;
    std::wstring d = TempDir(L"too small"), out = d + L"\\o.mp4";
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 0, 0, 0, out);
    Settings s = ToolSettings();
    s.targetSizeMB = 0.001;  // 1000 bytes: less than the MP4's own boxes
    FakeLog log;
    CHECK(!Encode(&o, s, g_tools, Record, &log));
    CHECK(ReportHas(L"指定サイズが小さすぎます: 音声（0 バイト）と MP4 自体の入れ物（約 1810 バイト）だけで指定の 1000 バイトに達し"));
    CHECK(!ReportHas(L"-0.00"));
    CHECK(!g_reports.empty() && g_reports[0].second);
    CHECK_EQ(g_fetched, 10);  // pass 1 only
    CHECK(!log.Has(L"本番（2 回目）"));
    CHECK(log.LastStarts(L"失敗"));
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));

    o = FakeInfo(640, 360, 10, 30, 1, 0, 0, 0, out);  // noise: kilobytes a frame even at qindex 255
    o.func_get_video = NoisyVideo;
    s.targetSizeMB = 0.002;  // a budget of 190 bytes
    FakeLog log2;
    CHECK(!Encode(&o, s, g_tools, Record, &log2));
    for (auto& r : g_reports) std::printf("report: %s\n", CheckShow(r.first).c_str());
    CHECK(ReportHas(L"指定サイズに収まりません: いちばん粗い画質（qindex 255）でも"));
    CHECK(ReportHas(L"MB を超えます。") && !ReportHas(L"使える -"));
    CHECK_EQ(g_fetched, 10);
    CHECK(!log2.Has(L"本番（2 回目）"));
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));

    o = FakeInfo(64, 64, 30, 30, 1, 48000, 2, 48000, out);  // 1 s of AAC 96 kbps is about 12 KB
    s.targetSizeMB = 0.01;
    CHECK(!Encode(&o, s, g_tools, Record));
    CHECK(ReportHas(L"音声だけで指定サイズを超えます"));
    CHECK_EQ(g_fetched, 30);
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));
    RemoveTree(d);
}

static std::wstring Env(const wchar_t* name) {
    wchar_t b[1024];
    DWORD n = GetEnvironmentVariableW(name, b, 1024);
    return n && n < 1024 ? std::wstring(b, n) : L"";
}
// tests.exe copied as celv2enc.exe (TestEncodeTargetStub): the real celv2enc (CELV2_STUB_REAL) with the same arguments,
// but in pass 2 CELV2_STUB decides: "over" / "over255" run it as one pass at the preset (so the IVF is that of no
// サイズ指定) and then exit 3 over --target-size (" even at qindex 255" for over255); "overonce" is "over" while the
// file CELV2_STUB_ONCE is there (and deletes it); "clean" first runs RemoveStaleTemps on the output's folder as
// another export starting now would. With CELV2_STUB_TIMING set, --profile's 40 timing lines follow the over line.
static int StubMain(int argc, wchar_t** argv) {
    V args(argv + 1, argv + argc);
    const std::wstring mode = Env(L"CELV2_STUB"), real = Env(L"CELV2_STUB_REAL");
    auto pass = std::find(args.begin(), args.end(), L"--pass");
    const bool pass2 = pass != args.end() && pass + 1 != args.end() && pass[1] == L"2";
    bool over = pass2 && (mode == L"over" || mode == L"over255");
    if (pass2 && mode == L"overonce") over = DeleteFileW(Env(L"CELV2_STUB_ONCE").c_str()) != 0;
    if (pass2 && mode == L"clean") {
        auto o = std::find(args.begin(), args.end(), L"-o");
        FILETIME later;
        GetSystemTimeAsFileTime(&later);
        later.dwHighDateTime += 1;  // about 7 minutes on: every file of the run is older
        if (o != args.end() && o + 1 != args.end()) RemoveStaleTemps(o[1].substr(0, o[1].find_last_of(L'\\')), later);
    }
    if (over) args.erase(pass, args.end());  // --pass 2 --stats <file> --target-size <bytes> come last
    std::wstring cmd = CommandLine(real, args);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(real.c_str(), &cmd[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 99;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 99;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code || !over) return int(code);
    std::fprintf(stderr, "celv2enc: over --target-size by 1 bytes%s\n", mode == L"over255" ? " even at qindex 255" : "");
    if (!Env(L"CELV2_STUB_TIMING").empty()) PrintTiming();
    std::fflush(stderr);
    return 3;
}

// Pass 2 over its budget (exit 3) against the stand-in above, whose MP4 is that of no サイズ指定 (`free`): within the
// target it is a success, as the budget's ContainerBytes is on the safe side; over at qindex 255 with the MP4 over is
// the error; over is a retry by the real MP4's excess. And another export's RemoveStaleTemps between the passes takes
// none of the run's files (the stats file is held open).
static void TestEncodeTargetStub() {
    if (!HaveTools("TestEncodeTargetStub")) return;
    std::wstring d = TempDir(L"target stub"), tools = TempDir(L"stub tools"), out = d + L"\\o.mp4", once = d + L"\\once";
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const Tools real = FindTools(g_tools);
    CHECK(CopyFileW(self, (tools + L"\\celv2enc.exe").c_str(), FALSE));
    CHECK(CopyFileW(real.av2mux.c_str(), (tools + L"\\av2_mux.exe").c_str(), FALSE));
    SetEnvironmentVariableW(L"CELV2_STUB_REAL", real.celv2enc.c_str());
    SetEnvironmentVariableW(L"CELV2_STUB_ONCE", once.c_str());
    auto run = [&](const wchar_t* mode, long long target, FakeLog* log, int audioN = 0) {
        SetEnvironmentVariableW(L"CELV2_STUB", mode);
        OUTPUT_INFO o = FakeInfo(128, 128, 10, 30, 1, 48000, 2, audioN, out);
        o.func_get_video = NoisyVideo;
        Settings s = ToolSettings();
        s.targetSizeMB = target ? (target + 0.5) / 1e6 : 0;
        bool ok = Encode(&o, s, tools, Record, log);
        for (auto& r : g_reports) std::printf("report: %s\n", CheckShow(r.first).c_str());
        return ok;
    };
    FakeLog l0;
    CHECK(run(L"", 0, &l0));
    const long long free = SizeOf(out);
    std::printf("target stub: %lld bytes without サイズ指定\n", free);
    CHECK(free > 2 * ContainerBytes(10));  // the budget, and room for qindex 255

    FakeLog la;  // over the budget, the MP4 within the target
    CHECK(run(L"over", free, &la));
    CHECK(g_reports.empty());
    CHECK_EQ(SizeOf(out), free);
    CHECK_EQ(g_fetched, 20);
    CHECK(!la.Has(L"やり直し"));
    CHECK(NoTempLeft(d));

    FakeLog lb;  // over at qindex 255 and the MP4 over: the error, no retry
    CHECK(!run(L"over255", free - 1, &lb));
    CHECK(ReportHas(L"いちばん粗い画質（qindex 255）でも映像が "));
    CHECK(ReportHas(L"MP4 が " + std::to_wstring(free) + L" バイトになり、指定の " + std::to_wstring(free - 1) + L" バイト"));
    CHECK_EQ(g_fetched, 20);
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));

    // The same two with 処理時間を測定する (--profile 2): its timing after the over line changes nothing.
    SetEnvironmentVariableW(L"CELV2_STUB_TIMING", L"1");
    FakeLog lpa;
    CHECK(run(L"over", free, &lpa));
    CHECK(g_reports.empty());
    CHECK_EQ(SizeOf(out), free);
    CHECK(NoTempLeft(d));
    FakeLog lpb;
    CHECK(!run(L"over255", free - 1, &lpb));
    CHECK(ReportHas(L"いちばん粗い画質（qindex 255）でも映像が "));
    CHECK(!ReportHas(L"終了コード"));
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));
    SetEnvironmentVariableW(L"CELV2_STUB_TIMING", nullptr);

    FakeLog lc;  // over each time: retries (by celv2enc's excess) until the budget is gone, then the last MP4's size
    CHECK(!run(L"over", free - 1, &lc));
    CHECK(ReportHas(L"指定サイズに収まりませんでした（最後の MP4: " + std::to_wstring(free) + L" バイト"));
    CHECK(g_fetched >= 30 && g_fetched <= 50);
    CHECK(lc.Has(L"本番（2 回目、やり直し 1）"));
    CHECK(!Exists(out));
    CHECK(NoTempLeft(d));

    WriteFileBytes(once, "x");
    FakeLog ld;  // over once: the retry (the real pass 2 at a lower budget) fits
    CHECK(run(L"overonce", free - 1, &ld));
    CHECK(g_reports.empty());
    CHECK(ld.Has(L"本番（2 回目、やり直し 1）"));
    CHECK(SizeOf(out) <= free - 1);
    CHECK(!Exists(once));
    CHECK(NoTempLeft(d));

    FakeLog le;  // another export's clean-up between the passes: the stats and the m4a stay
    CHECK(run(L"clean", free + 200000, &le, 48000));
    CHECK(g_reports.empty());
    CHECK(le.Has(L"音声を MP4 に入れました"));
    CHECK(SizeOf(out) <= free + 200000);
    CHECK(NoTempLeft(d));

    SetEnvironmentVariableW(L"CELV2_STUB", nullptr);
    SetEnvironmentVariableW(L"CELV2_STUB_REAL", nullptr);
    SetEnvironmentVariableW(L"CELV2_STUB_ONCE", nullptr);
    RemoveTree(tools);
    RemoveTree(d);
}

// An abort in pass 1 and in pass 2 stops it and leaves nothing: no MP4, no .celv2-* (the stats included).
static void TestEncodeTargetAbort() {
    if (!HaveTools("TestEncodeTargetAbort")) return;
    std::wstring d = TempDir(L"target abort"), out = d + L"\\o.mp4";
    Settings s = ToolSettings();
    s.targetSizeMB = 0.1;
    for (int at : { 3, 10 + 3 }) {
        OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 48000, 2, 16000, out);
        g_abortAt = at;
        FakeLog log;
        CHECK(!Encode(&o, s, g_tools, Record, &log));
        CHECK(g_reports.empty());
        CHECK(log.LastStarts(L"中止"));
        CHECK_EQ(g_fetched, at);
        CHECK(log.Has(L"本番（2 回目）") == (at > 10));
        CHECK(!Exists(out));
        CHECK(NoTempLeft(d));
    }
    RemoveTree(d);
}

// --- the audio track in the MP4, long paths, stale temporary files ---

static uint64_t BeAt(const std::string& b, size_t at, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | uint8_t(b[at + i]);
    return v;
}
static void PutBeAt(std::string& b, size_t at, uint64_t v, int n) {
    for (int i = n - 1; i >= 0; i--, v >>= 8) b[at + i] = char(v & 0xFF);
}
// Where the first top-level box of a type starts (32-bit sizes only, as in these small files).
static size_t TopBoxAt(const std::string& b, const char* type) {
    for (size_t p = 0; p + 8 <= b.size() && BeAt(b, p, 4) >= 8; p += size_t(BeAt(b, p, 4)))
        if (b.compare(p + 4, 4, type) == 0) return p;
    return std::string::npos;
}
// The moov's mvhd and each tkhd: version and duration.
struct MoovInfo { int mvhdVersion = -1; uint64_t mvhdDuration = 0; std::vector<std::pair<int, uint64_t>> tkhd; };
static MoovInfo ReadMoovInfo(const std::string& b) {
    MoovInfo r;
    size_t m = TopBoxAt(b, "moov");
    if (m == std::string::npos) return r;
    const size_t end = m + size_t(BeAt(b, m, 4));
    size_t p = b.find("mvhd", m);  // the type; the version follows it
    if (p < end) {
        r.mvhdVersion = b[p + 4];
        r.mvhdDuration = r.mvhdVersion == 1 ? BeAt(b, p + 28, 8) : BeAt(b, p + 20, 4);
    }
    for (p = b.find("tkhd", m); p < end; p = b.find("tkhd", p + 4))
        r.tkhd.push_back({ b[p + 4], b[p + 4] == 1 ? BeAt(b, p + 32, 8) : BeAt(b, p + 24, 4) });
    return r;
}
// ffprobe's stream durations in seconds by codec_type ("video", "audio"); empty without ffprobe on PATH.
static std::map<std::string, double> StreamDurations(const std::wstring& file) {
    std::map<std::string, double> r;
    wchar_t ffprobe[MAX_PATH];
    if (!SearchPathW(nullptr, L"ffprobe.exe", nullptr, MAX_PATH, ffprobe, nullptr)) return r;
    Child c;
    std::wstring err;
    if (!c.Start(ffprobe, { L"-v", L"error", L"-show_entries", L"stream=codec_type,duration", L"-of", L"csv=p=0", file },
                 false, &err))
        return r;
    c.Wait();
    std::string o = c.Output();
    for (size_t p = 0, e; p < o.size(); p = e + 1) {
        e = o.find('\n', p);
        if (e == std::string::npos) e = o.size();
        std::string line = o.substr(p, e - p);
        size_t comma = line.find(',');
        if (comma != std::string::npos) r[line.substr(0, comma)] = std::atof(line.c_str() + comma + 1);
    }
    return r;
}
// av2_mux's [ftyp][free][mdat][moov] rearranged as it wrote it before it streamed its samples: [ftyp][moov][mdat].
static std::string MoovFirst(const std::string& b) {
    const size_t mdat = TopBoxAt(b, "mdat"), moovAt = TopBoxAt(b, "moov"), ftyp = size_t(BeAt(b, 0, 4));
    CHECK(mdat == ftyp + 8 && moovAt != std::string::npos && moovAt > mdat);
    if (mdat != ftyp + 8 || moovAt == std::string::npos) return b;
    std::string moov = b.substr(moovAt);
    const size_t s = moov.find("stco");
    CHECK(s != std::string::npos);
    const int64_t shift = int64_t(ftyp + moov.size() + 8) - int64_t(mdat + 8);
    for (uint32_t i = 0, n = uint32_t(BeAt(moov, s + 8, 4)); i < n; i++)
        PutBeAt(moov, s + 12 + 4 * i, uint64_t(int64_t(BeAt(moov, s + 12 + 4 * i, 4)) + shift), 4);
    return b.substr(0, ftyp) + moov + b.substr(mdat, moovAt - mdat);
}

// AddAudioTrack on av2_mux's file as it is now (moov after mdat) and as it was (moov first), and with a movie time
// scale so fine (1e9) that the audio's duration needs 64 bits: tkhd and mvhd become version 1 (review F1). The
// video's bytes stay where they were in every case.
static void TestAddAudioLayouts() {
    if (!HaveTools("TestAddAudioLayouts")) return;
    std::wstring d = TempDir(L"音声 layouts"), m4a = d + L"\\a.m4a", err;
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 0, 0, 0, d + L"\\v.mp4");
    CHECK(Encode(&o, ToolSettings(), g_tools, Record));
    const std::string v = ReadFileBytes(d + L"\\v.mp4");
    {
        AacWriter w;  // 5 s
        CHECK(w.Open(m4a, 48000, 2, AacKind::LC, 192, &err));
        for (int i = 0; i < 50; i++) {
            auto s = Sine(48000, 2, 4800, i * 4800);
            CHECK(w.Write(s.data(), 4800, &err));
        }
        CHECK(w.Close(&err));
    }
    std::string fine = v;
    const size_t mvhd = fine.find("mvhd", TopBoxAt(fine, "moov"));
    CHECK(mvhd != std::string::npos && fine[mvhd + 4] == 0);  // version 0: the time scale is 12 bytes into the payload
    if (mvhd != std::string::npos) PutBeAt(fine, mvhd + 16, 1000000000, 4);
    struct Case { const wchar_t* name; std::string bytes; bool wide; };
    for (const Case& k : { Case{ L"\\now.mp4", v, false }, Case{ L"\\before.mp4", MoovFirst(v), false },
                           Case{ L"\\fine.mp4", fine, true } }) {
        const std::wstring f = d + k.name;
        WriteFileBytes(f, k.bytes);
        bool threw = false;
        try { AddAudioTrack(f, m4a); } catch (const std::exception& e) { threw = true; std::printf("AddAudioTrack: %s\n", e.what()); }
        CHECK(!threw);
        const std::string b = ReadFileBytes(f);
        std::string video = k.bytes;
        video.replace(TopBoxAt(video, "moov") + 4, 4, "free");
        CHECK(b.compare(0, video.size(), video) == 0);
        const MoovInfo mi = ReadMoovInfo(b);
        CHECK_EQ(mi.tkhd.size(), size_t(2));
        CHECK_EQ(mi.mvhdVersion, k.wide ? 1 : 0);
        if (mi.tkhd.size() == 2) {
            CHECK_EQ(mi.tkhd[0].first, 0);
            CHECK_EQ(mi.tkhd[1].first, k.wide ? 1 : 0);
            if (k.wide) {
                CHECK(std::abs(mi.tkhd[1].second / 1e9 - 5.0) < 0.1);
                CHECK_EQ(mi.mvhdDuration, mi.tkhd[1].second);
            }
        }
        auto dur = StreamDurations(f);
        if (dur.empty()) {
            std::printf("skip: ffprobe check of TestAddAudioLayouts (no ffprobe on PATH)\n");
        } else {
            CHECK(dur.count("video") && std::abs(dur["video"] - 10 / 30.0) < 0.01);
            CHECK(dur.count("audio") && std::abs(dur["audio"] - 5.0) < 0.1);
        }
    }
    RemoveTree(d);
}

// Review fix (Q1): the audio cannot go into the MP4 (here the MP4 is made read-only as soon as av2_mux has written it):
// the video-only MP4 stays, the audio is kept as <name>.audio.m4a, and a warning says where.
struct ReadOnlyAfterMux : FakeLog {
    std::wstring file;
    void Line(const std::wstring& l) override {
        if (l.find(L"Wrote ") != std::wstring::npos) SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY);
        FakeLog::Line(l);
    }
};
static void TestEncodeAudioFails() {
    if (!HaveTools("TestEncodeAudioFails")) return;
    std::wstring d = TempDir(L"音声 失敗"), out = d + L"\\動画 1.mp4", kept = d + L"\\動画 1.audio.m4a";
    OUTPUT_INFO o = FakeInfo(64, 64, 10, 30, 1, 48000, 2, 16000, out);
    ReadOnlyAfterMux log;
    log.file = out;
    CHECK(Encode(&o, ToolSettings(), g_tools, Record, &log));
    CHECK(log.Has(L"Wrote "));
    CHECK_EQ(g_reports.size(), size_t(1));
    CHECK(!g_reports.empty() && !g_reports[0].second && g_reports[0].first.find(kept) != std::wstring::npos);
    CHECK(log.LastStarts(L"完了"));
    CHECK(IsMp4(out));
    CHECK(IsMp4(kept));  // an m4a starts with ftyp too
    auto dur = StreamDurations(out);
    if (!dur.empty()) CHECK(dur.count("video") && !dur.count("audio"));
    CHECK(NoTempLeft(d));
    SetFileAttributesW(out.c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveTree(d);
}

// Review fix (F3): an output whose temporary files would pass MAX_PATH is refused before anything starts.
static void TestEncodePathTooLong() {
    if (!HaveTools("TestEncodePathTooLong")) return;
    std::wstring d = TempDir(L"long");
    std::wstring out = d + L"\\" + std::wstring(MAX_PATH - 40 - d.size(), L'x') + L"\\o.mp4";
    CHECK(out.size() < MAX_PATH);  // the output itself fits; .celv2-<32 hex>.ivf next to it does not
    OUTPUT_INFO o = FakeInfo(64, 64, 2, 30, 1, 0, 0, 0, out);
    CHECK(!Encode(&o, ToolSettings(), g_tools, Record));
    CHECK(ReportHas(L"長すぎ"));
    CHECK(!g_reports.empty() && g_reports[0].second);
    CHECK_EQ(g_fetched, 0);
    RemoveTree(d);
}

static void SetWriteTime(const std::wstring& path, const FILETIME& t) {
    HANDLE h = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && SetFileTime(h, nullptr, nullptr, &t));
    CloseHandle(h);
}

// Review fix (F4): only the plugin's own temporary names, older than this run, of runs not still going.
static void TestRemoveStaleTemps() {
    std::wstring d = TempDir(L"stale 一時");
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto hoursFromNow = [&](int64_t hours) {
        ULARGE_INTEGER x;
        x.LowPart = now.dwLowDateTime, x.HighPart = now.dwHighDateTime;
        x.QuadPart += uint64_t(hours * 36000000000LL);
        return FILETIME{ x.LowPart, x.HighPart };
    };
    const std::wstring g1 = L"0123456789abcdef0123456789abcdef", g2 = L"fedcba9876543210fedcba9876543210",
                       g3 = L"00112233445566778899aabbccddeeff";
    const V gone = { L".celv2-" + g1 + L".ivf", L".celv2-" + g1 + L".obu", L".celv2-" + g1 + L".m4a", L".celv2-" + g1 + L".stats" };
    const V kept = { L".celv2-" + g2 + L".ivf", L".celv2-" + g2 + L".m4a",  // g2's m4a is open: that run may be going
                     L".celv2-" + g3 + L".ivf", L".celv2-" + g3 + L".obu",  // g3's obu is newer than this run
                     L".celv2-ABCDEF0123456789ABCDEF0123456789.ivf", L".celv2-0123.ivf", L".celv2-" + g1 + L".mp4",
                     L".celv2-" + g1 + L".ivf.bak", L".celv2-" + g1 + L".statsx", L"x.celv2-" + g1 + L".ivf", L"celv2-" + g1 + L".ivf",
                     L".celv2-" + g1 + L"0.ivf" };
    for (const V* names : { &gone, &kept })
        for (const auto& n : *names) {
            WriteFileBytes(d + L"\\" + n, "x");
            SetWriteTime(d + L"\\" + n, hoursFromNow(-48));
        }
    SetWriteTime(d + L"\\.celv2-" + g3 + L".obu", hoursFromNow(1));
    const std::wstring dir = d + L"\\.celv2-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.ivf";  // a folder with the name: not a file
    CreateDirectoryW(dir.c_str(), nullptr);
    SetWriteTime(dir, hoursFromNow(-48));
    HANDLE open = CreateFileW((d + L"\\" + kept[1]).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    CHECK(open != INVALID_HANDLE_VALUE);
    RemoveStaleTemps(d, now);
    CloseHandle(open);
    for (const auto& n : gone) CHECK(!Exists(d + L"\\" + n));
    for (const auto& n : kept)
        if (!Exists(d + L"\\" + n)) CheckFail(__FILE__, __LINE__, "removed " + CheckShow(n));
    CHECK(Exists(dir));
    RemoveTree(d);
}

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdin), _O_BINARY);
    {
        wchar_t self[MAX_PATH];
        std::wstring me(self, GetModuleFileNameW(nullptr, self, MAX_PATH));
        if (me.size() >= 13 && _wcsicmp(me.c_str() + me.size() - 13, L"\\celv2enc.exe") == 0) return StubMain(argc, argv);
    }
    if (argc > 2 && std::wstring(argv[1]).rfind(L"--child-echo", 0) == 0) return ChildMode(argc, argv);
    if (argc > 1 && std::wstring(argv[1]) == L"--show-dialog") {  // a manual check, not a test
        Settings s = LoadSettings(DefaultIniPath());
        bool ok = ShowConfigDialog(nullptr, GetModuleHandleW(nullptr), &s);
        if (ok) SaveSettings(s, DefaultIniPath());
        std::printf("%s\n", ok ? "OK" : "cancel");
        return 0;
    }
    if (argc > 1 && std::wstring(argv[1]) == L"--show-advanced") {  // a manual check: tab argv[2], some values set
        std::map<std::wstring, std::wstring> v = { { L"bframes", L"3" }, { L"cdef", L"0" }, { L"workers", L"auto" } };
        bool ok = ShowAdvancedDialog(nullptr, GetModuleHandleW(nullptr), &v, argc > 2 ? _wtoi(argv[2]) : 0);
        std::printf("%s\n", ok ? "OK" : "cancel");
        for (auto& kv : v) std::printf("%s=%s\n", CheckShow(kv.first).c_str(), CheckShow(kv.second).c_str());
        return 0;
    }
    if (argc > 1 && std::wstring(argv[1]) == L"--show-log") {  // a manual check: the window for a few seconds
        LogWindow& w = LogWindow::Get();
        w.Open();
        w.Line(L"CelV2 (AV2): D:\\動画\\出力 1.mp4（1920×1080、300 フレーム）");
        w.Line(L"> \"C:\\CelV2\\celv2enc.exe\" -i - -o \"D:\\動画\\.celv2-0123.ivf\" --colour 709 --range limited --progress");
        w.Line(L"celv2: NVIDIA GeForce RTX 5090 (CUDA)\n二行目");
        for (int i = 1; i <= 30; i++) {
            w.Status(L"符号化 " + std::to_wstring(i) + L" / 300 フレーム（経過 0:0" + std::to_wstring(i / 10) + L"）");
            Sleep(50);
        }
        std::printf("%p\n", static_cast<void*>(w.Window()));
        std::fflush(stdout);
        Sleep(argc > 2 ? _wtoi(argv[2]) * 1000 : 5000);
        return w.Window() ? 0 : 1;
    }
    if (argc > 1) g_repo = argv[1];
    if (argc > 2) g_tools = argv[2];
    TestY4mHeader();
    TestPa64White();
    TestPa64Black();
    TestPa64Transparent();
    TestPa64Red();
    TestPa64ChromaAverage();
    TestEncoderArgsPresets();
    TestEncoderArgsDeviceTune();
    TestEncoderArgsMaxEffort();
    TestEncoderArgsAdvanced();
    TestEncoderArgsProfile();
    TestEncoderArgsPasses();
    TestSizeHelpers();
    TestAdvancedCheck();
    TestSplitArgs();
    TestConfigText();
    TestParseDeviceList();
    TestIniRoundTrip();
    TestOptionNamesExist();
    TestFindTools();
    TestIvfToObu();
    TestIvfToObuBad();
    TestMuxArgs();
    TestAddAudioBad();
    TestQuoteArg();
    TestLineSplitter();
    TestLogWindowKeepsProfile();
    TestElapsedText();
    TestProgressText();
    TestChildOnOutput();
    TestChildPipe();
    TestChildEarlyExit();
    TestChildTiming();
    TestChildMissingExe();
    TestChildTailUtf8();
    TestAacSupported();
    TestAacWrite();
    TestAacHe();
    TestAacChoices();
    TestEncodeOddSize();
    TestEncodeMissingTools();
    TestEncodeVideoOnly();
    TestEncodeAdvanced();
    TestEncodeTwiceSamePath();
    TestEncodeAudio48k();
    TestEncodeHeAacV2();
    TestEncodeAudio32k();
    TestEncodeAbort();
    TestEncodeBadExtra();
    TestEncodeAbortWhileFlushing();
    TestEncodeThrows();
    TestEncodeTargetSize();
    TestEncodeTargetShrinks();
    TestEncodeTargetTooSmall();
    TestEncodeTargetStub();
    TestEncodeTargetAbort();
    TestAddAudioLayouts();
    TestEncodeAudioFails();
    TestEncodePathTooLong();
    TestRemoveStaleTemps();
    std::printf("%d failures\n", CheckFailures());
    return CheckFailures();
}
