"""Builds the browser version into build-web/site (index.html and its files).

  python tools/build_web.py [--debug] [--maps ruins_courtyard ...]

Uses the Emscripten compiler from EMSDK_ROOT, or the one inside an installed Unity WebGL module (read only: its
cache and settings are kept in build-web).
"""
import argparse, concurrent.futures as cf, glob, gzip, json, os, re, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'build-web'
ap = argparse.ArgumentParser()
ap.add_argument('--debug', action='store_true')
ap.add_argument('--names', action='store_true', help='keep function names, for a profiler')
args = ap.parse_args()

def toolchain():
    roots = [os.environ.get('EMSDK_ROOT', '')] + sorted(glob.glob(
        'C:/Program Files/Unity/Hub/Editor/*/Editor/Data/PlaybackEngines/WebGLSupport/BuildTools/Emscripten'), reverse=True)
    for r in roots:
        if r and Path(r, 'emscripten', 'emcc.py').exists(): return Path(r)
    sys.exit('Emscripten not found: set EMSDK_ROOT or install the WebGL module of a Unity version.')

em = toolchain()
OUT.mkdir(exist_ok=True)
(OUT / 'emscripten.cfg').write_text(
    f"LLVM_ROOT = r'{em / 'llvm'}'\nBINARYEN_ROOT = r'{em / 'binaryen'}'\nNODE_JS = r'{next((em / 'node').rglob('node.exe'))}'\n"
    f"CACHE = r'{OUT / 'cache'}'\n")
env = dict(os.environ, EM_CONFIG=str(OUT / 'emscripten.cfg'), EM_CACHE=str(OUT / 'cache'), PYTHONUTF8='1')
for k in ('EMSDK', 'EMSDK_NODE', 'EMSDK_PYTHON'): env.pop(k, None)
PY = str(next((em / 'python').rglob('python.exe')))
EMCC = [PY, '-E', str(em / 'emscripten' / 'em++.py')]

version = re.search(r'project\(Aftertrace VERSION ([\d.]+)', (ROOT / 'CMakeLists.txt').read_text()).group(1)
SKIP = {'core/Log.cpp', 'core/Paths.cpp', 'net/Discovery.cpp', 'net/NetSystem.cpp', 'audio/Audio.cpp'}
sources = [p for d in ('core', 'sim', 'net', 'asset', 'audio', 'game', 'web') for p in sorted((ROOT / 'src' / d).glob('*.cpp'))
           if f'{d}/{p.name}' not in SKIP]
sources += [ROOT / 'third_party' / 'imgui' / f for f in ('imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp')]

opt = ['-O1', '-g2'] if args.debug else ['-O3', '-msimd128']
flags = opt + ['-std=c++20', '-fno-rtti', '-D_XM_NO_INTRINSICS_', '-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS', '-DNDEBUG',
               f'-DAT_VERSION_STRING="{version}"', '-Wno-unknown-pragmas', '-Wno-defaulted-function-deleted'] + [
    f'-I{ROOT / d}' for d in ('src/web/compat', 'src', 'third_party/directxmath', 'third_party/imgui', 'third_party/enet/include')]
obj = OUT / ('obj-debug' if args.debug else 'obj')
obj.mkdir(exist_ok=True)
stamp = obj / 'flags.txt'
fresh = stamp.exists() and stamp.read_text() == ' '.join(flags)

def newest_dep(o):
    d = o.with_suffix('.d')
    if not (fresh and o.exists() and d.exists()): return True
    deps = [x.replace('\\ ', ' ') for x in re.findall(r'(?:\\ |[^\s\\]|\\(?!\s))+', d.read_text().split(':', 1)[1].replace('\\\n', ' '))]
    t = o.stat().st_mtime
    return any(not os.path.exists(x) or os.path.getmtime(x) > t for x in deps)

def compile_one(src):
    o = obj / (src.parent.name + '_' + src.stem + '.o')
    if not newest_dep(o): return o, ''
    r = subprocess.run(EMCC + flags + ['-MMD', '-c', str(src), '-o', str(o)], env=env, capture_output=True, text=True)
    return (o if r.returncode == 0 else None), r.stderr

if not (OUT / 'cache').exists():  # the system headers must be there before compiling in parallel
    (OUT / 'probe.cpp').write_text('int main() { return 0; }\n')
    subprocess.run(EMCC + [str(OUT / 'probe.cpp'), '-o', str(OUT / 'probe.js')], env=env)
