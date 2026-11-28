#include "settings.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace celv2 {

namespace {
const wchar_t* const kQualityKeys[] = { L"high", L"standard", L"small" };
const wchar_t* const kQualityNames[] = { L"高画質", L"標準", L"小容量" };
const wchar_t* const kTuneKeys[] = { L"none", L"animation", L"film", L"still" };
const wchar_t* const kTuneNames[] = { L"なし", L"アニメ", L"実写", L"静止画多め" };
const wchar_t* const kSpeedKeys[] = { L"fast", L"standard", L"max" };  // Speed's order; fast / max = the --preset value
const wchar_t* const kAacKeys[] ={ L"aac", L"he-aac", L"he-aacv2" };  // AacKind's order

bool Blank(const std::wstring& s) { return s.find_first_not_of(L" \t\r\n") == std::wstring::npos; }

std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

std::wstring Read(const std::wstring& ini, const wchar_t* key) {
    std::wstring buf(32768, L'\0');
    DWORD n = GetPrivateProfileStringW(L"celv2", key, L"", &buf[0], DWORD(buf.size()), ini.c_str());
    buf.resize(n);
    return buf;
}

template <size_t N> int IndexOf(const wchar_t* const (&keys)[N], const std::wstring& v, int def) {
    for (size_t i = 0; i < N; i++)
        if (v == keys[i]) return int(i);
    return def;
}
}  // namespace

const std::vector<const wchar_t*>& AdvancedTabs() {
    static const std::vector<const wchar_t*> tabs = { L"画質", L"フレーム構成", L"フィルター", L"速度・処理" };
    return tabs;
}

// The CelV2 GUI's 詳細設定 rows, names and tabs (gui/CelV2.Ui/AdvancedDialog.cs), less those that do not apply here
// (圧縮済みの動画 and its 上限: AviUtl2 sends uncompressed frames; 出力形式: MP4 only; 判定の場所 and the audio ones
// are in the settings dialog). Defaults from the usage at the top of src/main.cpp.
const std::vector<AdvancedOption>& AdvancedOptions() {
    using K = OptKind;
    static const std::vector<AdvancedOption> options = {
        { L"qindex", L"qindex（1〜255、小さいほど高画質）", 0, K::Int, 1, 255, L"画質の設定のまま", nullptr },
        { L"keyint", L"キーフレーム間隔（枚）", 1, K::Int, 0, 1e6, L"画質の設定のまま", nullptr },
        { L"scenecut", L"場面の切り替わり", 1, K::OnOff, 0, 0, L"オン", nullptr },
        { L"bframes", L"B フレーム数", 1, K::Int, 0, 15, L"画質に応じて 7 か 3", nullptr },
        { L"refs", L"参照フレーム数", 1, K::Int, 1, 7, L"画質の設定のまま（7）", nullptr },
        { L"bq", L"B フレームの qindex 差", 1, K::Int, -255, 255, L"16", nullptr },
        { L"aq", L"隠し参照フレームの qindex 差", 1, K::Int, -255, 255, L"-16", nullptr },
        { L"kq", L"キーフレームの qindex 差", 1, K::Int, -255, 255, L"0", nullptr },
        { L"deblock-delta", L"デブロック強度", 2, K::Int, -16, 15, L"2", nullptr },
        { L"cdef", L"CDEF", 2, K::OnOff, 0, 0, L"オン", nullptr },
        { L"grain", L"フィルムグレイン（0 = オフ）", 2, K::Int, 0, 50, L"自動（実写は 25）", nullptr },
        { L"tile-columns", L"タイル（横）", 3, K::Choice, 0, 0, L"自動", L"0=1|1=2|2=4" },
        { L"tile-rows", L"タイル（縦）", 3, K::Choice, 0, 0, L"自動", L"0=1|1=2|2=4" },
        { L"threads", L"スレッド数", 3, K::Int, 0, 256, L"0（自動）", nullptr },
        { L"parallel-b", L"B フレームの並列処理", 3, K::Choice, 0, 0, L"自動", L"1=する|0=しない" },
        { L"workers", L"場面ごとの並列", 3, K::Choice, 0, 0, L"自動", L"1=1|2=2|4=4" },
        { L"priority", L"CPU の優先度", 3, K::Choice, 0, 0, L"ほかのソフトを優先", L"normal=通常" },
        { L"profile", L"処理時間を測定する", 3, K::Check, 0, 0, L"オフ",
          L"1=オン = 終わりに処理時間の内訳を情報ウインドウに出す。約 2 割遅くなる。出力は同じ" },
    };
    return options;
}

