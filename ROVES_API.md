# Roves CEF: what this build adds to the upstream API

This file lists every interface the Roves fork adds compared with upstream CEF
154.0.34 and Chromium 154.0.8037.98. What the fork removes, and why, is in
`ROVES_CHANGES.md` of the Chromium fork
([DRincs-Productions/chromium](https://github.com/DRincs-Productions/chromium),
branch `roves/154.0.8037.98`).

## The CEF C API is unchanged

No function, structure, handler or enum of CEF's C API (`include/capi`) or C++
API (`include/`) was added, removed or changed. The library exports the same
symbols as upstream, so cef-rs `154.x` (`cef-dll-sys`) keeps working through
`CEF_PATH` with no change.

Where a feature is no longer built, its API stays and does nothing:

| API | Behaviour in this build |
|---|---|
| `CefBrowserHost::Print()` | does nothing (printing is not built) |
| `CefBrowserHost::PrintToPDF()` | calls `OnPdfPrintFinished("", false)` at once |
| `CefPrintSettings::Create()` | returns null (only `CefPrintHandler`, Linux, uses it; never called) |
| `cef_pack_resources.h` | has no `IDR_PDF_*` ids (the PDF viewer's resources are not built) |
| `CefBrowserHost::ShowDevTools()` | opens a window with no content (the DevTools front-end is not built); the DevTools protocol works as before |

## Added: Chromium command-line switches

Passed like any other Chromium switch (for example through
`CefApp::OnBeforeCommandLineProcessing`, or welding's
`CefRuntimeConfig::command_line_switches`). The browser process copies them to
the GPU process (`content/browser/gpu/gpu_process_host.cc`). Without them
nothing changes.

### `--roves-record-pipeline-keys=<file>`

Records the Graphite pipelines the game uses.

- **What it does:** the GPU process writes the key of every new Graphite
  pipeline to `<file>`, each key once. It uses Skia's public
  `ContextOptions::fPipelineCachingCallback`. Writing runs on a background
  sequence, never on the drawing threads.
- **When to use it:** while a developer or an automated playtest goes through
  the game's screens, to build the key file shipped with the game.
- **Sandbox:** on Windows the sandboxed GPU process cannot create files in the
  user's folders, so recording also needs `--disable-gpu-sandbox`. Recording
  is a developer tool: a shipped game never records. macOS needs a sandbox
  rule first (not done).

### `--roves-precompile-pipeline-keys=<file>`

Prepares the recorded pipelines before the game needs them.

- **What it does:** at GPU process start (before the sandbox locks down) the
  keys are read. As soon as the Graphite context exists, they are recreated
  with Skia's `PrecompileContext::precompile()` on up to four background
  tasks, without drawing anything. The GPU process logs
  `Roves: precompiled <n> of <total> Graphite pipelines in <ms> ms`.
- **Why:** on a launch with a cold GPU cache (first start, driver or CEF
  update) the first use of a screen otherwise compiles its pipelines and
  freezes a frame (100-133 ms measured on visual-novel-template). The
  recorded keys are exact, unlike guessing the content to draw or Chromium's
  fixed list (`--enable-skia-graphite-precompilation`).

### Key file format

| Bytes | Content |
|---|---|
| 4 | magic `RVPK` |
| 4 | format version, `1` (uint32, little endian) |
| repeated | key size (uint32, little endian), then the key bytes |

Keys are Skia's own serialization and are versioned by Skia. A key from
another Skia version fails to precompile and is skipped, so record the file
again for each CEF update. The recorder rewrites the file with its valid keys
when it starts, so a key cut short by a killed process is dropped.

### State

The code is in the Chromium fork (`gpu: record and precompile Graphite
pipeline keys for Roves`, `ROVES_CHANGES.md` change 6). It is not yet
measured in the Roves player.

### `--roves-begin-frame-deadline=<percent>`

Only with external begin frames (`CefWindowInfo::external_begin_frame_enabled`).
How long viz waits for the page's new frame before drawing, in percent of the
frame interval (0-100). `0` (default) is upstream's behaviour: a null deadline,
so viz draws at once and the page's frame of this request can miss it.

## Behaviour that differs from upstream without a new API

These change what a page or an embedder sees, though no API was added:

- External begin frames carry the real interval (`windowless_frame_rate`, which
  the host sets to the display's refresh rate) instead of a fixed 60 Hz, and a
  frame time kept on that cadence. Upstream stamps the moment the request
  reaches the browser UI thread, so the `requestAnimationFrame` timestamp
  jitters (measured on a 60 Hz display: 13-21 ms between frames). The capture
  limit is half that interval, so it never drops a requested frame.
- **Not in the build (checked against `ninja -t inputs libcef`):** WebXR
  devices and the OpenXR runtime (the WebXR API stays and reports no device),
  mDNS and local device discovery, media remoting, paint preview, the RAR
  scanner, sign-in session binding, the session restore service, hosted apps,
  the WebUI code cache generator, the Vulkan
  validation layers, the enterprise screenshot protection and telemetry
  reporting.
- **Off at run time, code still built:** structured metrics recording.
- **Disabled in the roves.6 compile candidate:** Compose ("Help me write", the browser's AI
  writing dialog for text fields), via upstream `enable_compose=false`
  (`tools/gn_args.py`). No CEF API, web API, CDP, rendering or audio change;
  the text field context menu simply has no Compose item. `ninja -t inputs
  libcef` 171192 → 171060 (132 fewer; 12 compiled sources). Checked with
  `gn gen --root-target=//cef:libcef` only; the sharded compile is still to
  run (Chromium `ROVES_CHANGES.md`, change 9).
- **Not in the build since `-roves.5`:** the DevTools front-end (the DevTools
  window's UI; CDP stays).
- **Not in the build since `-roves.4`:** the PDF viewer (pdfium), printing,
  print preview (`window.print()` does nothing).
- **Widevine disabled in the roves.6 compile candidate.** The upstream
  `enable_widevine=false` flag removes its component installer (one direct
  `libcef` object on Windows). Generic CDM infrastructure and the CEF ABI
  remain available. GN generation passed; sharded compilation is pending.
- **Decided but still built** (need CEF/Chromium code changes, see
  `ROVES_CHANGES.md` and `TODO.md`): extensions,
  browser UI strings and languages, Chrome-style browser UI,
  autofill, sync, the rest of browser AI (Gemini/glic, Lens, on-device
  models).
- **`LASTCHANGE`:** builds from a shallow checkout of the fork take the build
  date from the latest commit (`build/util/lastchange.py`).

## Versions

The upstream versions stay, and the Roves build number goes next to them:

- Chromium fork tags: `154.0.8037.98-roves.<N>`.
- Distribution name: `cef_binary_154.0.34+roves.<N>+chromium-154.0.8037.98`.

## On the Roves side (not part of CEF)

The Roves player uses CEF handlers that upstream CEF already offers
(`CefJSDialogHandler`, `CefDialogHandler`, `CefTaskManager`). Through them it
shows the page's JavaScript dialogs and file choosers with SDL3, and gives its
MCP bridge the `get_processes` tool. These live in the Roves repository
(`support/vendor/wgpu-weld`, `support/cef-windows-player`), not in this fork.
