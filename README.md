# CelV2 AviUtl2 出力プラグイン

AviUtl ExEdit2（AviUtl2）のタイムラインを、[CelV2](https://github.com/Stou-1/celv2) で AV2 形式の MP4（映像と音声）に書き出す出力プラグインです。
使い方は [aviutl2_plugin/README_ja.txt](aviutl2_plugin/README_ja.txt)（配布 zip にも入っているもの）を見てください。
配布 zip はリリースのページにあります。同梱の celv2enc は CelV2 v0.3.0 です。

## ビルド

Windows 10 / 11 x64、Visual Studio 18 Community（MSVC）、PowerShell。

```powershell
powershell -ExecutionPolicy Bypass -File build_aviutl2_plugin.ps1 [-Tools] [-Test] [-Package] [-Celv2Src <dir>] [-AvmRoot <dir>] [-Av2Tools <dir>]
```

- 引数なし：`aviutl2_plugin\bin\` に `celv2.auo2`、テスト用の `celv2_test.auo2`、`tests.exe`、`host.exe` を作ります。
- `-Tools`：同梱する `celv2enc.exe` と `av2_mux.exe` を静的 CRT（/MT）で作り、`aviutl2_plugin\bin\celv2\` に置きます。
  - `-Celv2Src`：CelV2 の git の作業ツリー（その HEAD を使います）。配布 zip は Stou-1/celv2 の v0.3.0 から作りました。
  - `-AvmRoot`：AVM v1.0.0。`-Av2Tools`：av2-tools（ffbcb39 に `aviutl2_plugin\third_party\av2-tools` の 2 つの patch を当てます）。
  - NASM と LLVM（clang-cl）が要ります。
- `-Test`：`tests.exe` を `bin\celv2\` の道具で走らせます（最後に `0 failures`）。
- `-Package`：`aviutl2_plugin\dist\CelV2-AviUtl2-<日付>.zip` を作ります。

## ライセンス

The Clear BSD License（[LICENSE](LICENSE)）。CelV2 本体と同じです。
`aviutl2_plugin\third_party\` に、AviUtl2 Plugin SDK（MIT）、AVM、av2-tools と、celv2enc が含むもののライセンスがあります。
