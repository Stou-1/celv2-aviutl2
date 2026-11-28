#pragma once
// The plugin's settings: a few presets plus extra celv2enc options passed through as is, one ini per PC.
#include <map>
#include <string>
#include <vector>

#include "aac.h"

namespace celv2 {

enum class Quality { High, Standard, Small };
enum class Tune { None, Animation, Film, Still };
enum class Speed { Fast, Standard, Max };  // the 速度 list's order

struct Settings {
    Quality quality = Quality::Standard;
    std::wstring device;  // --device value; empty = auto
    Tune tune = Tune::None;
    // The GUI's 速度: 速い = --preset fast, とても遅い（小さく） = --preset max (speed ignored for size); qindex kept by both.
    Speed speed = Speed::Standard;
    std::wstring extra;   // extra celv2enc options, appended last so that they win over the presets
    bool showLog = true;  // the information window while an output runs
    AacKind aacKind = AacKind::LC;  // with audioKbps, one of AacChoices() (aac.h)
    int audioKbps = 192;
    // サイズ指定: the whole MP4 at most this (1 MB = 1,000,000 bytes), in 2 passes; 0 = off (gui EncodeSettings.TargetSizeMB).
    double targetSizeMB = 0;
    // 詳細設定: AdvancedOptions() name (no "--") -> value; missing or "" = celv2enc's default (not passed).
    std::map<std::wstring, std::wstring> advanced;
};

// The celv2enc options of the 詳細設定 dialog: the CelV2 GUI's 詳細設定 rows that apply to the plugin, with the GUI's
// names and tabs (gui/CelV2.Ui/AdvancedDialog.cs). Every other celv2enc option goes in the extra options.
enum class OptKind {
    Switch,     // "1" passes the bare option (--psnr)
    OnOff,      // "1" / "0"
    Choice,     // one of choices' values
    Int,        // lo..hi
    Real,       // lo..hi
    IntOrAuto,  // "auto" or lo..hi
    Check,      // a check box: "1" = on (choices' one item, "1=its text"); passes the option with EncoderArgs' value
};
struct AdvancedOption {
    const wchar_t* name;     // the option without "--"
    const wchar_t* label;    // in the dialog
    int tab;                 // index into AdvancedTabs()
    OptKind kind;
    double lo, hi;
    const wchar_t* def;      // celv2enc's default, as the dialog shows it
    const wchar_t* choices;  // Choice: "value=名前|value=名前"
};
const std::vector<AdvancedOption>& AdvancedOptions();  // in the dialog's order, which is also the order passed
const std::vector<const wchar_t*>& AdvancedTabs();
std::wstring CheckAdvanced(const AdvancedOption& o, const std::wstring& value);  // "" when fine, else why not
std::vector<std::pair<std::wstring, std::wstring>> ChoiceItems(const AdvancedOption& o);  // (value, 名前)

// サイズ指定's celv2enc runs (gui/CelV2.Settings/CommandBuilder.cs PassArgs): pass 0 = one pass, 1 = --pass 1 --stats,
// 2 = --pass 2 --stats --target-size.
struct PassArgs {
    int pass = 0;
    std::wstring stats;
    long long targetBytes = 0;
};

// celv2enc reading y4m on stdin and writing ivf. celv2enc takes the last value of a repeated option. The pass options
// come last, after the extra options, so that those cannot undo the size.
std::vector<std::wstring> EncoderArgs(const Settings& s, const std::wstring& ivf, const PassArgs& pass = {});

// サイズ指定 as the CelV2 GUI does it (gui/CelV2.Settings/CommandBuilder.cs), for the plugin's AAC and MP4.
long long TargetBytes(const Settings& s);  // floor(targetSizeMB x 1e6); 0 = off
// The audio bitrate that keeps it to 1/8 of targetBytes over seconds; 0 when kbps (the setting) is already within it.
// Windows' encoder takes only AacChoices(): the highest of the same kind within 1/8, else that kind's lowest (the
// GUI's floor is AAC 32 / HE-AACv2 12 kbps, which Windows' encoder does not take).
int AudioKbpsForSize(long long targetBytes, double seconds, AacKind kind, int kbps);
// The plugin's MP4 beyond the IVF (celv2enc --target-size counts its headers) and the m4a, for `frames` video frames.
long long ContainerBytes(long long frames);
// The IVF's bytes at qindex 255 by celv2enc's own model from its --pass 1 stats; -1 unreadable.
long long CoarsestBytes(const std::string& stats);
// The budget of the next pass 2 after one over by `over` bytes: the excess and 1% less, but at least 3% less.
long long RetryBudget(long long budget, long long over);

// CommandLineToArgvW's rules ("" quotes a value with spaces); blank text gives no arguments.
std::vector<std::wstring> SplitArgs(const std::wstring& text);

// サイズ指定 as typed in the dialog: 0..100000 MB to 0.1 MB (the GUI's control); "" = 0; -1 when not such a number
// or a positive one under 0.05 (it would round to 0 = off). LoadSettings takes -1 as 0 (off).
double ParseTargetSizeMB(const std::wstring& text);
std::wstring MbText(double mb);  // "12.5", "700"

// The text next to AviUtl2's settings button, e.g. "標準 / 自動 / アニメ".
std::wstring ConfigText(const Settings& s);

struct Device { std::wstring value, name; };
// celv2enc --list-devices prints "<--device value>\t<name>" lines; other lines are skipped.
std::vector<Device> ParseDeviceList(const std::string& listDevicesOutput);

Settings LoadSettings(const std::wstring& iniPath);                // a missing file or key gives the default
bool SaveSettings(const Settings& s, const std::wstring& iniPath);  // creates the folder
std::wstring DefaultIniPath();                                     // %APPDATA%\celv2-aviutl2\settings.ini

}  // namespace celv2
