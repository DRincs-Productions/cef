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
`blink_symbol_level=0 v8_symbol_level=0`. `--dev` makes a non-official
build with `symbol_level=0` to reduce link time and memory use, with less
complete crash stacks. Official release builds use `symbol_level=1` and
Chrome's PGO profiles. Extra GN args can be passed with the `GN_DEFINES`
environment variable.

The work dir is kept between runs: later builds only recompile what changed.
Output in `<work-dir>\out`:

- `cef_windows_x86_64\`: point `CEF_PATH` here (cef-rs layout, with
  `archive.json`);
- `cef_binary_…_windows_x86_64.zip`: the same folder, zipped.

The workflow `.github/workflows/roves-build.yml` runs the same script on the
self-hosted runner and uploads the zip as an artifact. A tag starting with
`v`, named `v154.0.34-roves.<N>` with the `<N>` of the Chromium fork tag in
`CHROMIUM_BUILD_COMPATIBILITY.txt` (the workflow checks it), builds the
official distribution and publishes it as a GitHub Release. Started by hand it
builds without publishing. It never runs on pull requests.

### Compile checks on GitHub runners (`--shard`, `--verify`)

A full libcef build does not fit one GitHub-hosted runner (4 cores, 6 hours:
a single-job attempt was cancelled at the limit). `python roves/build.py
--shard I/N` syncs, applies the CEF patches, runs `gn gen`, lists every
object file of `libcef` (`ninja -t inputs libcef`, about 48,600 `.obj`),
keeps the I-th of N contiguous ranges of the sorted list and builds them
through a small ninja file that includes `build.ninja`. Each shard also
builds the code generators and tools its objects need, so the shards overlap
(contiguous ranges keep that small: round-robin made every shard build about
35,000 files). Together they compile every object of libcef; only the final
link is not checked. Shard 1 holds only CEF's own objects (`obj/cef/`):
each of them waits for the V8 context snapshot, the graphics DLLs and V8's
tools, about 32,000 compilations, so mixing them into a range made that
range run out of time (6 hours). Shards 2-16 split the rest into contiguous
ranges; in the first 16-shard run they took 1-3 hours each. The checks build
with `symbol_level=0` (no debug info: faster, same compile errors). On a
failure, the failed steps and compiler errors are printed as GitHub
annotations, readable without access to the logs.
`.github/workflows/roves-verify.yml` runs 16 shards in parallel, started by hand (run it before tagging a
release); a new run cancels the one in progress.
It first reports the runner's disk, CPUs, RAM, Windows SDKs and Visual
Studio.

`python roves/build.py --verify TARGETS` builds chosen ninja targets with all
their dependencies, for local checks.

### Distribution on GitHub runners (`--package-shard`, `--package-objects`)

`.github/workflows/roves-package.yml` makes the cef-rs zip (the folder to
extract into `CEF_PATH`) on GitHub-hosted runners in two passes. Twenty jobs
run `--package-shard I/20`: each compiles one range of the object files of
the minimal distribution (`ninja -t inputs` of `PACKAGE_TARGETS`, e.g.
`cefsimple bootstrap bootstrapc` on Windows)
and uploads them. One more job runs `--package-objects DIR`: it restores
every object, removes their compile edges from the Ninja files, builds the
rest (Rust crates, resources, the V8 context snapshot, links), runs
`make_distrib.py --minimal` and zips the cef-rs layout. A last job attaches
the archive and `SHA256SUMS.txt` to a public pre-release
(`roves-package-<variant>-<platform>-<run>`, never "latest").
Push `roves/package` for the Chrome bootstrap or `roves/package-content` for
`roves_content_bootstrap=true` (Windows), push `roves/package-linux` or
`roves/package-macos`, or start it by hand with the `platform` input: `windows` (windows-2025, zip of `cef_windows_x86_64`),
`linux` (ubuntu-24.04, builds on `/mnt`, tar.gz of `cef_linux_x86_64`, adds
`chrome_sandbox`) or `macos` (macos-26 arm64, tar.gz of `cef_macos_aarch64`;
make_distrib copies the framework out of `cefclient.app`, so that is the
target there). Linux and macOS archives are tar.gz to keep file modes and the
framework symlinks.

A push to `roves/package-relink-<platform>-<run id>` links the objects of
an earlier run without compiling (a fix to the link or packaging step). A
push to `roves/package-resume-<platform>-<run id>` compiles only the shards
whose objects that run did not upload and copies the others into the new
run, so a later resume names the newest run (objects are kept 3 days). For the
`pgo` and `content` variants put the variant before the run id
(`roves/package-relink-windows-pgo-<run id>`), so the link gets the same GN args. macOS compiles at most 5 shards at a time: GitHub dropped queued
arm64 jobs beyond the available runners ("not acquired by Runner").

The build is a release build without ThinLTO and PGO (`is_official_build`
false, `dcheck_always_on=false`, `symbol_level=0`), so the final link only
links. The branch `roves/package-pgo` makes a Windows test variant with Chrome's
PGO profiles (`chrome_pgo_phase=2`, which also turns on V8's builtins PGO); PGO
is applied when each object is compiled, so it fits the shards. ThinLTO moves
code generation into the link. The branch `roves/package-content-pgo-lto` builds
with both, and makes the package the Roves Windows player uses: on a
GitHub-hosted runner the link took 78 minutes and 5 GB of page file (run
53194854149). If it runs out of time, a relink branch goes on from its ThinLTO
cache (see the comment in `roves-package.yml`). `libcef_static` lists `//tools/v8_context_snapshot` in `data_deps`
rather than `deps`: as a dependency on an action it made every CEF object
wait for the snapshot generator, which needs most of Chromium compiled and
linked, and the shard with CEF's objects ran out of time. It lists
`//chrome:packed_resources` in `data_deps` for the same reason (its repack
inputs reach most of Blink).

