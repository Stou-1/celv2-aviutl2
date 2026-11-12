#include "settings.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cstdio>

namespace celv2 {

namespace {
const wchar_t* const kQualityKeys[] = { L"high", L"standard", L"small" };
const wchar_t* const kQualityNames[] = { L"高画質", L"標準", L"小容量" };
const wchar_t* const kTuneKeys[] = { L"none", L"animation", L"film", L"still" };
const wchar_t* const kTuneNames[] = { L"なし", L"アニメ", L"実写", L"静止画多め" };
const wchar_t* const kAacKeys[] = { L"aac", L"he-aac", L"he-aacv2" };  // AacKind's order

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
    static const std::vector<const wchar_t*> tabs = { L"画質", L"フレーム構成", L"qindex の差", L"フィルター",
                                                      L"予測・符号化", L"速度・処理" };
    return tabs;
}

// Labels and defaults from the usage at the top of src/main.cpp.
const std::vector<AdvancedOption>& AdvancedOptions() {
    using K = OptKind;
    static const std::vector<AdvancedOption> options = {
        { L"qindex", L"qindex（小さいほど高画質）", 0, K::Int, 0, 255, L"画質の設定のまま", nullptr },
        { L"bit-depth", L"符号化のビット深度", 0, K::Choice, 0, 0, L"10 ビット", L"10=10 ビット|8=8 ビット" },
        { L"keyint", L"キーフレームの最大間隔（0 = 制限なし）", 1, K::Int, 0, 1e6, L"画質の設定のまま", nullptr },
        { L"scenecut", L"場面の切り替わりをキーフレームに", 1, K::OnOff, 0, 0, L"オン", nullptr },
        { L"refs", L"参照フレーム数", 1, K::Int, 1, 7, L"画質の設定のまま（7）", nullptr },
        { L"bframes", L"B フレーム数（0〜15）", 1, K::Int, 0, 15, L"画質に応じて 7 か 3", nullptr },
        { L"pyramid", L"B フレームの階層", 1, K::OnOff, 0, 0, L"オン", nullptr },
        { L"gop-still", L"16 フレームのミニ GOP にする静止の割合", 1, K::Real, 0, 1, L"0（いつも 16）", nullptr },
        { L"gop-trial", L"ミニ GOP を 2 通り試す", 1, K::OnOff, 0, 0, L"オフ（最高画質でオン）", nullptr },
        { L"parallel-b", L"B フレームの同時符号化", 1, K::Choice, 0, 0, L"自動", L"auto=自動|1=オン|0=オフ" },
        { L"kq", L"キーフレーム", 2, K::Int, -255, 255, L"0", nullptr },
        { L"bq", L"B フレーム", 2, K::Int, -255, 255, L"16", nullptr },
        { L"aq", L"隠しフレーム（アンカー）", 2, K::Int, -255, 255, L"-16", nullptr },
        { L"mq", L"階層の真ん中のフレーム", 2, K::Int, -255, 255, L"0", nullptr },
        { L"level-step", L"階層 1 段ごとの差", 2, K::Int, 0, 255, L"8", nullptr },
        { L"level-step-16", L"同（16 フレームのミニ GOP）", 2, K::Int, 0, 255, L"階層 1 段ごとの差と同じ", nullptr },
        { L"key-boost", L"静止の多いキーフレームを良くする最大量", 2, K::Int, 0, 255, L"48", nullptr },
        { L"anchor-boost", L"静止の多いアンカーを良くする最大量", 2, K::Int, 0, 255, L"24", nullptr },
        { L"deltaq", L"ブロックごとの qindex（時間方向の依存から）", 2, K::OnOff, 0, 0, L"オフ", nullptr },
        { L"tplq", L"依存モデルで qindex を決めるフレーム", 2, K::Choice, 0, 0, L"使わない",
          L"0=使わない|1=キーフレーム|2=キーフレームとアンカー" },
        { L"deblock-delta", L"デブロックの強さ", 3, K::Int, -16, 15, L"2", nullptr },
        { L"deblock-search", L"デブロックの強さをフレームごとに探す", 3, K::OnOff, 0, 0, L"オフ（最高画質でオン）", nullptr },
        { L"cdef", L"CDEF", 3, K::OnOff, 0, 0, L"オン", nullptr },
        { L"ccso", L"CCSO（色差のオフセット）", 3, K::OnOff, 0, 0, L"オン", nullptr },
        { L"rd-pass", L"分割とモードを CPU で選び直す", 4, K::OnOff, 0, 0, L"オン", nullptr },
        { L"tcq", L"輝度の trellis 量子化", 4, K::OnOff, 0, 0, L"オン", nullptr },
        { L"mrls", L"遠い参照ラインからのイントラ予測", 4, K::OnOff, 0, 0, L"オン", nullptr },
        { L"amvd", L"動きベクトル差分の短い表し方（AMVD）", 4, K::OnOff, 0, 0, L"オン", nullptr },
        { L"flexmv", L"動きベクトルの精度の切り替え", 4, K::OnOff, 0, 0, L"オン", nullptr },
        { L"tmv", L"時間方向の動きベクトル候補", 4, K::OnOff, 0, 0, L"オフ", nullptr },
        { L"threads", L"タイルの CPU スレッド数", 5, K::Int, 0, 1024, L"0（タイルごとに 1）", nullptr },
        { L"tile-columns", L"タイルの列（2 の何乗か）", 5, K::Int, 0, 4, L"大きさから自動", nullptr },
        { L"tile-rows", L"タイルの行（2 の何乗か）", 5, K::Int, 0, 4, L"大きさから自動", nullptr },
        { L"workers", L"同時に符号化する塊の数（auto も可）", 5, K::IntOrAuto, 1, 16, L"1", nullptr },
        { L"chunk-memory", L"塊の先読みに使うメモリ（MB）", 5, K::Int, 64, 1e7, L"4096", nullptr },
        { L"memory-limit", L"メモリの上限（MB、auto も可）", 5, K::IntOrAuto, 1, 1e7, L"搭載量の 80%", nullptr },
        { L"psnr", L"最後に PSNR を表示", 5, K::Switch, 0, 0, L"出さない", nullptr },
    };
    return options;
}

std::vector<std::pair<std::wstring, std::wstring>> ChoiceItems(const AdvancedOption& o) {
    std::vector<std::pair<std::wstring, std::wstring>> r;
    switch (o.kind) {
        case OptKind::Switch: r = { { L"1", L"出す" } }; break;
        case OptKind::OnOff: r = { { L"1", L"オン" }, { L"0", L"オフ" } }; break;
        case OptKind::Choice: {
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

std::vector<std::wstring> EncoderArgs(const Settings& s, const std::wstring& ivf) {
    std::vector<std::wstring> a = { L"-i", L"-", L"-o", ivf, L"--colour", L"709", L"--range", L"limited", L"--progress" };
    // The GUI's built-in presets (gui/CelV2.Settings/PresetStore.cs).
    switch (s.quality) {
        case Quality::High: a.insert(a.end(), { L"--qindex", L"60", L"--keyint", L"240", L"--refs", L"7" }); break;
        case Quality::Standard: a.insert(a.end(), { L"--qindex", L"170", L"--refs", L"7" }); break;
        case Quality::Small: a.insert(a.end(), { L"--qindex", L"200", L"--refs", L"7" }); break;
    }
    if (!s.device.empty()) a.insert(a.end(), { L"--device", s.device });
    if (s.tune != Tune::None) a.insert(a.end(), { L"--tune", kTuneKeys[int(s.tune)] });
    if (s.maxEffort) a.insert(a.end(), { L"--preset", L"max" });
    for (const auto& o : AdvancedOptions()) {
        auto it = s.advanced.find(o.name);
        if (it == s.advanced.end() || Blank(it->second)) continue;
        a.push_back(std::wstring(L"--") + o.name);
        if (o.kind != OptKind::Switch) a.push_back(Trim(it->second));
    }
    for (auto& e : SplitArgs(s.extra)) a.push_back(e);
    return a;
}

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
    if (s.maxEffort) t += L" / 最高画質";
    if (s.aacKind != AacKind::LC || s.audioKbps != 192) t += L" / 音声 " + AacChoiceName(s.aacKind, s.audioKbps);
    for (auto& kv : s.advanced)
        if (!Blank(kv.second)) { t += L" +詳細"; break; }
    if (!Blank(s.extra)) t += L" +追加";
    return t;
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
    s.folder = Read(ini, L"Folder");
    s.quality = Quality(IndexOf(kQualityKeys, Read(ini, L"Quality"), int(Quality::Standard)));
    s.device = Read(ini, L"Device");
    s.tune = Tune(IndexOf(kTuneKeys, Read(ini, L"Tune"), int(Tune::None)));
    s.extra = Read(ini, L"Extra");
    s.showLog = Read(ini, L"ShowLog") != L"0";
    s.maxEffort = Read(ini, L"MaxEffort") == L"1";
    AacKind kind = AacKind(IndexOf(kAacKeys, Read(ini, L"AudioCodec"), 0));
    int kbps = _wtoi(Read(ini, L"AudioKbps").c_str());
    if (AacChoiceValid(kind, kbps)) s.aacKind = kind, s.audioKbps = kbps;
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
    return put(L"Folder", s.folder) && put(L"Quality", kQualityKeys[int(s.quality)]) && put(L"Device", s.device) &&
           put(L"Tune", kTuneKeys[int(s.tune)]) && put(L"Extra", s.extra) && put(L"ShowLog", s.showLog ? L"1" : L"0") &&
           put(L"MaxEffort", s.maxEffort ? L"1" : L"0") && put(L"AudioCodec", kAacKeys[int(s.aacKind)]) &&
           put(L"AudioKbps", std::to_wstring(s.audioKbps));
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
