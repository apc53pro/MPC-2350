"""Drive the real MC10 image through every menu and measure the cost per redraw.

Each phase moves the menu pointer continuously (held arrow key, 2 px per step),
which is what a moving mouse does: every loop redraws. Per phase it reports the
redraws presented, CPU ms per redraw (clock model), bytes sent to the GPU per
redraw and a function profile (<out>_<phase>.txt).
"""
import argparse, collections, json, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER, ESC, RIGHT, E = 0x28, 0x29, 0x4f, 0x08

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
p.add_argument('--options'); p.add_argument('--out', default='tour'); p.add_argument('--fresh', action='store_true')
p.add_argument('--phase-seconds', type=float, default=1.0)
p.add_argument('--trace', help='write a GPU command trace of the whole tour, with phase markers in <out>_marks.json')
p.add_argument('--watch', default='', help='functions to count by caller, per phase')
p.add_argument('--only', default='', help='stop after this phase')
p.add_argument('--skip-off', action='store_true', help='render every tile (mc_gpu_ui_skip_enabled=0)')
p.add_argument('--fixed-clock', action='store_true', help='time advances only by sleeps/yields (aligned runs)')
a = p.parse_args()

root = Path(a.root)
if a.fresh or not root.exists():
    if root.exists(): shutil.rmtree(root)
    (root/'MC10').mkdir(parents=True)
    shutil.copy(a.image, root/'MC10/mc10_narm.narm')
    shutil.copytree(FW/'MC10/saves', root/'MC10/saves')
if a.options: shutil.copy(a.options, root/'MC10/options.txt')

if a.fixed_clock: a.cpi_text = a.cpi_fast = 0.0
g = Game(a)
if a.skip_off: g.wr('mc_gpu_ui_skip_enabled', 0)
if a.trace: g.trace = bytearray()
S = a.phase_seconds
def ptr(x, y): return ('ptr', x, y)
def key(k, action): return ('key', k, action)
def press(k): return [key(k, 1), ('wait', 0.05), key(k, 2)]
def phase(name, x, y):
    return [ptr(x, y), ('wait', 0.1), ('begin', name), key(RIGHT, 1), ('wait', S), key(RIGHT, 2), ('end', name), ('wait', 0.2)]
script = []
script += [('wait', 0.5)] + phase('title', 20, 150)
script += [ptr(100, 200)] + press(ENTER) + [('wait', 0.5)] + phase('options', 20, 50)
script += [ptr(110, 155)] + press(ENTER) + [('wait', 0.5)] + phase('video', 20, 50)
script += press(ESC) + [('wait', 0.3)] + press(ESC) + [('wait', 0.5)]
script += [ptr(160, 118)] + press(ENTER) + [('wait', 0.5)] + phase('worlds', 20, 100)
script += [ptr(160, 50)] + press(ENTER) + press(ENTER) + [('game',), ('wait', 1.0)]
script += press(ESC) + [('wait', 0.5)] + phase('pause', 20, 100)
script += [ptr(160, 150)] + press(ENTER) + [('wait', 0.5)] + phase('options_ingame', 20, 50)
script += press(ESC) + [('wait', 0.3)] + press(ESC) + [('wait', 1.0)]
script += press(E) + [('wait', 0.5)] + phase('inventory', 20, 100)
script += press(ESC) + [('wait', 0.5)] + press(ESC) + [('wait', 0.5), ptr(160, 174)] + press(ENTER)  # Save and Quit to Title
script += [('title',), ('wait', 0.5)] + phase('title_again', 20, 150) + [('stop',)]

st = {'i': 0, 'at': None, 'phase': None, 'started': False}
stats = collections.OrderedDict()
marks = []; pictures = []  # (phase, present), for the RTL renderer
wall = time.time()

