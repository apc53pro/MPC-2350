"""Profile every area of MC10 in one command and rank the hotspots.

Builds the current source (or takes an image + map), then runs each scenario
in its own emulator process, in parallel, on its own copy of the game files:

  load     world select -> first gameplay frame            (one-shot, s)
  play     standing gameplay frames                         (per frame, ms)
  turn     gameplay frames while turning 15 degrees/frame   (per frame, ms)
  stream   flying over saved chunks while they load         (per frame, ms)
  newland  the same over terrain that is generated          (per frame, ms)
  menus    title, options, worlds, pause, inventory redraws (per redraw, ms)
  editing  a block broken every 6 frames                    (per frame, ms)
  edit     break / place / torch: the results are right      (checks)

Every SD call is charged --file-call-ms (the firmware opens, seeks and
closes per call; ~10 ms measured on the board in Build 52) and data moves at
~2 MB/s. CPU uses the harness clock model (3 CPI PSRAM, 1.3 CPI SRAM at
375 MHz). GPU render time is not modelled; bytes sent to the GPU are listed.

Writes <work>/report.md and <work>/report.json. With --baseline OLD.json the
report shows the change of every metric against an earlier run.

    set PYTHONPATH=<MPC-2350_Firmware>/build/mmbasic-gpu/python
    python profile_all.py --work W [--baseline W0/report.json] [--only play,menus]
"""
import argparse, collections, concurrent.futures, json, os, re, shutil, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[5] / 'Compiler_For_NARM' / 'tools'))
import narm_image

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]
COMPILER = PROJECT.parents[2] / 'Compiler_For_NARM' / 'narmcc.exe'
# The firmware's fast-SRAM pool (NARM_FAST_SRAM_BYTES in native_runtime.h).
_rt = (PROJECT.parents[1] / 'native_runtime.h').read_text(errors='replace')
_m = re.search(r'define NARM_FAST_SRAM_BYTES \((\d+)u \* 1024u\)', _rt)
FAST_SRAM = int(_m.group(1)) * 1024 if _m else 364 * 1024
# PSRAM arena of the firmware loader: the data section (with bss), the heap
# and PSRAM code come from it; flash code and rodata are installed in flash
# and the stack takes SRAM (native_runtime.cpp).
_a = re.search(r'NARM_PSRAM_ARENA_BYTES\s*=\s*(\d+)u\s*\*\s*1024u\s*\*\s*1024u\s*-\s*(\d+)u\s*\*\s*1024u', _rt)
PSRAM_ARENA = int(_a.group(1)) * 1048576 - int(_a.group(2)) * 1024 if _a else 8 * 1048576 - 65536
HEAP_BYTES = 4096
FLAGS = ['-O3', '--legacy-float-literals', '-DMC10_INTERACTIVE=1', '-DMC10_PLAYER_FOUNDATION=1',
         '-DMC10_WORLD_SYSTEMS=1', '-DMC10_MOUSE=1', '-DMC10_TILE_PROFILE=1', '-DMC10_NANO_GPU=1',
         '--default-mode', 'foreground', '--name', 'Minecraft 1.0 NARM', '--stack-bytes', '16384',
         '--heap-bytes', '4096']

SCENARIOS = collections.OrderedDict([
    ('load',   (['run_play.py', '--profile-load'], 'once')),
    ('play',   (['run_play.py', '--frames', '8', '--warm', '6'], 'frame')),
    ('turn',   (['run_play.py', '--frames', '8', '--warm', '6', '--yaw-step', '15'], 'frame')),
    ('stream', (['frame_times.py', '--frames', '96'], 'frame')),
    ('newland', (['frame_times.py', '--frames', '96', '--forget'], 'frame')),
    ('editing', (['frame_times.py', '--frames', '48', '--edit', '6', '--speed', '0', '--stay', '--pitch', '60'], 'frame')),
    ('menus',  (['menu_tour.py'], 'frame')),
    ('edit',   (['run_edit.py', '--creative'], 'once')),
    # Board-closer CPU: turning frames with every PSRAM access replayed
    # through the XIP-cache model (psram_wait.py). Slow (~2 minutes).
    ('psram',  (['psram_wait.py', '--frames', '2', '--turn', '--report', '12'], 'frame')),
])

FRAME_TIMES = ('stream', 'newland', 'editing')  # the reported change is that of the slowest frame


