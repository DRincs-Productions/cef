#!/usr/bin/env python3
"""Build the Roves CEF distribution (Windows x64, Linux x64, macOS arm64).

Wraps tools/automate/automate-git.py with the options Roves needs:

- CEF from the Roves fork, at the commit this script is run from;
- Chromium from the Roves fork, at the tag in CHROMIUM_BUILD_COMPATIBILITY.txt,
  without git history;
- Release only, for the host: x64 on Windows and Linux, arm64 on macOS;
  `cefsimple` as the build target (`cefclient` on macOS, whose framework
  make_distrib copies from that app), minimal distribution only, no docs;
- fewer debug symbols to keep link memory and disk use down.

The result is a folder laid out the way cef-rs (cef-dll-sys) expects for
CEF_PATH, plus an archive of it (zip on Windows, tar.gz elsewhere, which keeps
file modes and symlinks), in <work-dir>/out.

Usage (from the CEF checkout): python roves/build.py [--work-dir D:\\cef-build]
See roves/README.md for the machine requirements.
"""

import argparse
import hashlib
import http.server
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import zipfile

CEF_URL = 'https://github.com/DRincs-Productions/cef.git'
CHROMIUM_URL = 'https://github.com/DRincs-Productions/chromium.git'
CEF_BRANCH = '8037'
WINDOWS_SDK = '10.0.28000.0'

# The host platform: Roves builds natively (no cross-compiling).
PLATFORM = {'win32': 'windows', 'linux': 'linux', 'darwin': 'mac'}.get(sys.platform)
IS_WIN = PLATFORM == 'windows'
ARCH = 'arm64' if PLATFORM == 'mac' else 'x64'
OUT_CONFIG = 'Release_GN_' + ARCH
EXE = '.exe' if IS_WIN else ''
# Object files as `ninja -t inputs` lists them.
OBJ_EXT = '.obj' if IS_WIN else '.o'
# cef-rs folder names (download-cef OsAndArch), make_distrib folder suffixes.
CEF_RS_DIR = {
    'windows': 'cef_windows_x86_64',
    'linux': 'cef_linux_x86_64',
    'mac': 'cef_macos_aarch64',
}.get(PLATFORM)
DISTRIB_SUFFIX = {
    'windows': '_windows64_minimal',
    'linux': '_linux64_minimal',
    'mac': '_macosarm64_minimal',
}.get(PLATFORM)
GN_HOST_DIR = {'windows': 'win', 'linux': 'linux64', 'mac': 'mac'}.get(PLATFORM)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def log(text):
  print('[roves-build] ' + text, flush=True)


def git(*args):
  return subprocess.check_output(['git', '-C', ROOT] + list(args),
                                 text=True).strip()


def chromium_tag():
  path = os.path.join(ROOT, 'CHROMIUM_BUILD_COMPATIBILITY.txt')
  with open(path, encoding='utf-8') as f:
    config = eval(f.read(), {'__builtins__': None}, None)
  return config['chromium_checkout'].split('/', 2)[2]