On macOS that alone ships a framework without paks (roves dry run
48996649648: `CefInitialize` found no en-US locale). There the paks are
`bundle_data` targets (`copy_data_to_bundle`, as Chrome's
`chrome_framework_resources` uses them), and GN collects `bundle_data` only
through `deps`/`public_deps`, never through `data_deps`; upstream CEF gets
them into the framework through its `deps` entry on libcef_static. So
`cef_framework` names `//chrome:packed_resources` in `bundle_deps`, which
the `mac_framework_bundle` template gives only to the `create_bundle` step:
the framework's and libcef_static's objects do not wait for the repacks.
After the cef-rs layout, `--package-objects` on macOS fails unless the
framework's `Resources` holds `icudtl.dat`, `resources.pak`,
`chrome_100_percent.pak`, `chrome_200_percent.pak` and
`en.lproj/locale.pak` (macOS names the en-US locale `en`;
`MAC_FRAMEWORK_RESOURCES` in `build.py`).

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

Compile-only verification also disables the Blink V8 context snapshot to
avoid building its generator and dependencies on the hosted runners.
Full development and release runtime builds use their normal snapshots.

Compile-only checks also skip CEF's dependency on repacking Chromium's final
resource packs. Generated resource headers remain dependencies, and complete
runtime builds still package the resources and locales.

### Checking the experimental bootstrap graph

From the CEF checkout inside Chromium, run the graph check against an existing
Windows GN output directory:

```powershell
python roves/build.py --check-browser-graph ../out/Release_GN_x64
```

The check defaults to `//cef:libcef` and fails when the transitive dependency
list contains any target under `//chrome/browser`. The current CEF distribution
is expected to fail this check. Use `--graph-target //headless:headless_shell`
with a GN directory generated for that target to evaluate Chromium Headless as
a reference. This check covers the generated build graph. Compile, link,
packaging and player tests are separate gates.

The branch `roves/bootstrap-reference` runs the Windows standalone Chromium
Headless reference on GitHub-hosted runners. Sixteen compile jobs check the
graph and upload disjoint sets of object files (with eight, one shard was
still compiling after four hours, close to the job limit). The link job regenerates
the same graph, restores every required object, links `headless_shell.exe`
and uploads its GN-declared runtime files. A separate job downloads that
artifact and verifies loopback JavaScript, local storage
across launches and PNG output. The reference does not exercise the Roves
player or the CEF ABI.

Every compile job of both modes uploads its `.ninja_log` (artifact
`ninja-log-<shard>`, kept 30 days, also on failure or timeout). The
shards are contiguous ranges of equal object count; the logs give the measured
per-object cost needed to split them by time instead.
