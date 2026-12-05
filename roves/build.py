#!/usr/bin/env python3
"""Build the Roves CEF distribution for Windows x64.

Wraps tools/automate/automate-git.py with the options Roves needs:

- CEF from the Roves fork, at the commit this script is run from;
- Chromium from the Roves fork, at the tag in CHROMIUM_BUILD_COMPATIBILITY.txt,
  without git history;
- Release x64 only, `cefsimple` as the build target (no cefclient, no tests),
  minimal distribution only, no docs;
- fewer debug symbols to keep link memory and disk use down.

The result is a folder laid out the way cef-rs (cef-dll-sys) expects for
CEF_PATH, plus a zip of it, in <work-dir>/out.

Usage (from the CEF checkout): python roves/build.py [--work-dir D:\\cef-build]
See roves/README.md for the machine requirements.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile

CEF_URL = 'https://github.com/DRincs-Productions/cef.git'
CHROMIUM_URL = 'https://github.com/DRincs-Productions/chromium.git'
CEF_BRANCH = '8037'
WINDOWS_SDK = '10.0.28000.0'
CEF_RS_DIR = 'cef_windows_x86_64'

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
  extra = os.environ.get('GN_DEFINES', '').strip()
  return ' '.join(defines + ([extra] if extra else []))


def build_env(official, symbols=True):
  env = dict(os.environ)
  env['DEPOT_TOOLS_WIN_TOOLCHAIN'] = '0'
  env['GN_DEFINES'] = gn_defines(official, symbols)
  # automate-git creates its own .gclient; keep it from prompting.
  env.setdefault('GCLIENT_SUPPRESS_GIT_VERSION_WARNING', '1')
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
      '--x64-build',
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


def prepare_verify(work_dir, force_clean):
  """Sync, apply the CEF patches and run gn gen, without building.

  Returns (src dir, environment with depot_tools on PATH).
  """
  env = build_env(official=False, symbols=False)
  # Compile checks do not need the generated Blink context snapshot.
  env['GN_DEFINES'] += ' use_v8_context_snapshot=false roves_compile_only=true'
  cmd = automate_cmd(work_dir, force_clean) + ['--no-build', '--no-distrib']
  log(' '.join(cmd))
  subprocess.check_call(cmd, env=env)

  src = os.path.join(work_dir, 'chromium', 'src')
  env['PATH'] = os.path.join(work_dir, 'depot_tools') + os.pathsep + env['PATH']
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
      os.path.join(work_dir, 'depot_tools', 'autoninja.bat'), '-C',
      os.path.join('out', 'Release_GN_x64')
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
  out = os.path.join(src, 'out', 'Release_GN_x64')
  ninja_exe = os.path.join(src, 'third_party', 'ninja', 'ninja.exe')
  inputs = subprocess.check_output([ninja_exe, '-C', out, '-t', 'inputs',
                                    'libcef'],
                                   cwd=src,
                                   env=env,
                                   text=True)
  objects = [l.strip() for l in inputs.splitlines() if l.strip().endswith('.obj')]
  mine = shard_objects(objects, index, count)
  log('libcef objects: %d; shard %d/%d: %d' % (len(objects), index, count,
                                               len(mine)))
  # Ninja escapes '$', ' ' and ':' in paths with '$'.
  escaped = [
      '    ' + o.replace('$', '$$').replace(' ', '$ ').replace(':', '$:')
      for o in mine
  ]
  with open(os.path.join(out, 'roves_shard.ninja'), 'w', newline='\n') as f:
    f.write('include build.ninja\n')
    f.write('build roves_shard: phony $\n')
    f.write(' $\n'.join(escaped))
    f.write('\n')
  ninja = [
      ninja_exe, '-C', out, '-f', 'roves_shard.ninja',
      '-j', str((os.cpu_count() or 2) + 2), 'roves_shard'
  ]
  log(' '.join(ninja))
  run_ninja_reporting(ninja, src, env)
  log('compiled shard %d/%d (%d objects)' % (index, count, len(mine)))


def find_distrib(work_dir):
  distrib = os.path.join(work_dir, 'chromium', 'src', 'cef', 'binary_distrib')
  dirs = [
      os.path.join(distrib, d)
      for d in os.listdir(distrib)
      if d.startswith('cef_binary_') and d.endswith('_windows64_minimal') and
      os.path.isdir(os.path.join(distrib, d))
  ]
  if len(dirs) != 1:
    sys.exit('expected one *_windows64_minimal folder in %s, found %s' %
             (distrib, dirs))
  return dirs[0]


def cef_rs_layout(distrib_dir, out_dir, tag):
  """Lay the distribution out as cef-rs extracts its archives
  (download-cef extract_target_archive), with an archive.json that names our
  build: the CEF/Chromium versions are kept and the Roves build is added."""
  target = os.path.join(out_dir, CEF_RS_DIR)
  if os.path.exists(target):
    shutil.rmtree(target)
  shutil.copytree(os.path.join(distrib_dir, 'Release'), target)
  for name in os.listdir(os.path.join(distrib_dir, 'Resources')):
    src = os.path.join(distrib_dir, 'Resources', name)
    dst = os.path.join(target, name)
    (shutil.copytree if os.path.isdir(src) else shutil.copy2)(src, dst)
  for name in ('CMakeLists.txt', 'cmake', 'include', 'libcef_dll',
               'CREDITS.html'):
    src = os.path.join(distrib_dir, name)
    (shutil.copytree if os.path.isdir(src) else shutil.copy2)(
        src, os.path.join(target, name))

  # cef_binary_<cef version>+g<hash>+chromium-<version>_windows64_minimal
  m = re.match(r'cef_binary_(\d+\.\d+\.\d+)\+[^+]+\+chromium-([\d.]+)_',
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


def zip_dir(folder, zip_path):
  with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_DEFLATED) as z:
    for dp, _, files in os.walk(folder):
      for f in files:
        full = os.path.join(dp, f)
        z.write(full, os.path.relpath(full, os.path.dirname(folder)))
  h = hashlib.sha256()
  with open(zip_path, 'rb') as f:
    for chunk in iter(lambda: f.read(1 << 20), b''):
      h.update(chunk)
  return h.hexdigest()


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
  args = parser.parse_args()

  if sys.platform != 'win32':
    sys.exit('This script builds the Windows distribution only.')
  check_windows_sdk()
  work_dir = os.path.abspath(args.work_dir)
  os.makedirs(work_dir, exist_ok=True)
  tag = chromium_tag()
  log('CEF %s, Chromium %s, work dir %s' % (git('rev-parse', '--short', 'HEAD'),
                                           tag, work_dir))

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

  run_automate(work_dir, official=not args.dev, force_clean=args.force_clean)

  out_dir = os.path.join(work_dir, 'out')
  os.makedirs(out_dir, exist_ok=True)
  target, name = cef_rs_layout(find_distrib(work_dir), out_dir, tag)
  zip_path = os.path.join(out_dir, name + '_windows_x86_64.zip')
  digest = zip_dir(target, zip_path)
  log('CEF_PATH folder: %s' % target)
  log('zip: %s (sha256 %s)' % (zip_path, digest))
  github_output = os.environ.get('GITHUB_OUTPUT')
  if github_output:
    with open(github_output, 'a', encoding='utf-8') as f:
      f.write('zip=%s\nname=%s\n' % (zip_path, name))


if __name__ == '__main__':
  main()