def build(work):
    image, mapf = work / 'game.narm', work / 'game.map'
    mapf.unlink(missing_ok=True)  # the compiler appends to it
    env = dict(os.environ, NARMCC_MAP=str(mapf))
    r = subprocess.run([str(COMPILER), 'mc10_narm.tc', '-I', '.', *FLAGS, '-o', str(image)],
                       cwd=PROJECT, env=env, capture_output=True, text=True)
    if r.returncode: raise SystemExit('compile failed:\n' + r.stdout + r.stderr)
    img = narm_image.NarmImage(image.read_bytes())
    data, ro, fast = (img.section(k) for k in (narm_image.DATA, narm_image.RODATA, narm_image.FAST_DATA))
    sizes = {'image': img.file_bytes,
             'text': img.size(narm_image.CODE_FLASH) + img.size(narm_image.CODE_PSRAM),
             'data': data.file_bytes + ro.file_bytes, 'bss': data.memory_bytes - data.file_bytes,
             'psram_used': (data.memory_bytes + 7) // 8 * 8 + HEAP_BYTES + img.size(narm_image.CODE_PSRAM)}
    if img.size(narm_image.CODE_SRAM) + img.size(narm_image.CODE_SRAM_PREFER) + fast.memory_bytes:
        sizes['sram_text'] = img.size(narm_image.CODE_SRAM) + img.size(narm_image.CODE_SRAM_PREFER)
        sizes['sram_data'], sizes['sram_bss'] = fast.file_bytes, fast.memory_bytes - fast.file_bytes
    return image, mapf, sizes


def prepare_root(root, image, options):
    if root.exists(): shutil.rmtree(root)
    (root / 'MC10').mkdir(parents=True)
    shutil.copy(image, root / 'MC10/mc10_narm.narm')
    shutil.copytree(PROJECT / 'MC10/saves', root / 'MC10/saves')
    (root / 'MC10/options.txt').write_text(options)


def run_scenario(name, work, image, mapf, options, file_call_ms):
    script, kind = SCENARIOS[name]
    d = work / name; d.mkdir(parents=True, exist_ok=True)
    root = d / 'root'; prepare_root(root, image, options)
    env = dict(os.environ, NOGUARD='1', MC10_FILE_CALL_US=str(file_call_ms * 1000))
    if name == 'psram': env['NOFLUSH'] = '1'
    cmd = [sys.executable, str(HERE / script[0]), str(image), str(mapf), '--root', str(root), *script[1:]]
    if script[0] == 'frame_times.py': cmd += ['--json', str(d / 'frames.json'), '--limit', '300']
    elif script[0] not in ('run_edit.py', 'psram_wait.py'): cmd += ['--out', str(d / name)]
    t0 = time.time()
    r = subprocess.run(cmd, cwd=d, env=env, capture_output=True, text=True)
    (d / 'stdout.txt').write_text(r.stdout + '\n--- stderr\n' + r.stderr)
    return name, parse(name, d, r.stdout), time.time() - t0


def functions(path):
    out = {}
    if not path.exists(): return out
    for line in path.read_text().splitlines()[1:]:
        m = re.match(r'\s*([\d,]+)\s+[\d.]+%\s+(\S+)', line)
        if m: out[m.group(2)] = int(m.group(1).replace(',', ''))
    return out


def per_frame(frames):
    if not frames: return {}
    n = len(frames); tot = collections.Counter()
    for f in frames: tot.update({k: v for k, v in f.items() if isinstance(v, (int, float))})
    return {'frames': n, 'cpu_ms': round(tot['ms_cpu'] / n, 2),
            'file_calls': round(tot['file_calls'] / n, 2), 'file_kb': round((tot['file_read'] + tot['file_write']) / 1024 / n, 1),
            'wire_kb': round(tot['wire_bytes'] / 1024 / n, 1), 'passes': round(tot['passes'] / n, 2),
            'instr': int((tot['instr_text'] + tot['instr_fast']) / n)}


def parse(name, d, stdout):
    res = {'ok': True}
    res['file_calls_by'] = {f'{c} {w}': int(n) for c, w, n in re.findall(r'FILES (\d+) (\S+) (\d+)', stdout)}
    if name == 'load':
        m = re.search(r'LOAD: ([\d.]+) s', stdout)
        res['seconds'] = float(m.group(1)) if m else None
        res['functions'] = functions(d / 'load_load.txt')
    elif name in ('play', 'turn'):
        fj = d / f'{name}_frames.json'
        res.update(per_frame(json.loads(fj.read_text())) if fj.exists() else {})
        res['functions'] = {k: v // max(res.get('frames', 1), 1) for k, v in functions(d / f'{name}_funcs.txt').items()}
    elif name in FRAME_TIMES:
        fj = d / 'frames.json'
        if fj.exists():
            res.update(json.loads(fj.read_text()))
            res['functions'] = {k: int(v / max(res['frames'], 1)) for k, v in res['functions'].items()}
        want = int(SCENARIOS[name][0][SCENARIOS[name][0].index('--frames') + 1])
        if not re.search(rf'^{want} frames, ', stdout, re.M) or (not res.get('edits') if name == 'editing' else not res.get('chunks')): res['ok'] = False
    elif name == 'menus':
        sj = d / 'menus_summary.json'
        res['phases'] = json.loads(sj.read_text()) if sj.exists() else {}
        prof = collections.Counter(); redraws = 0
        for phase, st in res['phases'].items():
            prof.update(functions(d / f'menus_{phase}.txt')); redraws += st['redraws']
        res['cpu_ms'] = round(sum(st['cpu_ms_per_redraw'] for st in res['phases'].values()) / max(len(res['phases']), 1), 2)
        res['functions'] = {k: v // max(redraws, 1) for k, v in prof.items()}
    elif name == 'psram':
        frames = [tuple(map(float, m)) for m in re.findall(r'frame \d+:\s+([\d.]+) ms modelled =\s+([\d.]+) ms instructions.*?\+\s+([\d.]+) ms PSRAM wait', stdout)]
        res['frames_ms'] = [f[0] for f in frames]
        res['cpu_ms'] = round(sum(f[0] for f in frames) / len(frames), 1) if frames else None
        res['wait_ms'] = round(sum(f[2] for f in frames) / len(frames), 1) if frames else None
        res['waits'] = re.findall(r'^\s+([\d.]+)\s+(\S+)$', stdout.split('by data variable')[-1].split('fetching code')[0], re.M)[:8] if 'by data variable' in stdout else []
        res['functions'] = {}
        if not frames: res['ok'] = False
    elif name == 'edit':
        res['functions'] = {}
        res['checks'] = re.findall(r'^PASS ', stdout, re.M).__len__()
        if 'RESULT PASS' not in stdout: res['ok'] = False
    if 'Traceback' in stdout or ('seconds' in res and res['seconds'] is None) or \
       (name in ('play', 'turn') and not res.get('frames')):
        res['ok'] = False
    return res


def headline(name, r):
    if not r.get('ok'): return 'FAILED (see stdout.txt)'
    if name in ('play', 'turn'):
        by = ', '.join(f'{k}x{v}' for k, v in r.get('file_calls_by', {}).items())
        return (f"{r['cpu_ms']} ms CPU/frame, {r['file_calls']} file calls/frame{' (' + by + ')' if by else ''}, "
                f"{r['wire_kb']} KB to GPU/frame, {r['passes']} passes")
    if name == 'menus':
        return f"{r['cpu_ms']} ms CPU/redraw (mean of {len(r['phases'])} screens)"
    if name == 'psram':
        return (f"{r['cpu_ms']} ms per turning frame with PSRAM waits ({r['wait_ms']} ms waiting; top: " +
                ', '.join(f'{n} {w}' for w, n in r['waits'][:3]) + ')')
    calls = sum(r.get('file_calls_by', {}).values())
    io = f", {calls} SD calls ({', '.join(f'{k}x{v}' for k, v in sorted(r['file_calls_by'].items(), key=lambda kv: -kv[1])[:4])})" if calls else ''
    if name in FRAME_TIMES:
        what = f"{r['edits']} edits" if name == 'editing' else f"{r['chunks']} chunks arrived"
        return f"{r['median']:.1f} ms median, {r['p90']:.1f} p90, {r['max']:.1f} max ({r['frames']} frames, {what}; first frames after the view changed {r['first']:.1f})"
    if name == 'edit': return f"{r['checks']} checks passed"
    return f"{r['seconds']} s{io}"


def metric(name, r):
    if not r.get('ok'): return None
    if name in FRAME_TIMES: return r.get('max')
    return r.get('cpu_ms') if name in ('play', 'turn', 'menus', 'psram') else r.get('seconds')


def report(work, results, sizes, baseline, file_call_ms):
    lines = ['# MC10 performance profile', '',
             f'{time.strftime("%Y-%m-%d %H:%M")}. CPU clock model (3 CPI PSRAM, 1.3 CPI SRAM, 375 MHz), '
             f'{file_call_ms} ms per SD call. Emulator estimates, not board timings.', '']
    if sizes:
        lines += [f"Image {sizes['image']:,} bytes: text {sizes['text']:,}, data {sizes['data']:,}, bss {sizes['bss']:,}. "
                  f"PSRAM arena: {sizes.get('psram_used', 0):,} of {PSRAM_ARENA:,} bytes "
                  f"({PSRAM_ARENA - sizes.get('psram_used', 0):,} free; flash code and rodata are not in it).", '']
        if 'sram_text' in sizes:
            used = sizes['sram_text'] + sizes['sram_data'] + sizes['sram_bss']
            # The firmware places ALL fast text and data in PSRAM when they do not fit.
            lines += [f"Fast SRAM: {used:,} of {FAST_SRAM:,} bytes" + (" -- OVER: everything falls back to PSRAM!" if used > FAST_SRAM - 1024 else '') + '.', '']
    if 'saves' in results:
        lines += ['Saved worlds after the runs: ' + ('every region record and level.dat decodes and parses.'
                  if results['saves']['ok'] else 'PROBLEMS: ' + str(results['saves']['by_scenario'])), '']
    if 'verify' in results:
        v = results['verify']
        lines += ['GPU output check (6 turning frames, fixed clock): ' +
                  (('command stream identical to the reference image.' if v['first_difference'] is None else
                    'GPU memory identical to the reference image at every pass and present.') if v['ok']
                   else f"DIFFERENT: {v['first_difference']}."), '']
    lines += ['| Scenario | Result | Change |', '|---|---|---|']
    for name in SCENARIOS:
        if name not in results or name in ('verify', 'saves'): continue
        r = results[name]; change = ''
        if baseline and name in baseline.get('results', {}):
            old, new = metric(name, baseline['results'][name]), metric(name, r)
            if old and new: change = f'{old} -> {new} ({100 * (new - old) / old:+.0f}%)'
        lines.append(f'| {name} | {headline(name, r)} | {change} |')
    if 'menus' in results and results['menus'].get('phases'):
        lines += ['', '## Menus (per redraw)', '', '| Screen | CPU ms | KB to GPU | passes |', '|---|---|---|---|']
        for ph, st in results['menus']['phases'].items():
            lines.append(f"| {ph} | {st['cpu_ms_per_redraw']} | {st['wire_kb_per_redraw']} | {st['passes_per_redraw']} |")
    # Hotspots: modelled ms per function, per frame and per one-shot event.
    lines += ['', '## Hotspots', '',
              'Instructions per frame (play, turn, menus) or per event (load, stream, edit), top 12 each.']
    for name in SCENARIOS:
        r = results.get(name)
        if not r or not r.get('functions'): continue
        tot = sum(r['functions'].values()) or 1
        lines += ['', f'### {name}', '', '| Function | Instructions | Share |', '|---|---|---|']
        for f, c in sorted(r['functions'].items(), key=lambda kv: -kv[1])[:12]:
            lines.append(f'| `{f}` | {c:,} | {100 * c / tot:.1f}% |')
    # Functions that matter across scenarios.
    score = collections.Counter()
    for name, r in results.items():
        tot = sum(r.get('functions', {}).values()) or 1
        for f, c in r.get('functions', {}).items(): score[f] += c / tot
    lines += ['', '## Across all scenarios', '', 'Sum of each function\'s share of its scenario: '
              'the code worth optimizing first.', '', '| Function | Summed share |', '|---|---|']
    for f, sc in score.most_common(20): lines.append(f'| `{f}` | {100 * sc:.1f}% |')
    (work / 'report.md').write_text('\n'.join(lines) + '\n')
    (work / 'report.json').write_text(json.dumps({'sizes': sizes, 'results': results}, indent=1))


def verify(work, image, mapf, other_image, other_map, options):
    """Byte-compare the GPU command streams of two images over the same
    turning gameplay frames, with an instruction-independent clock."""
    traces = []
    for tag, img, mp in (('new', image, mapf), ('ref', other_image, other_map)):
        d = work / f'verify_{tag}'; d.mkdir(parents=True, exist_ok=True)
        root = d / 'root'; prepare_root(root, img, options)
        env = dict(os.environ, NOGUARD='1')
        subprocess.run([sys.executable, str(HERE / 'run_play.py'), str(img), str(mp), '--root', str(root),
                        '--frames', '6', '--warm', '6', '--yaw-step', '15', '--fixed-clock',
                        '--trace', str(d / 'trace.bin'), '--out', str(d / 'v')], cwd=d, env=env,
                       capture_output=True, text=True)
        traces.append((d / 'trace.bin').read_bytes() if (d / 'trace.bin').exists() else b'')
    if traces[0] and traces[0] == traces[1]: return True, len(traces[0]), len(traces[1]), None
    # Not byte-identical: compare what the GPU renders. Replay each trace
    # into an 8 MB heap and hash it at every pass submission; presents are
    # compared by order and arguments. Write order between passes is free.
    states = [gpu_states(t) for t in traces]
    same = bool(states[0]) and states[0] == states[1]
    first = next((i for i, (x, y) in enumerate(zip(*states)) if x != y), min(map(len, states)))
    return same, len(traces[0]), len(traces[1]), None if same else f'GPU state {first} of {len(states[0])}'


def gpu_states(trace):
    import hashlib, struct
    heap = bytearray(0x800000); out = []; i = 0
    while i < len(trace):
        kind, a, n = struct.unpack_from('<3I', trace, i); i += 12
        if kind in (3, 5, 0x10b):
            heap[a:a + n] = trace[i:i + n]; i += n
        elif kind == 4:
            # What a pass renders depends only on the heap when it is submitted.
            out.append((kind, a, n, hashlib.sha1(heap).hexdigest()))
        elif kind == 0x108:
            out.append((kind, a, n))  # which buffer is shown, in order
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', type=Path, required=True)
    ap.add_argument('--image', type=Path); ap.add_argument('--map', type=Path)
    ap.add_argument('--only', default='', help='comma-separated scenarios')
    ap.add_argument('--baseline', type=Path)
    ap.add_argument('--options', default='greedyMeshing:true\n', help='options.txt contents')
    ap.add_argument('--file-call-ms', type=float, default=10.0)
    ap.add_argument('--jobs', type=int, default=6)
    ap.add_argument('--verify-against', type=Path, help='a reference image (with .map beside it): GPU traces must be identical')
    a = ap.parse_args()
    a.work.mkdir(parents=True, exist_ok=True)
    if a.image:
        image, mapf, sizes = a.image.resolve(), a.map.resolve(), {}
    else:
        image, mapf, sizes = build(a.work.resolve())
        print('built', sizes, flush=True)
    names = [n for n in SCENARIOS if not a.only or n in a.only.split(',')]
    results = {}
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        futures = [ex.submit(run_scenario, n, a.work.resolve(), image, mapf, a.options, a.file_call_ms) for n in names]
        for fut in concurrent.futures.as_completed(futures):
            name, res, wall = fut.result(); results[name] = res
            print(f'{name:7} {wall:5.0f} s wall  {headline(name, res)}', flush=True)
    # Saves the runs wrote (eviction, autosave, edits) must still be valid.
    sys.path.insert(0, str(HERE)); from check_regions import check_root
    saves = {}
    for name in names:
        root = a.work.resolve() / name / 'root'
        if root.exists():
            n, problems = check_root(root); saves[name] = {'records': n, 'problems': problems[:10]}
    results['saves'] = {'ok': all(not v['problems'] for v in saves.values()), 'by_scenario': saves}
    print('saves:', 'all region files and level.dat valid' if results['saves']['ok'] else saves, flush=True)
    if a.verify_against:
        ref = a.verify_against.resolve()
        same, n1, n2, first = verify(a.work.resolve(), image, mapf, ref, ref.with_suffix('.map'), a.options)
        results['verify'] = {'ok': same, 'bytes': [n1, n2], 'first_difference': first}
        print('verify:', ('IDENTICAL GPU traces' if first is None else 'SAME GPU state at every pass and present (upload order differs)')
              if same else f'DIFFERENT: {first} ({n1} vs {n2} trace bytes)', flush=True)
    baseline = json.loads(a.baseline.read_text()) if a.baseline else None
    report(a.work, results, sizes, baseline, a.file_call_ms)
    print('report:', a.work / 'report.md')


if __name__ == '__main__':
    main()
