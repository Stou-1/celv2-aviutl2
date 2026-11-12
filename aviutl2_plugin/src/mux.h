#pragma once
// From celv2enc's IVF to MP4, the GUI's route (gui/CelV2.Runner: ToolLocator, IvfToObu, Mp4Mux), and the audio
// track added in-process (no MP4Box).
#include <string>
#include <vector>

namespace celv2 {

struct Tools { std::wstring celv2enc, av2mux; };  // both empty = not found

// The folders FindTools looks in, in order: the plugin's "celv2" subfolder (where the package puts them), the
// plugin's folder, then the configured folder (never PATH, so no stale copy is picked up).
std::vector<std::wstring> ToolFolders(const std::wstring& configuredFolder, const std::wstring& dllFolder);

// celv2enc.exe and av2_mux.exe from the first of ToolFolders that has both, so they never come from two versions.
Tools FindTools(const std::wstring& configuredFolder, const std::wstring& dllFolder);

// Strips the IVF file header (its length is the u16 at offset 6) and each 12-byte frame header
// (u32 size + u64 pts). celv2enc stores the frame rate at offset 16 and the time scale at 20.
// Throws std::runtime_error (a Japanese message, UTF-8) on a bad or truncated file and leaves no obu.
void IvfToObu(const std::wstring& ivf, const std::wstring& obu, int* rate, int* scale);

// rate / scale as the shortest decimal that reads back to the same double (C#'s "R"): av2_mux --fps
// takes a float, not a fraction.
std::wstring FpsText(int rate, int scale);

// BT.709 primaries, transfer and matrix, limited range: what the plugin's conversion produces.
std::vector<std::wstring> Av2MuxArgs(const std::wstring& obu, const std::wstring& mp4, int rate, int scale);

// Adds the sound track of m4a (Media Foundation's AAC file) to mp4 (av2_mux's, moov before or after mdat), in
// place: the audio samples go in a new mdat at the end, then a new moov with both tracks; the old moov becomes a
// free box, so the video's chunk offsets stay as they are. tkhd, mvhd and elst become version 1 when a duration
// in the movie's time scale needs 64 bits. Throws std::runtime_error (a Japanese message, UTF-8); mp4 is then
// left as it was (video only).
void AddAudioTrack(const std::wstring& mp4, const std::wstring& m4a);

}  // namespace celv2
