av2_mux.exe (bundled with the CelV2 AviUtl2 plugin, in celv2\)

Source:   https://github.com/AOMediaCodec/av2-tools
Commit:   ffbcb39 ("adding my personal test server termporarily")
Build:    MSVC x64, Release, static C/C++ runtime (/MT), with two local modifications (below).
License:  BSD 3-Clause Clear License (LICENSE) and the Alliance for Open Media
          Patent License 1.0 (PATENTS). Both files are in this folder.

Local modification: av2-tools-celv2.patch (apply with "git apply" in a checkout of ffbcb39)
  Replaces apps/av2_mux/mp4_writer.cpp/.h with a writer that builds the MP4
  boxes itself (ISO/IEC 14496-12), so av2_mux no longer uses or links MPEG's
  libisomediafile. The CMake files build av2_mux without it (av2_demux still
  needs it and stays behind BUILD_CONTAINER_TOOLS). Same samples, sample tables
  and av2C/colr as before; the differences: the durations in mvhd/tkhd/mdhd are
  filled in (libisomedia wrote 0), the creation/modification times are 0, there
  is no iods box, the tkhd size is the picture size (libisomedia left 320x240),
  and cslg's compositionEndTime includes the last sample's duration.
  The samples are written to the file as they come and moov follows mdat
  ([ftyp][free][mdat][moov]; the 8-byte free box leaves room for a 64-bit mdat
  header past 4 GiB, co64 then), so only the sample tables stay in memory.
  src/core/base_obu.cpp: the parser drops each OBU's payload bytes once parsed
  (av2_mux reads the samples back from the file), except sequence headers, which
  get_statistics() compares; before, the whole stream was held in memory.

Local modification: av2-tools-lr-fix.patch (git apply, after the one above)
  src/core/av2_sequence_header.cpp: lr_tools_disable is indexed by RestorationType
  (RESTORE_WIENER_NONSEP is 2), so its inner vectors are sized RESTORE_SWITCHABLE + 1;
  with 2 entries the parser wrote past their end for sequences with loop restoration.

  Build: build_aviutl2_plugin.ps1 -Tools (in the CelV2 work folder) exports ffbcb39, applies both
  patches and builds av2_mux with CMake/Ninja, /MT and /d1trimfile (no build path in the binary).

Packaging modification: application manifest (gui/utf8-manifest.ps1)
  build_aviutl2_plugin.ps1 -Tools merges CelV2's src/utf8.manifest into the
  av2_mux.exe it places in the package (with CelV2's gui/utf8-manifest.ps1) (mt.exe from the Windows
  SDK). It adds <activeCodePage>UTF-8</activeCodePage>, so the ANSI
  main(argc, argv) receives file names outside the system code page (e, u
  with accents, emoji) intact on Windows 10 1903 and later. The code is not
  changed; the original manifest (asInvoker) is kept.