def find_vs2026():
  """Chromium only looks for VS 2026 under %ProgramFiles%; Build Tools install
  under Program Files (x86), so pass the real path through vs2026_install."""
  vswhere = os.path.join(
      os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'),
      'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
  if not os.path.exists(vswhere):
    return None
  out = subprocess.check_output([
      vswhere, '-products', '*', '-version', '[18.0,19.0)', '-requires',
      'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property',
      'installationPath'
  ],
                                text=True).strip().splitlines()
  return out[0] if out else None


def check_windows_sdk():
  kits = os.path.join(
      os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'),
      'Windows Kits', '10')
  missing = [
      p for p in (os.path.join(kits, 'Include', WINDOWS_SDK, 'um'),
                  os.path.join(kits, 'Debuggers', 'x64', 'dbghelp.dll'))
      if not os.path.exists(p)
  ]
  if missing:
    sys.exit('Windows SDK %s with "Debugging Tools for Windows" is required; '
             'missing: %s' % (WINDOWS_SDK, ', '.join(missing)))


def gn_defines(official, symbols=True):
  defines = [
      'is_official_build=%s' % ('true' if official else 'false'),
      # Line tables only: keeps crash stacks usable while cutting link memory
      # and PDB size. Blink and V8 get no symbols. Compile checks need none.
      'symbol_level=%d' % (1 if symbols else 0),
      'blink_symbol_level=0',
      'v8_symbol_level=0',
  ]
  if PLATFORM == 'linux':
    # CEF's recommended args turn the sysroot off for local builds; release
    # builds use Chromium's Debian sysroot, so they run on older distributions
    # and need no -dev packages on the runner.
    defines.append('use_sysroot=true')
  extra = os.environ.get('GN_DEFINES', '').strip()
  return ' '.join(defines + ([extra] if extra else []))


def build_env(official, symbols=True):
  env = dict(os.environ)
  env['DEPOT_TOOLS_WIN_TOOLCHAIN'] = '0'
  env['GN_DEFINES'] = gn_defines(official, symbols)
  # automate-git creates its own .gclient; keep it from prompting.
  env.setdefault('GCLIENT_SUPPRESS_GIT_VERSION_WARNING', '1')
  # Only the Release configuration of the host CPU (gn_args.py would also
  # generate Debug and, on Windows, x86).
  env['GN_OUT_CONFIGS'] = OUT_CONFIG
  if IS_WIN:
    if 'vs2026_install' not in env and 'vs2022_install' not in env:
      vs = find_vs2026()
      if vs:
        env['vs2026_install'] = vs
    log('vs2026_install=%s vs2022_install=%s' %
        (env.get('vs2026_install'), env.get('vs2022_install')))
  log('GN_DEFINES=%s' % env['GN_DEFINES'])
  return env


def automate_cmd(work_dir, force_clean):
  cmd = [
      sys.executable,
      os.path.join(ROOT, 'tools', 'automate', 'automate-git.py'),
      '--download-dir=%s' % work_dir,
      '--depot-tools-dir=%s' % os.path.join(work_dir, 'depot_tools'),
      '--url=%s' % CEF_URL,
      '--branch=%s' % CEF_BRANCH,
      '--checkout=%s' % git('rev-parse', 'HEAD'),
      '--chromium-url=%s' % CHROMIUM_URL,
      '--no-chromium-history',
      '--%s-build' % ARCH,
      '--no-debug-build',
  ]
  if force_clean:
    cmd.append('--force-clean')
  return cmd


def run_automate(work_dir, official, force_clean):
  env = build_env(official, symbols=official)
  cmd = automate_cmd(work_dir, force_clean) + [
      '--build-target=cefsimple',
      '--minimal-distrib-only',
      '--no-distrib-docs',
      '--force-distrib',
  ]
  if official:
    # Official builds use Chrome's PGO profiles, like the upstream CEF builds.
    cmd.append('--with-pgo-profiles')
  log(' '.join(cmd))
  subprocess.check_call(cmd, env=env)


def prepare_verify(work_dir, force_clean, package=False):
  """Sync, apply the CEF patches and run gn gen, without building.

  With `package`, the GN arguments are those of the sharded distribution
  (run_package_shard/run_package_link) instead of the compile check.
  Returns (src dir, environment with depot_tools on PATH).
  """
  env = build_env(official=False, symbols=False)
  if package:
    # Release build without ThinLTO and PGO (is_official_build=false): the
    # final link then only links, so it fits one GitHub-hosted runner after
    # the shards. DCHECKs default to on outside official builds.
    env['GN_DEFINES'] += ' dcheck_always_on=false'
  else:
    # Compile checks do not need the generated Blink context snapshot.
    env['GN_DEFINES'] += (' use_v8_context_snapshot=false'
                          ' roves_compile_only=true')
  log('GN_DEFINES=%s' % env['GN_DEFINES'])
  cmd = automate_cmd(work_dir, force_clean) + ['--no-build', '--no-distrib']
  if 'chrome_pgo_phase=2' in env['GN_DEFINES'].split():
    # Chrome's profiles (C++ and V8 builtins) for this Chromium version.
    cmd.append('--with-pgo-profiles')
  log(' '.join(cmd))
  subprocess.check_call(cmd, env=env)

  src = os.path.join(work_dir, 'chromium', 'src')
  env['PATH'] = os.path.join(work_dir, 'depot_tools') + os.pathsep + env['PATH']
  if PLATFORM == 'linux':
    # gn_args.py only generates configurations for installed sysroots.
    subprocess.check_call([
        sys.executable,
        os.path.join('build', 'linux', 'sysroot_scripts', 'install-sysroot.py'),
        '--arch=x64'
    ], cwd=src, env=env)
  # Applies the CEF patches and runs gn gen for every CEF config.
  subprocess.check_call(
      [sys.executable, os.path.join('tools', 'gclient_hook.py')],
      cwd=os.path.join(src, 'cef'),
      env=env)
  return src, env


def run_verify(work_dir, targets, force_clean):
  """Check that the given ninja targets compile, without linking libcef.

  Sync, apply the CEF patches, gn gen, then build only `targets` in
  out/Release_GN_x64. Building a target builds all its dependencies, so a
  large target does not fit a GitHub-hosted runner; use --shard there.
  """
  src, env = prepare_verify(work_dir, force_clean)
  ninja = [
      os.path.join(work_dir, 'depot_tools',
                   'autoninja' + ('.bat' if IS_WIN else '')), '-C',
      os.path.join('out', OUT_CONFIG)
  ] + targets
  log(' '.join(ninja))
  subprocess.check_call(ninja, cwd=src, env=env)
  log('compiled: %s' % ' '.join(targets))


# Objects whose build waits for most of Chromium: every file of CEF's own code
# (libcef_static) has a large shared dependency graph. They get a shard
# of their own to avoid repeating those dependencies across the matrix.
HEAVY_PREFIXES = ('obj/cef/',)


def shard_objects(objects, index, count):
  """The objects of shard `index` (1-based) out of `count`.

  Shard 1 holds CEF's own objects (HEAVY_PREFIXES). The others take
  contiguous ranges of the sorted rest: objects of one directory need the
  same code generators and tools, so keeping them together keeps each shard's
  extra work small (round-robin made every shard build ~35k files).
  """
  objects = sorted(objects)
  heavy = [o for o in objects if o.startswith(HEAVY_PREFIXES)]
  if index == 1:
    return heavy
  rest = [o for o in objects if not o.startswith(HEAVY_PREFIXES)]
  parts = count - 1
  start = len(rest) * (index - 2) // parts
  end = len(rest) * (index - 1) // parts
  return rest[start:end]


def run_ninja_reporting(ninja, cwd, env):
  """Runs ninja, streaming its output; on failure prints the failed steps and
  the compiler errors as GitHub annotations (readable without log access)."""
  proc = subprocess.Popen(ninja, cwd=cwd, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True,
                          errors='replace')
  failures = []
  for line in proc.stdout:
    sys.stdout.write(line)
    if line.startswith('FAILED:') or ' error:' in line or 'error: ' in line:
      if len(failures) < 60:
        failures.append(line.rstrip()[:400])
  code = proc.wait()
  if code:
    sys.stdout.flush()
    # One annotation per failed step, with the error lines that follow it.
    groups = []
    for line in failures:
      if line.startswith('FAILED:') or not groups:
        groups.append([])
      groups[-1].append(line)
    for group in groups[:9]:
      print('::error::' + '%0A'.join(group))
    raise subprocess.CalledProcessError(code, ninja)


def run_verify_shard(work_dir, index, count, force_clean):
  """Compile shard `index` of `count` of libcef's object files, no linking.

  A full libcef does not fit one GitHub-hosted runner (4 cores, 6 hours).
  `ninja -t inputs libcef` lists every file libcef is built from, generated
  intermediates included; its .obj files are split into `count` shards and
  this run builds one of them (with the code generation those objects need)
  through a small ninja file that includes build.ninja. Together the shards
  compile every object of libcef; only the final link is not checked.
  """
  src, env = prepare_verify(work_dir, force_clean)
  out = os.path.join(src, 'out', OUT_CONFIG)
  objects = ninja_object_inputs(src, out, env, 'libcef')
  mine = shard_objects(objects, index, count)
  log('libcef objects: %d; shard %d/%d: %d' % (len(objects), index, count,
                                               len(mine)))
  compile_object_targets(src, out, env, mine)
  log('compiled shard %d/%d (%d objects)' % (index, count, len(mine)))


def ninja_object_inputs(src, out, env, *targets):
  ninja_exe = os.path.join(src, 'third_party', 'ninja', 'ninja' + EXE)
  inputs = subprocess.check_output([ninja_exe, '-C', out, '-t', 'inputs'] +
                                   list(targets),
                                   cwd=src,
                                   env=env,
                                   text=True)
  return sorted({line.strip().removeprefix('./') for line in inputs.splitlines()
                 if line.strip().endswith(OBJ_EXT)})


def compile_object_targets(src, out, env, objects):
  ninja_exe = os.path.join(src, 'third_party', 'ninja', 'ninja' + EXE)
  # Ninja escapes '$', ' ' and ':' in paths with '$'.
  escaped = [
      '    ' + o.replace('$', '$$').replace(' ', '$ ').replace(':', '$:')
      for o in objects
  ]
  with open(os.path.join(out, 'roves_shard.ninja'), 'w', newline='\n') as f:
    f.write('include build.ninja\n')
    f.write('build roves_shard: phony $\n')
    f.write(' $\n'.join(escaped))
    f.write('\n')
  cores = os.cpu_count() or 2
  ninja = [
      ninja_exe, '-C', out, '-f', 'roves_shard.ninja',
      # macOS runners have 7 GB for 3 cores: no extra jobs there.
      '-j', str(cores if PLATFORM == 'mac' else cores + 2),
      # Keep going after a failed object, so that one run reports every
      # compile error of the shard instead of only the first.
      '-k', '0', 'roves_shard'
  ]
  log(' '.join(ninja))
  run_ninja_reporting(ninja, src, env)


def find_distrib(work_dir):
  distrib = os.path.join(work_dir, 'chromium', 'src', 'cef', 'binary_distrib')
  dirs = [
      os.path.join(distrib, d)
      for d in os.listdir(distrib)
      if d.startswith('cef_binary_') and d.endswith(DISTRIB_SUFFIX) and
      os.path.isdir(os.path.join(distrib, d))
  ]
  if len(dirs) != 1:
    sys.exit('expected one *%s folder in %s, found %s' %
             (DISTRIB_SUFFIX, distrib, dirs))
  return dirs[0]


def cef_rs_layout(distrib_dir, out_dir, tag):
  """Lay the distribution out as cef-rs extracts its archives
  (download-cef extract_target_archive), with an archive.json that names our
  build: the CEF/Chromium versions are kept and the Roves build is added."""
  target = os.path.join(out_dir, CEF_RS_DIR)
  if os.path.exists(target):
    shutil.rmtree(target)
  shutil.copytree(os.path.join(distrib_dir, 'Release'), target, symlinks=True)
  # Like download-cef, the resources stay inside the framework on macOS.
  resources = os.path.join(distrib_dir, 'Resources')
  for name in (os.listdir(resources) if PLATFORM != 'mac' else []):
    src = os.path.join(distrib_dir, 'Resources', name)
    dst = os.path.join(target, name)
    (shutil.copytree if os.path.isdir(src) else shutil.copy2)(src, dst)
  for name in ('CMakeLists.txt', 'cmake', 'include', 'libcef_dll',
               'CREDITS.html'):
    src = os.path.join(distrib_dir, name)
    (shutil.copytree if os.path.isdir(src) else shutil.copy2)(
        src, os.path.join(target, name))

  if PLATFORM == 'linux':
    # make_distrib copies the binaries as linked; symbol_level=0 still leaves
    # the symbol tables. Upstream CEF ships them stripped, and so does Roves.
    for name in sorted(os.listdir(target)):
      path = os.path.join(target, name)
      if os.path.isfile(path) and (name == 'chrome-sandbox' or '.so' in name):
        subprocess.check_call(['strip', '--strip-unneeded', path])
        log('stripped %s (%d bytes)' % (name, os.path.getsize(path)))

  # cef_binary_<cef version>+g<hash>+chromium-<version>_<platform>_minimal; the
  # CEF version comes from the branch, e.g. 154.0.80-package.3679 on a CI
  # branch, so it is matched loosely (only the Chromium version is used).
  m = re.match(r'cef_binary_([^+]+)\+[^+]+\+chromium-([\d.]+)_',
               os.path.basename(distrib_dir))
  if not m:
    sys.exit('unexpected distribution name: %s' % distrib_dir)
  roves = tag.split('-roves.', 1)[1] if '-roves.' in tag else '0'
  # cef-rs only accepts a CEF version <= the one its bindings were generated
  # for (154.0.34), so the upstream CEF version is kept and the Roves build
  # number goes after it.
  name = 'cef_binary_154.0.34+roves.%s+chromium-%s' % (roves, m.group(2))
  with open(os.path.join(target, 'archive.json'), 'w', encoding='utf-8') as f:
    json.dump({'type': 'minimal', 'name': name, 'sha1': ''}, f, indent=2)
  log('built CEF %s, published as %s' % (m.group(1), name))
  return target, name


# Files CefInitialize needs in the macOS framework's Resources: the shared
# resource packs and the en-US locale, which macOS keeps in en.lproj
# (locales_as_apple_outputs, ui/base/resource/resource_bundle_mac.mm).
MAC_FRAMEWORK_RESOURCES = (
    'icudtl.dat',
    'resources.pak',
    'chrome_100_percent.pak',
    'chrome_200_percent.pak',
    'en.lproj/locale.pak',
)


def check_mac_framework(folder):
  """Fail if the staged framework lacks the resource packs or en-US locale:
  roves-build dry run 48996649648 shipped a framework without them and
  CefInitialize failed at startup."""
  resources = os.path.join(folder, 'Chromium Embedded Framework.framework',
                           'Resources')
  missing = [name for name in MAC_FRAMEWORK_RESOURCES
             if not os.path.isfile(os.path.join(resources, name))]
  if missing:
    sys.exit('the framework in %s lacks %s' % (folder, ', '.join(missing)))
  log('framework resources present: %s' % ', '.join(MAC_FRAMEWORK_RESOURCES))


def archive_dir(folder, path):
  """Zip on Windows; tar.gz elsewhere, which keeps the executable bits and the
  framework symlinks that zipfile would lose."""
  if path.endswith('.zip'):
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
      for dp, _, files in os.walk(folder):
        for f in files:
          full = os.path.join(dp, f)
          z.write(full, os.path.relpath(full, os.path.dirname(folder)))
  else:
    with tarfile.open(path, 'w:gz') as t:
      t.add(folder, os.path.basename(folder))
  h = hashlib.sha256()
  with open(path, 'rb') as f:
    for chunk in iter(lambda: f.read(1 << 20), b''):
      h.update(chunk)
  return h.hexdigest()


def smoke_headless(executable):
  """Check loopback, script execution, persistent storage, and frame capture."""
  page = b"""<!doctype html><meta charset=utf-8><title>starting</title>
<style>body { background: #080; }</style>
<script>
document.title = localStorage.getItem('roves-smoke') || 'first-launch';
localStorage.setItem('roves-smoke', 'storage-restored');
</script>"""

  class Handler(http.server.BaseHTTPRequestHandler):

    def do_GET(self):
      self.send_response(200)
      self.send_header('Content-Type', 'text/html; charset=utf-8')
      self.send_header('Content-Length', str(len(page)))
      self.end_headers()
      self.wfile.write(page)

  with http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
    worker = threading.Thread(target=server.serve_forever)
    worker.start()
    try:
      url = 'http://127.0.0.1:%d/' % server.server_port
      with tempfile.TemporaryDirectory() as temp_dir:
        profile = os.path.join(temp_dir, 'profile')
        command = [executable, '--user-data-dir=' + profile]
        for marker in ('first-launch', 'storage-restored'):
          dom = subprocess.check_output(command + ['--dump-dom', url],
                                        text=True, timeout=60)
          if '<title>%s</title>' % marker not in dom:
            raise RuntimeError('Headless DOM did not contain %s' % marker)
        screenshot = os.path.join(temp_dir, 'frame.png')
        subprocess.check_call(
            command + ['--window-size=320,240', '--force-device-scale-factor=1',
                       '--screenshot=' + screenshot, url], timeout=60)
        with open(screenshot, 'rb') as frame:
          header = frame.read(24)
        if (header[:8] != bytes.fromhex('89504e470d0a1a0a') or
            header[12:16] != b'IHDR' or
            int.from_bytes(header[16:20], 'big') != 320 or
            int.from_bytes(header[20:24], 'big') != 240):
          raise RuntimeError('Headless did not produce the expected PNG frame')
    finally:
      server.shutdown()
      worker.join()


def package_bootstrap_reference(src, out_dir, destination, env):
  """Stage the executable and its GN-declared runtime dependencies."""
  gn = os.path.join(src, 'buildtools', GN_HOST_DIR, 'gn' + EXE)
  output = subprocess.check_output(
      [gn, 'desc', out_dir, '//headless:headless_shell', 'runtime_deps'],
      cwd=src, env=env, text=True)
  files = {os.path.normpath(line) for line in output.splitlines() if line}
  if 'headless_shell.exe' not in files:
    raise RuntimeError('GN runtime dependencies omit headless_shell.exe')
  # --dump-dom/--screenshot load their page from this pak, which upstream
  # declares as data only for headless_browsertests, not for headless_shell.
  files.add('headless_command_resources.pak')
  os.makedirs(destination)
  for relative in sorted(files):
    if relative.lower().endswith('.pdb'):
      continue
    source = os.path.abspath(os.path.join(out_dir, relative))
    if os.path.commonpath([source, out_dir]) != out_dir:
      raise RuntimeError('Runtime dependency outside build output: ' + relative)
    target = os.path.join(destination, relative)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(source, target)


def stage_objects(out_dir, destination, objects):
  os.makedirs(destination)
  for relative in objects:
    target = os.path.join(destination, relative)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(os.path.join(out_dir, relative), target)


def use_prebuilt_objects(out_dir, objects):
  """Remove producer edges for files restored from this run's artifacts."""
  remaining = set(objects)
  for root, _, files in os.walk(out_dir):
    for filename in files:
      if not filename.endswith('.ninja'):
        continue
      path = os.path.join(root, filename)
      # surrogateescape: some generated Ninja files are not UTF-8 (Linux), and
      # their bytes must be written back unchanged.
      with open(path, encoding='utf-8', errors='surrogateescape',
                newline='') as source:
        original = source.readlines()
      lines = []
      skip_bindings = False
      for line in original:
        if skip_bindings and line.startswith((' ', '\t')):
          continue
        skip_bindings = False
        if line.startswith('build '):
          outputs, _, _ = line[6:].partition(': ')
          outputs = outputs.removeprefix('./')
          if outputs in remaining:
            if line.rstrip().endswith('$'):
              raise RuntimeError('Unexpected continued object edge: ' + outputs)
            remaining.remove(outputs)
            skip_bindings = True
            continue
        lines.append(line)
      if len(lines) != len(original):
        with open(path, 'w', encoding='utf-8', errors='surrogateescape',
                  newline='') as target:
          target.writelines(lines)
  if remaining:
    raise RuntimeError('Missing Ninja producer edges for %d objects: %s' %
                       (len(remaining), ', '.join(sorted(remaining)[:5])))


def run_bootstrap_reference(work_dir, destination, force_clean,
                            shard=None, prebuilt=None):
  """Build and stage Chromium's standalone Windows embedder."""
  start = time.monotonic()
  src, env = prepare_verify(work_dir, force_clean)
  out_dir = os.path.join(src, 'out', OUT_CONFIG)
  check_browser_graph(out_dir, '//headless:headless_shell', src=src, env=env)
  if shard or prebuilt:
    objects = ninja_object_inputs(src, out_dir, env, 'headless_shell')
    if not objects or any(not re.fullmatch(r'[A-Za-z0-9_./+-]+', path)
                          or '..' in path.split('/') or path.startswith('/')
                          for path in objects):
      raise RuntimeError('Invalid Headless object manifest')
  if shard:
    index, count = shard
    start = len(objects) * (index - 1) // count
    end = len(objects) * index // count
    selected = objects[start:end]
    log('Headless shard %d/%d: %d objects' % (index, count, len(selected)))
    compile_object_targets(src, out_dir, env, selected)
    stage_objects(out_dir, destination, selected)
    return

  ninja = os.path.join(src, 'third_party', 'ninja', 'ninja' + EXE)
  command = [ninja, '-C', out_dir]
  if prebuilt:
    for relative in objects:
      target = os.path.join(out_dir, relative)
      os.makedirs(os.path.dirname(target), exist_ok=True)
      shutil.copy2(os.path.join(prebuilt, relative), target)
    use_prebuilt_objects(out_dir, objects)
    with open(os.path.join(out_dir, 'roves_link.ninja'), 'w', newline='\n') as f:
      f.write('include build.ninja\n')
    command += ['-f', 'roves_link.ninja']
  run_ninja_reporting(command + ['headless_shell'], src, env)
  package_bootstrap_reference(src, out_dir, destination, env)
  log('Headless reference built and staged in %.1f minutes' %
      ((time.monotonic() - start) / 60))


# Ninja targets of the minimal distribution (make_distrib.py --minimal): libcef
# with its runtime files, and on Windows the bootstrap executables. cefsimple is
# the target automate-git.py builds; it pulls in libcef and its data. On macOS
# make_distrib copies the framework out of cefclient.app; on Linux it also
# ships chrome-sandbox.
PACKAGE_TARGETS = {
    'windows': ('cefsimple', 'bootstrap', 'bootstrapc'),
    'linux': ('cefsimple', 'chrome_sandbox'),
    'mac': ('cefclient',),
}.get(PLATFORM, ())


def package_objects(src, out_dir, env):
  objects = ninja_object_inputs(src, out_dir, env, *PACKAGE_TARGETS)
  if not objects or any(not re.fullmatch(r'[A-Za-z0-9_./+-]+', path)
                        or '..' in path.split('/') or path.startswith('/')
                        for path in objects):
    raise RuntimeError('Invalid object manifest')
  return objects


def run_package_shard(work_dir, index, count, destination, force_clean):
  """Compile shard `index` of `count` of the distribution's object files and
  copy them to `destination`, for run_package_link on another runner."""
  src, env = prepare_verify(work_dir, force_clean, package=True)
  out_dir = os.path.join(src, 'out', OUT_CONFIG)
  objects = package_objects(src, out_dir, env)
  mine = shard_objects(objects, index, count)
  log('distribution objects: %d; shard %d/%d: %d' % (len(objects), index,
                                                     count, len(mine)))
  compile_object_targets(src, out_dir, env, mine)
  stage_objects(out_dir, destination, mine)


def explain_missing_inputs(src, out_dir, env):
  ninja = os.path.join(src, 'third_party', 'ninja', 'ninja' + EXE)
  gn = os.path.join(src, 'buildtools', GN_HOST_DIR, 'gn' + EXE)
  dry = subprocess.run([ninja, '-C', out_dir, '-n'] + list(PACKAGE_TARGETS),
                       cwd=src, env=env, capture_output=True, text=True,
                       errors='replace')
  m = re.search(r"'([^']+)', needed by '([^']+)', missing", dry.stdout +
                dry.stderr)
  if not m:
    return
  # The BUILD.gn closest to the missing file names the target (directory
  # label) that copies or reads it; ask gn how each package target reaches it.
  path = os.path.relpath(os.path.normpath(os.path.join(out_dir, m.group(1))),
                         src)
  path = os.path.dirname(path)
  while path and not os.path.isfile(os.path.join(src, path, 'BUILD.gn')):
    path = os.path.dirname(path)
  directory = '//' + path.replace('\\', '/')
  for target in PACKAGE_TARGETS:
    for label in ('//cef:%s' % target, '//sandbox/linux:%s' % target):
      out = subprocess.run([gn, 'path', '--with-data', out_dir, label, directory],
                           cwd=src, env=env, capture_output=True, text=True,
                           errors='replace')
      if out.stdout.strip():
        print('::error::%s reaches %s (missing %s):%%0A%s' %
              (label, directory, m.group(1),
               '%0A'.join(out.stdout.strip().splitlines()[:40])))


def run_package_link(work_dir, prebuilt, force_clean, recompile=''):
  """Link the distribution from the shards' objects and make the minimal
  binary distribution (make_distrib.py), without archive or docs. Only the
  steps that are not object compiles run here: Rust crates, resources, the
  V8 context snapshot and the links."""
  start = time.monotonic()
  src, env = prepare_verify(work_dir, force_clean, package=True)
  out_dir = os.path.join(src, 'out', OUT_CONFIG)
  objects = package_objects(src, out_dir, env)
  if recompile:
    # Relink of an earlier run after changing a few sources: their objects
    # keep their Ninja edges and are compiled here.
    again = [o for o in objects if re.search(recompile, o)]
    if not again:
      raise RuntimeError('--recompile matches no object: ' + recompile)
    log('compiled again: ' + ', '.join(again))
    objects = [o for o in objects if o not in set(again)]
  missing = [o for o in objects if not os.path.isfile(os.path.join(prebuilt, o))]
  if missing:
    raise RuntimeError('%d objects missing from the shards: %s' %
                       (len(missing), ', '.join(missing[:5])))
  for relative in objects:
    target = os.path.join(out_dir, relative)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(os.path.join(prebuilt, relative), target)
  use_prebuilt_objects(out_dir, objects)
  # ThinLTO: the code an earlier, interrupted link already generated.
  cache = os.environ.get('ROVES_THINLTO_CACHE')
  if cache and os.path.isdir(cache):
    log('ThinLTO cache: %d files of an earlier link' % len(os.listdir(cache)))
    shutil.move(cache, os.path.join(out_dir, 'thinlto-cache'))
  ninja = os.path.join(src, 'third_party', 'ninja', 'ninja' + EXE)
  if IS_WIN:
    # lld-link appends the _LINK_ environment variable to its command line:
    # report every undefined symbol, not only the first 20, since a GN arg
    # that compiles may still leave callers without definitions.
    env = dict(env, _LINK_='/errorlimit:0')
  try:
    run_ninja_reporting([ninja, '-C', out_dir] + list(PACKAGE_TARGETS), src,
                        env)
  except subprocess.CalledProcessError:
    # A missing source file usually comes from a dependency the Roves DEPS
    # changes did not expect: print how each package target reaches the
    # first missing one.
    explain_missing_inputs(src, out_dir, env)
    raise
  log('linked in %.1f minutes' % ((time.monotonic() - start) / 60))

  distrib = os.path.join(src, 'cef', 'binary_distrib')
  if os.path.exists(distrib):
    shutil.rmtree(distrib)
  subprocess.check_call([
      sys.executable, 'make_distrib.py', '--output-dir=%s' % distrib,
      '--allow-partial', '--ninja-build', '--%s-build' % ARCH, '--minimal',
      '--no-docs', '--no-archive', '--no-symbols'
  ], cwd=os.path.join(src, 'cef', 'tools'), env=env)


def check_browser_graph(out_dir, target, src=None, env=None):
  """Fail if a generated target builds any part of //chrome/browser."""
  src = src or os.path.dirname(ROOT)
  gn = os.path.join(src, 'buildtools', GN_HOST_DIR, 'gn' + EXE)
  output = subprocess.check_output(
      [gn, 'desc', os.path.abspath(out_dir), target, 'deps', '--all'],
      cwd=src, env=env if env is not None else build_env(official=False),
      text=True)
  forbidden = sorted({
      line.strip() for line in output.splitlines()
      if re.match(r'^//chrome/browser(?:[/:]|$)', line.strip())
  })
  if forbidden:
    for label in forbidden[:20]:
      log(label)
    sys.exit('%s has %d //chrome/browser dependencies' %
             (target, len(forbidden)))
  log('%s has no //chrome/browser dependencies' % target)


def main():
  parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
  parser.add_argument('--work-dir',
                      default=os.environ.get('ROVES_CEF_WORK_DIR',
                                             r'C:\roves-cef-build'),
                      help='Checkout and build folder (~100 GB). It is kept '
                      'between runs so later builds are incremental.')
  parser.add_argument('--dev',
                      action='store_true',
                      help='Non-official build: faster and lighter to build, '
                      'slower at runtime. Not for releases.')
  parser.add_argument('--force-clean',
                      action='store_true',
                      help='Delete the previous checkout and build first.')
  parser.add_argument('--verify',
                      metavar='TARGETS',
                      help='Comma-separated ninja targets to compile instead '
                      'of a full build (e.g. libcef_static). No distribution '
                      'is made.')
  parser.add_argument('--shard',
                      metavar='I/N',
                      help='Compile shard I of N of the libcef object files '
                      '(no linking, no distribution). Used by '
                      'roves-verify.yml to spread the build over runners.')
  parser.add_argument('--check-browser-graph', metavar='OUT_DIR',
                      help='Check a generated GN graph for dependencies on '
                      '//chrome/browser without building.')
  parser.add_argument('--graph-target', default='//cef:libcef',
                      help='GN label to audit (default: //cef:libcef).')
  parser.add_argument('--bootstrap-reference', metavar='DESTINATION',
                      help='Build and stage standalone Chromium Headless.')
  headless_inputs = parser.add_mutually_exclusive_group()
  headless_inputs.add_argument('--headless-shard', metavar='I/N',
                               help='Compile one Headless object shard.')
  headless_inputs.add_argument('--headless-objects', metavar='DIR',
                               help='Link using objects from all shards.')
  package_inputs = parser.add_mutually_exclusive_group()
  package_inputs.add_argument('--package-shard', metavar='I/N',
                              help='Compile shard I of N of the distribution '
                              'objects into --package-objects-out.')
  package_inputs.add_argument('--package-objects', metavar='DIR',
                              help='Link the distribution from the objects of '
                              'all shards and make the cef-rs zip.')
  parser.add_argument('--recompile', metavar='REGEX', default='',
                      help='With --package-objects: compile the matching '
                      'objects here instead of taking them from DIR.')
  parser.add_argument('--package-objects-out', metavar='DIR',
                      default='package-objects',
                      help='Where --package-shard copies its objects.')
  parser.add_argument('--package-suffix', default='',
                      help='Appended to the zip name (e.g. _content).')
  parser.add_argument('--smoke-bootstrap-reference', metavar='EXE',
                      help='Smoke-test an already built Headless executable.')
  args = parser.parse_args()

  if PLATFORM is None:
    sys.exit('Unsupported platform: %s' % sys.platform)
  if args.check_browser_graph:
    check_browser_graph(args.check_browser_graph, args.graph_target)
    return
  if args.smoke_bootstrap_reference:
    smoke_headless(os.path.abspath(args.smoke_bootstrap_reference))
    log('Headless reference passed the smoke test')
    return
  if IS_WIN:
    check_windows_sdk()
  work_dir = os.path.abspath(args.work_dir)
  os.makedirs(work_dir, exist_ok=True)
  tag = chromium_tag()
  log('CEF %s, Chromium %s, work dir %s' % (git('rev-parse', '--short', 'HEAD'),
                                           tag, work_dir))

  if args.bootstrap_reference:
    shard = None
    if args.headless_shard:
      match = re.fullmatch(r'([1-9]\d*)/([1-9]\d*)', args.headless_shard)
      if not match or int(match[1]) > int(match[2]):
        parser.error('--headless-shard expects I/N with 1 <= I <= N')
      shard = (int(match[1]), int(match[2]))
    run_bootstrap_reference(work_dir,
                            os.path.abspath(args.bootstrap_reference),
                            args.force_clean, shard, args.headless_objects)
    return

  if args.package_shard:
    match = re.fullmatch(r'([1-9]\d*)/([1-9]\d*)', args.package_shard)
    if not match or int(match[1]) > int(match[2]):
      parser.error('--package-shard expects I/N with 1 <= I <= N')
    run_package_shard(work_dir, int(match[1]), int(match[2]),
                      os.path.abspath(args.package_objects_out),
                      args.force_clean)
    return

  if args.shard:
    index, count = (int(n) for n in args.shard.split('/'))
    if not 1 <= index <= count:
      sys.exit('--shard expects I/N with 1 <= I <= N')
    run_verify_shard(work_dir, index, count, force_clean=args.force_clean)
    return

  if args.verify:
    targets = [t.strip() for t in args.verify.split(',') if t.strip()]
    run_verify(work_dir, targets, force_clean=args.force_clean)
    return

  if args.package_objects:
    run_package_link(work_dir, os.path.abspath(args.package_objects),
                     args.force_clean, args.recompile)
  else:
    run_automate(work_dir, official=not args.dev,
                 force_clean=args.force_clean)

  out_dir = os.path.join(work_dir, 'out')
  os.makedirs(out_dir, exist_ok=True)
  target, name = cef_rs_layout(find_distrib(work_dir), out_dir, tag)
  if PLATFORM == 'mac':
    check_mac_framework(target)
  zip_path = os.path.join(
      out_dir, name + args.package_suffix + CEF_RS_DIR[len('cef'):] +
      ('.zip' if IS_WIN else '.tar.gz'))
  digest = archive_dir(target, zip_path)
  log('CEF_PATH folder: %s' % target)
  log('zip: %s (sha256 %s)' % (zip_path, digest))
  github_output = os.environ.get('GITHUB_OUTPUT')
  if github_output:
    with open(github_output, 'a', encoding='utf-8') as f:
      f.write('zip=%s\nname=%s\n' % (zip_path, name))


if __name__ == '__main__':
  main()