std::vector<std::pair<std::wstring, std::wstring>> ChoiceItems(const AdvancedOption& o) {
    std::vector<std::pair<std::wstring, std::wstring>> r;
    switch (o.kind) {
        case OptKind::Switch: r = { { L"1", L"出す" } }; break;
        case OptKind::OnOff: r = { { L"1", L"オン" }, { L"0", L"オフ" } }; break;
        case OptKind::Choice:
        case OptKind::Check: {
            std::wstring c = o.choices;
            for (size_t pos = 0; pos <= c.size();) {
                size_t bar = c.find(L'|', pos);
                if (bar == std::wstring::npos) bar = c.size();
                std::wstring item = c.substr(pos, bar - pos);
                size_t eq = item.find(L'=');
                r.push_back({ item.substr(0, eq), item.substr(eq + 1) });
                pos = bar + 1;
            }
            break;
        }
        default: break;
    }
    return r;
}

std::wstring CheckAdvanced(const AdvancedOption& o, const std::wstring& value) {
    std::wstring v = Trim(value);
    if (v.empty()) return L"";
    switch (o.kind) {
        case OptKind::Switch:
        case OptKind::OnOff:
        case OptKind::Choice:
        case OptKind::Check:
            for (auto& c : ChoiceItems(o))
                if (c.first == v) return L"";
            return L"選べない値です: " + v;
        default: break;
    }
    if (o.kind == OptKind::IntOrAuto && v == L"auto") return L"";
    wchar_t* end = nullptr;
    double d = o.kind == OptKind::Real ? wcstod(v.c_str(), &end) : double(wcstol(v.c_str(), &end, 10));
    wchar_t range[64];
    swprintf_s(range, o.kind == OptKind::Real ? L"%g〜%g" : L"%.0f〜%.0f", o.lo, o.hi);
    if (end == v.c_str() || *end || d < o.lo || d > o.hi)
        return std::wstring(o.kind == OptKind::Real ? L"数" : L"整数") + L"（" + range + L"）" +
               (o.kind == OptKind::IntOrAuto ? L"か auto" : L"") + L"を入れてください: " + v;
    return L"";
}

// 処理時間を測定する's --profile level (celv2enc: 1 CPU time by stage, 2 and the GPU's by kernel, 3 and the RD pass's parts).
constexpr int kProfileLevel = 2;

std::vector<std::wstring> EncoderArgs(const Settings& s, const std::wstring& ivf, const PassArgs& pass) {
    std::vector<std::wstring> a = { L"-i", L"-", L"-o", ivf, L"--colour", L"709", L"--range", L"limited", L"--progress" };
    // The GUI's built-in presets (gui/CelV2.Settings/PresetStore.cs).
    switch (s.quality) {
        case Quality::High: a.insert(a.end(), { L"--qindex", L"60", L"--keyint", L"240", L"--refs", L"7" }); break;
        case Quality::Standard: a.insert(a.end(), { L"--qindex", L"170", L"--refs", L"7" }); break;
        case Quality::Small: a.insert(a.end(), { L"--qindex", L"200", L"--refs", L"7" }); break;
    }
    if (!s.device.empty()) a.insert(a.end(), { L"--device", s.device });
    if (s.tune != Tune::None) a.insert(a.end(), { L"--tune", kTuneKeys[int(s.tune)] });
    if (s.speed != Speed::Standard) a.insert(a.end(), { L"--preset", kSpeedKeys[int(s.speed)] });
    // The GUI's defaults where they differ from celv2enc's: scene chunks from the memory and cores, below-normal priority.
    auto unset = [&](const wchar_t* name) { auto it = s.advanced.find(name); return it == s.advanced.end() || Blank(it->second); };
    if (unset(L"workers")) a.insert(a.end(), { L"--workers", L"auto" });
    if (unset(L"priority")) a.insert(a.end(), { L"--priority", L"below" });
    for (const auto& o : AdvancedOptions()) {
        auto it = s.advanced.find(o.name);
        if (it == s.advanced.end() || Blank(it->second) || (o.kind == OptKind::Check && Trim(it->second) != L"1")) continue;
        a.push_back(std::wstring(L"--") + o.name);
        if (o.kind == OptKind::Check) a.push_back(std::to_wstring(kProfileLevel));  // the one check box: --profile
        else if (o.kind != OptKind::Switch) a.push_back(Trim(it->second));
    }
    for (auto& e : SplitArgs(s.extra)) a.push_back(e);
    if (pass.pass) a.insert(a.end(), { L"--pass", std::to_wstring(pass.pass), L"--stats", pass.stats });
    if (pass.pass == 2) a.insert(a.end(), { L"--target-size", std::to_wstring(pass.targetBytes) });
    return a;
}

