# Roves CEF build

This branch (`roves/8037`) is CEF 154 (`8037`, `154.0.34`) customized for the
[Roves](https://github.com/DRincs-Productions/roves) game player. It builds
against the Roves Chromium fork
([DRincs-Productions/chromium](https://github.com/DRincs-Productions/chromium),
tag in `CHROMIUM_BUILD_COMPATIBILITY.txt`), whose `ROVES_CHANGES.md` records
every change made to Chromium and CEF.

The C API is unchanged, so the result works with
[cef-rs](https://github.com/tauri-apps/cef-rs) `154.x` through `CEF_PATH`.

## Versions

The Chromium version and the CEF version stay as upstream; the Roves build
number goes next to them:

- Chromium fork tag: `154.0.8037.98-roves.<N>`
- Distribution name: `cef_binary_154.0.34+roves.<N>+chromium-154.0.8037.98`

## Building (Windows x64)

`python roves/build.py [--work-dir D:\cef-build] [--dev] [--force-clean]`

It runs `tools/automate/automate-git.py` with: CEF from this fork at the current
commit, Chromium from the fork without history, Release x64 only, `cefsimple`
as the target (no `cefclient`, no tests), minimal distribution, no docs, and
`symbol_level=1 blink_symbol_level=0 v8_symbol_level=0`. `--dev` makes a
non-official build (faster to compile, slower at runtime); release builds are
official with Chrome's PGO profiles, like upstream CEF. Extra GN args can be
passed with the `GN_DEFINES` environment variable.

The work dir is kept between runs: later builds only recompile what changed.
Output in `<work-dir>\out`:

- `cef_windows_x86_64\`: point `CEF_PATH` here (cef-rs layout, with
  `archive.json`);
- `cef_binary_…_windows_x86_64.zip`: the same folder, zipped.

The workflow `.github/workflows/roves-build.yml` runs the same script on the
self-hosted runner and uploads the zip as an artifact. It only starts by hand
(`workflow_dispatch`), never on pull requests.

### Partial compile check (`--verify`)

`python roves/build.py --verify libcef_static[,other targets]` syncs, applies
the CEF patches, runs `gn gen` and compiles only the given ninja targets in
`out\Release_GN_x64` (non-official), without linking `libcef` or making a
distribution. `libcef_static` is CEF's own code (209 files) plus the code
generation it needs. `.github/workflows/roves-verify.yml` runs it on a
GitHub-hosted Windows runner when `roves/verify` is pushed or by hand, and
first reports the runner's disk, CPUs, RAM, Windows SDKs and Visual Studio.

## Build machine

Install once:

- Git and Python 3 (on `PATH`);
- Visual Studio 2026 Build Tools with "Desktop development with C++";
- Windows SDK **10.0.28000** including "Debugging Tools for Windows" (Chromium
  154 hard-codes this version);
- ~100 GB free for the work dir (measured: the Chromium checkout is ~32 GB;
  the Release x64 build output is estimated at 30–60 GB). An SSD is much
  faster but not required.

Everything else (depot_tools, clang, Rust, Node, gn, ninja) is downloaded by the
build into the work dir; nothing is installed system-wide. Recommended: 32+ GB
RAM (64 GB for official builds, which use ThinLTO).

### GitHub self-hosted runner

1. DRincs-Productions → Settings → Actions → Runners → New runner → Windows
   x64; run the shown `config.cmd` with the label `cef-build` and install it as
   a service.
2. Settings → Actions → Runner groups: allow the runner only for the
   repositories that need it.
3. Settings → Actions → General: require approval for workflows from outside
   collaborators' pull requests.
4. In this fork, enable Actions (Actions tab).
5. Optional: set the runner's `ROVES_CEF_WORK_DIR` environment variable to the
   work dir (default `C:\roves-cef-build`).