def step(g):
    t = g.now_us()/1e6
    if not st['started']:
        if g.presents < 2: return
        st['started'] = True; st['at'] = t
    while st['i'] < len(script):
        s = script[st['i']]
        if s[0] == 'wait':
            if t < st['at'] + s[1]: return
            st['at'] = t
        elif s[0] == 'game':
            if not (g.rd('mc_stream_status') == 0 and g.rd('mc_stream_dirty') == 0 and g.rd('mc_render_cache_ready')): return
            print(f'gameplay at {t:.2f}s', flush=True); st['at'] = t
        elif s[0] == 'title':
            if g.rd('mc_render_cache_ready') or not g.rd('mc_gpu_panorama_address'): return
            st['at'] = t
        elif s[0] == 'ptr':
            g.wr('mc_menu_pointer_x', s[1]); g.wr('mc_menu_pointer_y', s[2])
        elif s[0] == 'key':
            g.keys.append((s[1], s[2]))
        elif s[0] == 'begin':
            st['phase'] = s[1]; st['t0'] = t; st['p0'] = g.presents; st['frames0'] = len(g.frames)
            g.prof = collections.Counter(); marks.append((s[1], len(g.trace) if g.trace is not None else 0))
        elif s[0] == 'end':
            frames = g.frames[st['frames0']:]
            n = len(frames)
            tot = collections.Counter()
            for f in frames: tot.update(f)
            ms = (tot['instr_text']*a.cpi_text + tot['instr_fast']*a.cpi_fast)/375000
            stats[s[1]] = {'redraws': n, 'seconds': round(t - st['t0'], 3),
                           'cpu_ms_per_redraw': round(ms/max(n, 1), 2),
                           'instr_per_redraw': int((tot['instr_text']+tot['instr_fast'])/max(n, 1)),
                           'wire_kb_per_redraw': round(tot['wire_bytes']/1024/max(n, 1), 1),
                           'heap_kb_per_redraw': round(tot['heap_bytes']/1024/max(n, 1), 1),
                           'heap_calls_per_redraw': round(tot['heap_calls']/max(n, 1), 1),
                           'passes_per_redraw': round(tot['passes']/max(n, 1), 2)}
            print(s[1], stats[s[1]], flush=True)
            g.report(g.prof, 40, out=f'{a.out}_{s[1]}.txt'); g.prof = None
            pictures.append(f'{s[1]}\t{g.presents}\n'); marks.append((s[1] + '_end', len(g.trace) if g.trace is not None else 0))
            st['phase'] = None
            if a.only == s[1]: script.insert(st['i']+1, ('stop',))
        elif s[0] == 'stop':
            g.uc.emu_stop(); st['i'] += 1; return
        st['i'] += 1

watch = collections.Counter()
if a.watch:
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_LR
    for name in a.watch.split(','):
      for ad in [x for x, n in g.funcs if n == name]:  # a builtin may exist in both text and SRAM
          def wh(u, ad_, sz, d, name=name):
              if st['phase']: watch[(st['phase'], name, g.func_of(u.reg_read(UC_ARM_REG_LR)))] += 1
          g.uc.hook_add(UC_HOOK_CODE, wh, begin=ad, end=ad)
g.on_tick_extra = step
def on_tick(g):
    step(g)
    if time.time() - wall > 90: print('TIME LIMIT'); g.uc.emu_stop()
def on_frame(g):
    if a.fixed_clock: g.cycles += 375*30000  # 30 ms per present, independent of instruction counts
    step(g)
try:
    g.run(on_frame, on_tick)
except Exception:
    import traceback; traceback.print_exc()
for k, v in sorted(watch.items()): print('WATCH', k, v)
print('exit', g.exit_status, 'presents', g.presents, f'wall {time.time()-wall:.0f}s')
Path(a.out + '_summary.json').write_text(json.dumps(stats, indent=1))
if a.trace:
    Path(a.trace).write_bytes(g.trace); Path(a.out + '_pictures.txt').write_text(''.join(pictures)); Path(a.out + '_marks.json').write_text(json.dumps(marks))