long long TargetBytes(const Settings& s) { return s.targetSizeMB > 0 ? (long long)std::floor(s.targetSizeMB * 1e6) : 0; }

int AudioKbpsForSize(long long targetBytes, double seconds, AacKind kind, int kbps) {
    if (seconds <= 0) return 0;
    const double cap = targetBytes / seconds / 1000;  // bytes / 8 x 8 bits
    int best = 0, lowest = 0;
    for (const AacChoice& c : AacChoices()) {
        if (c.kind != kind) continue;
        if (!lowest || c.kbps < lowest) lowest = c.kbps;
        if (c.kbps <= cap && c.kbps > best) best = c.kbps;
    }
    const int r = best ? best : lowest;
    return r < kbps ? r : 0;
}

// The GUI's 1024 + 5 a frame is for its own MP4 (av2_mux + MP4Box). The plugin's: av2_mux's file, then AddAudioTrack
// appends a new mdat and a new moov and turns the old moov into a free box, so the video's sample tables are there
// twice, and the audio's stco becomes co64. Against the IVF (32 + 12 a frame of headers) and the m4a (its own ftyp,
// moov, ftyp, uuid, udta and mdat header, the audio's tables once) the video tables twice (about 4.3 bytes a frame each)
// stay under the IVF's 12 a frame unless keyframes come about every other frame. Measured 2026-11-14 (host.exe's
// 1080p clip, AAC 192 / 96 kbps), MP4 - IVF - m4a: +836 bytes at 60 frames, -2300 at 900, -2300 at 900 with
// サイズ指定 0.5 MB (about 1060 - 3.7 a frame). Here the fixed part about 1.5 times and 1 a frame against the slope.
long long ContainerBytes(long long frames) { return 1800 + frames; }

// celv2enc's src/core/size_control.cpp: pass-1 payload x 2^(-(255 - pass-1 qindex) / 24), plus 32 + 12 a frame of IVF
// headers. "celv2-stats <version> <width> <height> <qindex> <frames>" and then the bytes of each frame.
long long CoarsestBytes(const std::string& stats) {
    std::vector<std::string> t;
    for (size_t p = 0; p < stats.size();) {
        size_t e = stats.find_first_of(" \r\n", p);
        if (e == std::string::npos) e = stats.size();
        if (e > p) t.push_back(stats.substr(p, e - p));
        p = e + 1;
    }
    auto num = [](const std::string& x, long long* v) {
        if (x.empty() || x.size() > 18 || x.find_first_not_of("0123456789") != std::string::npos) return false;
        *v = std::stoll(x);
        return true;
    };
    long long q, n;
    if (t.size() < 6 || t[0] != "celv2-stats" || !num(t[4], &q) || !num(t[5], &n) || (long long)t.size() < 6 + n) return -1;
    double sum = 0;
    for (long long i = 0; i < n; i++) {
        long long b;
        if (!num(t[size_t(6 + i)], &b)) return -1;
        sum += double(b);
    }
    return 32 + 12 * n + std::llround(sum * std::pow(2.0, -(255 - double(q)) / 24.0));
}

long long RetryBudget(long long budget, long long over) { return budget - std::max(over + budget / 100, budget * 3 / 100); }

std::vector<std::wstring> SplitArgs(const std::wstring& text) {
    std::vector<std::wstring> r;
    if (Blank(text)) return r;
    int n = 0;
    // The first argv entry follows program-name rules, so a dummy one goes first.
    LPWSTR* v = CommandLineToArgvW((L"x " + text).c_str(), &n);
    if (!v) return r;
    for (int i = 1; i < n; i++) r.push_back(v[i]);
    LocalFree(v);
    return r;
}

std::wstring ConfigText(const Settings& s) {
    std::wstring t = std::wstring(kQualityNames[int(s.quality)]) + L" / " + (s.device.empty() ? L"自動" : s.device) +
                     L" / " + kTuneNames[int(s.tune)];
    if (s.speed == Speed::Fast) t += L" / 速い";
    if (s.speed == Speed::Max) t += L" / とても遅い";
    if (s.targetSizeMB > 0) t += L" / サイズ " + MbText(s.targetSizeMB) + L" MB";
    if (s.aacKind != AacKind::LC || s.audioKbps != 192) t += L" / 音声 " + AacChoiceName(s.aacKind, s.audioKbps);
    for (auto& kv : s.advanced)
        if (!Blank(kv.second)) { t += L" +詳細"; break; }
    if (!Blank(s.extra)) t += L" +追加";
    return t;
}

