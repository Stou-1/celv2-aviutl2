#pragma once
// The plugin's settings: a few presets plus extra celv2enc options passed through as is, one ini per PC.
#include <map>
#include <string>
#include <vector>

#include "aac.h"

namespace celv2 {

enum class Quality { High, Standard, Small };
enum class Tune { None, Animation, Film, Still };

struct Settings {
    std::wstring folder;  // the CelV2 GUI folder (celv2enc.exe, av2_mux.exe); empty = not set
    Quality quality = Quality::Standard;
    std::wstring device;  // --device value; empty = auto
    Tune tune = Tune::None;
    bool maxEffort = false;  // --preset max: speed ignored for quality and size (the GUI's "とても遅いが最高画質")
    std::wstring extra;   // extra celv2enc options, appended last so that they win over the presets
    bool showLog = true;  // the information window while an output runs
    AacKind aacKind = AacKind::LC;  // with audioKbps, one of AacChoices() (aac.h)
    int audioKbps = 192;
    // 詳細設定: AdvancedOptions() name (no "--") -> value; missing or "" = celv2enc's default (not passed).
    std::map<std::wstring, std::wstring> advanced;
};

// The celv2enc options of the 詳細設定 dialog: all but those the plugin decides itself (-i, -o, --colour, --range,
// --progress, and --device / --tune / --preset from the settings dialog) and those that cannot work in it
// (--frames stops early, --pass / --stats / --target-size need two runs, --recon, HDR's --mdcv / --cll, --list-devices).
enum class OptKind {
    Switch,     // "1" passes the bare option (--psnr)
    OnOff,      // "1" / "0"
    Choice,     // one of choices' values
    Int,        // lo..hi
    Real,       // lo..hi
    IntOrAuto,  // "auto" or lo..hi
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

// celv2enc reading y4m on stdin and writing ivf. celv2enc takes the last value of a repeated option.
std::vector<std::wstring> EncoderArgs(const Settings& s, const std::wstring& ivf);

// CommandLineToArgvW's rules ("" quotes a value with spaces); blank text gives no arguments.
std::vector<std::wstring> SplitArgs(const std::wstring& text);

// The text next to AviUtl2's settings button, e.g. "標準 / 自動 / アニメ".
std::wstring ConfigText(const Settings& s);

struct Device { std::wstring value, name; };
// celv2enc --list-devices prints "<--device value>\t<name>" lines; other lines are skipped.
std::vector<Device> ParseDeviceList(const std::string& listDevicesOutput);

Settings LoadSettings(const std::wstring& iniPath);                // a missing file or key gives the default
bool SaveSettings(const Settings& s, const std::wstring& iniPath);  // creates the folder
std::wstring DefaultIniPath();                                     // %APPDATA%\celv2-aviutl2\settings.ini

}  // namespace celv2
