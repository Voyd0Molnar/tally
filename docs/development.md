# Development

## Layout

| | |
|---|---|
| `src/core/` | everything that can be tested without a window: sources, tags files, the cache, CLIP's and WD14's preprocessing, guessing, mixing, moving, adding to B.LAIR_QT's library, the support reminder |
| `src/core/ClipEncoder`, `Wd14Tagger`, `Engine` | ONNX Runtime and the work on a thread of its own (`tally_engine`) |
| `src/app/` | the window, its model and dialogs, downloads, themes and languages |
| `tests/test_core.cpp` | the tests of `src/core/` (Qt Test), no ONNX Runtime needed |
| `tests/test_review.cpp` | the tests of the review's model (`src/app/ReviewModel`): reviewed pictures voting for the rest of the folder; built with the app, run offscreen |
| `tools/export_clip_onnx.py` | makes the CLIP model from OpenAI's weights |
| `translations/` | `.ts` files, kept by hand |
| `packaging/` | the package check, ONNX Runtime for Ubuntu 24.04 and Windows, the Windows zip's README, notice and icon resource, the signing key |

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

Only the tests, without ONNX Runtime: `-DTALLY_BUILD_APP=OFF`.

With an ONNX Runtime of its own (what the Ubuntu 24.04 package does):

```sh
sh packaging/fetch-onnxruntime.sh "$PWD/onnxruntime"
cmake -S . -B build -G Ninja -DTALLY_ONNXRUNTIME_DIR="$PWD/onnxruntime"
```

It is installed into `<prefix>/lib/tally` and found through the program's
RUNPATH (`$ORIGIN/../lib/tally`).

### Windows

Visual Studio 2022 (MSVC), Qt 6 for `msvc2022_64` (with `qtimageformats`
for WebP), CMake and Ninja, in a Developer PowerShell:

```powershell
pwsh packaging\fetch-onnxruntime.ps1 "$PWD\onnxruntime"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DTALLY_ONNXRUNTIME_DIR=$PWD\onnxruntime"
cmake --build build
$env:QT_QPA_PLATFORM = 'offscreen'; ctest --test-dir build
cmake --install build --prefix dist\tally
windeployqt --release --compiler-runtime --no-translations --svg dist\tally\tally.exe
```

`dist\tally` is then the portable folder the release zips: `tally.exe`,
`onnxruntime.dll`, `translations\`, `licenses\` and Qt. `.github/workflows/build.yml`
does the same and checks the zip: its files, every DLL they import, and a
start with Qt's own installation out of reach.

B.LAIR_QT for Windows keeps its library in `%APPDATA%\blairqt\blairqt` and
its settings in the registry (`HKEY_CURRENT_USER\Software\blairqt\blairqt`);
`src/core/Paths.cpp` reads them there. Paths are compared without regard to
case (`Paths::pathCase()`).

The tests never touch your settings or your trash: they keep their settings in
a temporary folder, and moving "to the trash" in them only deletes the test's
own files.

## The CLIP model

```sh
curl -LO https://openaipublic.azureedge.net/clip/models/40d365715913c9da98579312b702a82c18be219cc2a73407c4526f58eba950af/ViT-B-32.pt
python3 tools/export_clip_onnx.py ViT-B-32.pt clip-vit-b32-visual.onnx
```

It needs PyTorch and `onnx`. It reads OpenAI's TorchScript archive with a
pickle reader that refuses anything but tensors (no code of the archive runs),
exports with the TorchScript exporter (opset 17, a variable batch), runs the
result in ONNX Runtime against PyTorch and prints its SHA-256.

The release's file is the one this produced once; another PyTorch may write
different bytes for the same numbers, so its checksum is the release's, not
something to reproduce.

## Translations

The `.ts` files are formatted by hand: after new texts, run `lupdate` with
`-no-obsolete -locations none` on `src`, fill the new entries, and check that
every `%1`… of a source is in its translation.

## Releasing

1. The version in `CMakeLists.txt`, `PKGBUILD` and a `<release>` in
   `data/io.github.re_v0.Tally.metainfo.xml`.
2. A tag `v<version>`: `.github/workflows/release.yml` checks the version,
   builds and tests every package (`build.yml`), installs each one the way a
   user does (`packaging/check-installed.sh`), signs them, and attaches them
   to the GitHub release with the tag's commit message as its notes.
3. Once, for 0.2.0: attach the CLIP model to that release, since the program
   downloads it from there:
   `gh release upload v0.2.0 clip-vit-b32-visual.onnx`.

The signing key's secret is `PKG_SIGNING_KEY` (and `PKG_SIGNING_PASSPHRASE`),
the same as HOARD's; its public half is `packaging/re-v0-packages.asc`,
fingerprint `8E5BE1576DAA07CFFBE4FE66BCFC9EF7CA9E68B7`.