failed = False
objects = []
with cf.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 1)) as pool:
    for src, (o, err) in zip(sources, pool.map(compile_one, sources)):
        lines = [l for l in err.splitlines() if ' error: ' in l or ' warning: ' in l]
        if lines: print(f'--- {src.name}\n' + '\n'.join(lines[:12]))
        if o: objects.append(str(o))
        else: failed = True
if failed: sys.exit('compile failed')
stamp.write_text(' '.join(flags))

# The page starts with what the first match needs; the rest follows while the player is busy ("packs").
START_MAP, START_OUTFITS = 'ruins_courtyard', ('Spacesuit', 'Casual_Hoodie', 'Suit')  # the free ones in sim/Progress.cpp
A = ROOT / 'assets'
data = OUT / 'data' / 'assets'
if data.exists(): shutil.rmtree(data)
def kit_of(m): return re.search(r'^kit\s+(\S+)', (A / 'maps' / f'{m}.map').read_text(encoding='utf-8'), re.M).group(1)
def files_of_map(m): return [p for p in sorted((A / 'models' / kit_of(m)).rglob('*')) if p.is_file()] + [A / 'maps' / f'{m}.map']  # map last
outfits = A / 'models' / 'characters' / 'outfits'
start = files_of_map(START_MAP) + [p for d in ('config', 'audio', 'models/guns', 'models/pickups') for p in (A / d).rglob('*') if p.is_file()]
start += [p for p in (A / 'models' / 'characters').glob('*') if p.is_file()] + [outfits / f'{o}.gltf' for o in START_OUTFITS]
for p in start:
    q = data / p.relative_to(A); q.parent.mkdir(parents=True, exist_ok=True); shutil.copy(p, q)
shutil.copytree(ROOT / 'web' / 'fonts', data / 'fonts')
packs = {'station': files_of_map('station_core'), 'rooftops': files_of_map('neon_rooftops'),
         'characters': [p for p in sorted(outfits.glob('*.gltf')) if p.stem not in START_OUTFITS]}

site = OUT / 'site'
if site.exists(): shutil.rmtree(site)
site.mkdir()
# Packs the data and writes the script that loads it (called directly: Unity's .bat wrapper prints into the result).
r = subprocess.run([PY, '-E', str(em / 'emscripten' / 'tools' / 'file_packager.py'), str(site / 'index.data'), '--preload', f'{data}@/assets',
                    f'--js-output={OUT / "data.js"}', '--no-node'], env=env, capture_output=True, text=True, cwd=site)
if r.returncode: sys.exit(r.stderr)
for name, files in packs.items():  # [length of the list][list as JSON][file contents one after another]
    index = json.dumps([[p.relative_to(ROOT).as_posix(), p.stat().st_size] for p in files]).encode()
    (site / f'{name}.pack').write_bytes(len(index).to_bytes(4, 'little') + index + b''.join(p.read_bytes() for p in files))
link = opt + ['-o', str(site / 'index.js'), '--pre-js', str(OUT / 'data.js'),
              '-sMIN_WEBGL_VERSION=2', '-sMAX_WEBGL_VERSION=2', '-sALLOW_MEMORY_GROWTH=1', '-sINITIAL_MEMORY=268435456',
              '-sSTACK_SIZE=1048576', '-sENVIRONMENT=web', '-sEXIT_RUNTIME=0', '-sFORCE_FILESYSTEM=1', '-sEXPORTED_RUNTIME_METHODS=FS',
              '-sASSERTIONS=' + ('2' if args.debug else '0')]
if args.names: link.append('--profiling-funcs')
r = subprocess.run(EMCC + objects + link, env=env, capture_output=True, text=True)
print(r.stderr.strip()[:4000])
if r.returncode: sys.exit('link failed')
(site / 'index.html').write_text((ROOT / 'web' / 'shell.html').read_text(encoding='utf-8').replace(
    '{{{ SCRIPT }}}', '<script src="index.js"></script>'), encoding='utf-8')
total = 0
for f in sorted(site.iterdir()):
    z = len(gzip.compress(f.read_bytes(), 9)); total += z
    print(f'{f.name:14s} {f.stat().st_size / 1e6:7.2f} MB   compressed {z / 1e6:6.2f} MB')
later = sum(len(gzip.compress((site / f'{n}.pack').read_bytes(), 9)) for n in packs)
print(f'before playing {(total - later) / 1e6:.2f} MB, everything {total / 1e6:.2f} MB (gzip)')
