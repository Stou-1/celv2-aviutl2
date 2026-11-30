# CelV2 AviUtl2 出力プラグイン

AviUtl ExEdit2（AviUtl2）のタイムラインを、[CelV2](https://github.com/Stou-1/celv2) で AV2 形式の MP4（映像と音声）に書き出す出力プラグインです。
使い方は [aviutl2_plugin/README_ja.txt](aviutl2_plugin/README_ja.txt)（配布 zip にも入っているもの）を見てください。
配布 zip はリリースのページにあります。同梱の celv2enc は CelV2 v0.4.0 のリリースの exe（828ada6、PGO、md5 5a656c1bb88e2a608982e78c8e2b3a12）で、
隣にその exe が使う VC++ ランタイムの DLL（MSVCP140、VCRUNTIME140、VCRUNTIME140_1）を置いています。

**コードは 100% AI 製です。** このプラグインのコード（スクリプトと C++）は、すべて AI（Anthropic の Claude。Claude Code を使用）が書きました。手で書いた行はありません。

## ビルド

Windows 10 / 11 x64、Visual Studio 2026 の C++ x64 ツール（MSVC。vswhere で探します。`CELV2_VS` でフォルダを指定できます）、PowerShell。

```powershell
powershell -ExecutionPolicy Bypass -File build_aviutl2_plugin.ps1 [-Encoder <exe> -EncoderMd5 <md5> -EncoderRev <commit> | -Tools -Celv2Src <dir>] [-Test] [-Package] [-DryRun] [-AvmRoot <dir>] [-Av2Tools <dir>]
```

- 引数なし：`aviutl2_plugin\bin\` に `celv2.auo2`、テスト用の `celv2_test.auo2`、`tests.exe`、`host.exe` を作ります。
- `-Encoder <exe> -EncoderMd5 <md5> -EncoderRev <commit>`：CelV2 のリリースの `celv2enc.exe`（DLL の CRT、/MD）を作り直さずに
  `aviutl2_plugin\bin\celv2\` に置きます。md5 が `-EncoderMd5` と違えば止まります。その exe が読む VC++ ランタイムの DLL
  （`msvcp140.dll`、`vcruntime140.dll`、`vcruntime140_1.dll`）を Visual Studio の `VC\Redist\MSVC\<既定の版>\x64\Microsoft.VC*.CRT`
  から隣にコピーし（CelV2 GUI の `gui\package.ps1` と同じ。DLL は exe の隣のものが読まれる app-local の置き方）、
  `celv2\celv2enc.version.txt` に commit と md5 を書きます。`-Tools` とは同時に使えません。配布 zip はこちらで作ります。
  `av2_mux.exe` は前に `-Tools` で作ったものをそのまま使います。
- `-Tools`：同梱する `celv2enc.exe` と `av2_mux.exe` を静的 CRT（/MT）で作り、`aviutl2_plugin\bin\celv2\` に置きます
  （この celv2enc は PGO なしの作り直しで、配布するのは `-Encoder` のリリースのものです）。
  - `-Celv2Src`（`-Tools` では必須）：CelV2 の git の作業ツリー（その HEAD を使います）。
  - `-AvmRoot`：AVM v1.0.0。`-Av2Tools`：av2-tools（ffbcb39 に `aviutl2_plugin\third_party\av2-tools` の 2 つの patch を当てます）。
  - NASM と LLVM（clang-cl）が要ります。
  - GPU の経路には Vulkan のヘッダと `slangc` が要ります（LunarG の Vulkan SDK。`VULKAN_SDK` か PATH で見つけます）。
    見つからないと CelV2 は Vulkan なしで構成されるので、スクリプトはそこで止まります。
  - av2-tools は CLI11、spdlog、nlohmann/json を CMake の FetchContent で取ります。`-Av2Tools` のフォルダを一度
    `cmake -S . -B _build` で構成してあれば（`_build\_deps` にソースがあれば）それを使い、ダウンロードしません。
    なければ構成のときにダウンロードします（ネットにつながっていること）。
- `-Test`：`tests.exe` を `bin\celv2\` の道具で走らせます（最後に `0 failures`）。
- `-Package`：`aviutl2_plugin\dist\CelV2-AviUtl2-<日付>.zip` を作ります。
- `-DryRun`：引数と見つけた道具（Visual Studio、`-Celv2Src` の HEAD、`_deps` の有無）を表示して、何も作らずに終わります。

## ライセンス

The Clear BSD License（[LICENSE](LICENSE)）。CelV2 本体と同じです。
`aviutl2_plugin\third_party\` に、AviUtl2 Plugin SDK（MIT）、AVM、av2-tools と、celv2enc が含むもののライセンスがあります。
