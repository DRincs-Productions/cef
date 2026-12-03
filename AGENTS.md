# Roves CEF: goals and rules for agents

This fork of CEF (branch `roves/8037`), together with the Roves Chromium fork
([DRincs-Productions/chromium](https://github.com/DRincs-Productions/chromium),
branch `roves/154.0.8037.98`), is the browser engine of
[Roves](https://github.com/DRincs-Productions/roves), a player for HTML5 games.

## What Roves is

Roves is **a window that shows only what CEF renders**. There is no browser
around the page: no tabs, address bar, menus, PDF viewer, print dialog,
bookmarks, history, DevTools window, sync, sign-in or extensions. One game
document runs per window.

## Goals

1. **Rendering speed comes first.** Smooth frames (frame-time P95/P99),
   input latency and CPU/GPU cost beat every other goal. A size or build-time
   saving that makes rendering slower is not acceptable. Measure before and
   after any change that can touch the rendering path (GPU process, Skia/
   Graphite, Dawn, ANGLE, compositor, V8, Blink).
2. **Remove everything Roves never uses.** The rule is: a game must be able to
   do anything a web page can do in Chrome, so **every web platform API stays**,
   even if no current game uses it. What goes is the browser application: its
   UI, internal pages (`chrome://`), PDF and printing, extensions, account
   features, browser-only services and test/CI infrastructure. Removing code
   also means fewer sources to download and compile.
3. **Stay compatible with [cef-rs](https://github.com/tauri-apps/cef-rs).**
   The CEF C API and ABI must not change, so Roves keeps using cef-rs
   `154.x` through `CEF_PATH`.
4. **Windows, Linux and macOS** must all keep working. Later the target includes
   game consoles (PlayStation, Xbox, Nintendo and others): prefer portable
   changes, avoid adding new platform-specific dependencies, and do not remove
   code paths a console port would need (e.g. software or alternative GPU
   backends) without saying so.

## Delegate to the Roves player when it is cheaper

Some work Chromium does for a browser can move to the Roves player (Rust, SDL3,
the `/__roves/` host API), so the matching Chromium code can be switched off or
removed. This is allowed **only if graphics and audio performance are not
affected**: the render path (GPU process, compositor, Skia/Graphite, Dawn,
ANGLE, video decode), audio output, V8/Blink, page networking and storage stay
in Chromium. Before moving anything:

- check whether CEF already hands the job to the embedder through a handler
  (`CefDialogHandler`, `CefJSDialogHandler`, `CefPermissionHandler`,
  `CefLoadHandler`, `CefAccessibilityHandler`, …); a handler needs no Chromium
  change, a new hook does and must be kept minimal;
- keep the web API the game sees unchanged (only who implements it changes);
- measure input latency and frame times when the change touches input;
- prefer what the player already has (SDL3 works on the desktop platforms and
  has console ports), which also helps the future console targets.

The candidates and their state are listed in `TODO.md` of the Chromium fork
("Delegate to the Roves player").

## How to work

- **One commit per change**, in the repository the change belongs to (this
  fork for CEF code and GN args in `tools/gn_args.py`, the Chromium fork for
  Chromium code and `DEPS`).
- **Record every change** in `ROVES_CHANGES.md` of the Chromium fork: what,
  why, how it was checked and what it removed (measured, e.g. with
  `ninja -t inputs libcef`). Postponed evaluations go in its `TODO.md`.
- **Verify compilation on GitHub runners.** `.github/workflows/roves-verify.yml`
  runs `python roves/build.py --shard I/16` on 16 GitHub-hosted Windows runners:
  each syncs, applies the CEF patches, runs `gn gen` and compiles one sixteenth of
  libcef's object files (only the final link is not checked). Start it by hand (it
  no longer runs on push) before tagging a release.
- **Releases:** a tag `v154.0.34-roves.<N>` (the `<N>` of the Chromium fork tag)
  runs `roves-build.yml` and publishes the
  distribution as a GitHub Release.
- A configuration-only check is `gn gen --root-target=//cef:libcef` (it skips
  Chromium's own test targets).
- **Versions:** the upstream Chromium and CEF versions stay as they are; the
  Roves build number goes next to them. The Chromium fork is tagged
  `<chromium version>-roves.<N>` and `CHROMIUM_BUILD_COMPATIBILITY.txt` points
  at the current tag; distributions are named
  `cef_binary_154.0.34+roves.<N>+chromium-<chromium version>`.
- **Prefer configuration over code:** first a GN arg; then a minimal code
  change. Never delete source directories that `BUILD.gn` files still reference;
  remove a `DEPS` entry only after `gn gen` passes without it.
- Keep `roves/README.md` (build and verify instructions) accurate.