double ParseTargetSizeMB(const std::wstring& text) {
    std::wstring v = Trim(text);
    if (v.empty()) return 0;
    wchar_t* end = nullptr;
    double d = wcstod(v.c_str(), &end);
    if (end == v.c_str() || *end || !(d >= 0 && d <= 100000)) return -1;
    const double r = std::round(d * 10) / 10;
    return d > 0 && r == 0 ? -1 : r;  // under 0.05 would turn it off unasked
}

std::wstring MbText(double mb) {
    wchar_t b[32];
    swprintf_s(b, L"%.1f", mb);
    std::wstring r = b;
    if (r.size() > 2 && r.compare(r.size() - 2, 2, L".0") == 0) r.resize(r.size() - 2);
    return r;
}

std::vector<Device> ParseDeviceList(const std::string& out) {
    std::vector<Device> r;
    size_t pos = 0;
    while (pos < out.size()) {
        size_t end = out.find('\n', pos);
        if (end == std::string::npos) end = out.size();
        std::string line = out.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 == line.size()) continue;
        auto wide = [](const std::string& s) {
            std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], int(w.size()));
            return w;
        };
        r.push_back({ wide(line.substr(0, tab)), wide(line.substr(tab + 1)) });
    }
    return r;
}

Settings LoadSettings(const std::wstring& ini) {
    Settings s;
    s.quality = Quality(IndexOf(kQualityKeys, Read(ini, L"Quality"), int(Quality::Standard)));
    s.device = Read(ini, L"Device");
    s.tune = Tune(IndexOf(kTuneKeys, Read(ini, L"Tune"), int(Tune::None)));
    s.extra = Read(ini, L"Extra");
    s.showLog = Read(ini, L"ShowLog") != L"0";
    // An ini from before 速い has only MaxEffort: 1 = とても遅い, else 標準.
    s.speed = Speed(IndexOf(kSpeedKeys, Read(ini, L"Speed"), int(Read(ini, L"MaxEffort") == L"1" ? Speed::Max : Speed::Standard)));
    AacKind kind = AacKind(IndexOf(kAacKeys, Read(ini, L"AudioCodec"), 0));
    int kbps = _wtoi(Read(ini, L"AudioKbps").c_str());
    if (AacChoiceValid(kind, kbps)) s.aacKind = kind, s.audioKbps = kbps;
    s.targetSizeMB = ParseTargetSizeMB(Read(ini, L"TargetSizeMB"));
    if (s.targetSizeMB < 0) s.targetSizeMB = 0;
    for (const auto& o : AdvancedOptions()) {
        std::wstring v = Read(ini, (std::wstring(L"opt-") + o.name).c_str());
        if (!v.empty()) s.advanced[o.name] = v;
    }
    return s;
}

bool SaveSettings(const Settings& s, const std::wstring& ini) {
    std::wstring dir = ini.substr(0, ini.find_last_of(L'\\'));
    int e = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (e != ERROR_SUCCESS && e != ERROR_ALREADY_EXISTS) return false;
    // WritePrivateProfileStringW writes UTF-16 only into a file that starts with its BOM.
    FILE* f = _wfopen(ini.c_str(), L"wb");
    if (!f) return false;
    fwrite("\xFF\xFE", 1, 2, f);
    fclose(f);
    // Quoted, as GetPrivateProfileStringW strips one pair of outer quotes (and the spaces outside them).
    auto put = [&](const wchar_t* key, const std::wstring& v) {
        return WritePrivateProfileStringW(L"celv2", key, (L"\"" + v + L"\"").c_str(), ini.c_str()) != 0;
    };
    for (const auto& kv : s.advanced)
        if (!Blank(kv.second) && !put((L"opt-" + kv.first).c_str(), kv.second)) return false;
    return put(L"Quality", kQualityKeys[int(s.quality)]) && put(L"Device", s.device) &&
           put(L"Tune", kTuneKeys[int(s.tune)]) && put(L"Extra", s.extra) && put(L"ShowLog", s.showLog ? L"1" : L"0") &&
           put(L"Speed", kSpeedKeys[int(s.speed)]) && put(L"MaxEffort", s.speed == Speed::Max ? L"1" : L"0") &&put(L"AudioCodec", kAacKeys[int(s.aacKind)]) &&
           put(L"AudioKbps", std::to_wstring(s.audioKbps)) && put(L"TargetSizeMB", MbText(s.targetSizeMB));
}

std::wstring DefaultIniPath() {
#ifdef CELV2_TEST_INI  // test builds only (tests.exe, celv2_test.auo2 for host.exe), never the shipped celv2.auo2
    wchar_t env[MAX_PATH];  // a test host's own settings, so it never reads or writes the user's
    DWORD n = GetEnvironmentVariableW(L"CELV2_AVIUTL2_INI", env, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return env;
#endif
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r + L"\\celv2-aviutl2\\settings.ini";
}

}  // namespace celv2
