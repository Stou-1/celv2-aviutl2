#pragma once
// The body of func_output: AviUtl2's frames -> celv2enc -> IVF -> av2_mux -> MP4, plus the AAC track added in-process.
// With サイズ指定 (Settings::targetSizeMB) celv2enc runs twice, AviUtl2 rendering the timeline for each run.
#include <windows.h>

#include <functional>
#include <string>

#include "log.h"
#include "output2.h"
#include "settings.h"

namespace celv2 {

// error: an error (the output failed), else a warning (the output was written).
using Report = std::function<void(const std::wstring& message, bool error)>;

// Returns false on an error (reported) or when the user aborted (not reported). Temporary files
// (.celv2-<GUID>.*, next to the output) are removed in every case, and so is a partial output. When only the
// audio cannot go into the MP4, the video-only MP4 stays, the audio is kept as <name>.audio.m4a and a warning
// says so. log, when given, gets the tools' command lines and output, celv2enc's progress, and how it ended.
bool Encode(OUTPUT_INFO* oip, const Settings& s, const std::wstring& dllFolder, Report report, Log* log = nullptr);

// Deletes the temporary files (.celv2-<32 hex>.ivf / .obu / .m4a / .stats, nothing else) an earlier export left in
// folder (a crash, a killed AviUtl2): those written before `before`, of runs none of whose files is newer or open.
void RemoveStaleTemps(const std::wstring& folder, const FILETIME& before);

std::wstring DllFolder();  // the folder of the module this code is in

}  // namespace celv2
