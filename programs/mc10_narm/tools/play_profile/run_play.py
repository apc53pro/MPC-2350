import argparse, collections, json, shutil, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mc10_play import Game

FW = Path(__file__).resolve().parents[2]
ENTER, F3 = 0x28, 0x3c

p = argparse.ArgumentParser()
p.add_argument('image'); p.add_argument('map'); p.add_argument('--root', required=True)
p.add_argument('--cpi-text', type=float, default=3.0); p.add_argument('--cpi-fast', type=float, default=1.3)
p.add_argument('--frames', type=int, default=6, help='gameplay frames to profile after warm-up')
p.add_argument('--warm', type=int, default=4)
p.add_argument('--options', help='options.txt to install')
p.add_argument('--yaw-step', type=float, default=0.0, help='turn while measuring: hold the left arrow (any nonzero value)')
p.add_argument('--out', default='play')
p.add_argument('--trace', help='write GPU command trace of profiled frames')
p.add_argument('--fresh', action='store_true')
p.add_argument('--walk', type=float, default=0, help='hold W this many simulated seconds after gameplay; time and profile chunk streaming')
p.add_argument('--profile-load', action='store_true', help='profile from world select to the first gameplay frame, then stop')
p.add_argument('--f3', action='store_true', help='turn the F3 profiler overlay on before measuring')
p.add_argument('--scenario', action='store_true', help='pause/resume, F3, inventory, turning before profiling')
p.add_argument('--teleport', action='store_true', help='with --walk: move the player one chunk per stream instead of holding W (+x, then +x+z, alternating)')
p.add_argument('--jump', action='store_true', help='hold space while walking (clears one-block steps)')
p.add_argument('--crossings', type=int, default=1, help='chunk streams to complete while walking')
p.add_argument('--dump-cache', default='', help='prefix: dump surface cache arrays after each stream')
p.add_argument('--dump-prof', default='', help='write the raw per-block instruction profile (JSON: address -> count)')
p.add_argument('--watch', default='', help='comma-separated functions: count calls by caller during profiled frames')
p.add_argument('--time', type=int, help='time of day in ticks, set at the first gameplay frame (18000 is midnight)')
p.add_argument('--yaw', type=float, help='view yaw in degrees at the first gameplay frame')
p.add_argument('--pitch', type=float, default=None, help='set the view pitch in degrees at the first gameplay frame (90 = straight down)')
p.add_argument('--after', action='store_true', help='with --walk: after the last crossing, stop walking, apply --pitch and profile --frames gameplay frames')
p.add_argument('--start-shift', type=float, default=0, help='with --walk --teleport: first move the player this many blocks in +x (new, generated terrain)')
p.add_argument('--camera', type=int, default=0, help='press F5 this many times at the first gameplay frame (1 back view, 2 front view)')
p.add_argument('--hold', type=int, default=0, help='put one item of this id in the selected hotbar slot at the first gameplay frame')
p.add_argument('--fixed-clock', action='store_true', help='time advances 30 ms per present plus sleeps/yields only (instruction-independent: traces of two builds align)')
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
if a.fixed_clock: g.fixed_pass_us = 30000
watch = collections.Counter()
if a.watch:
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_LR
    for name in a.watch.split(','):
      for ad in [x for x, n in g.funcs if n == name]:  # a builtin may exist in both text and SRAM
          def wh(u, ad_, sz, d, name=name):
              if g.prof is not None: watch[(name, g.func_of(u.reg_read(UC_ARM_REG_LR)))] += 1
          g.uc.hook_add(UC_HOOK_CODE, wh, begin=ad, end=ad)
if a.trace: g.trace = bytearray()  # whole session: assets uploaded before gameplay are needed
stage = {'s': 0, 'game_frames': 0}
wall = time.time()
results = []

def on_tick(g):
    st = stage; t = g.now_us()/1e6
    if st.get('walking'):
        status = g.rd('mc_stream_status'); dirty = g.rd('mc_stream_dirty')
        busy = status != 0 or dirty != 0
        if busy and st.get('stream_t0') is None:
            st['stream_t0'] = t; g.prof = collections.Counter(); print(f'STREAM start at {t:.2f}s (status {status})', flush=True)
            if g.file_log is None: g.file_log = collections.Counter()
        elif not busy and st.get('stream_t0') is not None:
            n = st.get('crossed', 0) + 1; st['crossed'] = n
            print(f'STREAM done: {t - st["stream_t0"]:.2f} s simulated freeze (crossing {n})', flush=True)
            print(g.report(g.prof, 45, out=a.out + f'_stream{n}.txt' if a.crossings > 1 else a.out + '_stream.txt'), flush=True)
            for name in ('mc_render_rebuild_retained', 'mc_render_rebuild_scanned', 'mc_render_cache_group_count', 'mc_render_tesr_count', 'mc_render_pending_dynamic', 'mc_render_built_valid'):
                try: print(' ', name, g.rd(name, '<I'), flush=True)
                except Exception: pass
            if a.dump_cache:
                cnt = g.rd('mc_render_cache_group_count'); tc = g.rd('mc_render_tesr_count')
                def arr(name, size): return bytes(g.uc.mem_read(g.gaddr(name), size))
                out = {'count': cnt, 'keys': arr('mc_render_cached_keys', cnt*4).hex(), 'style': arr('mc_render_cached_style', cnt*4).hex(),
                       'tesr': sorted(struct.unpack(f'<{tc}I', arr('mc_render_tesr_keys', tc*4))), 'dyn': g.rd('mc_render_pending_dynamic'),
                       'chunks': [(g.rd('mc_runtime_center_x'), g.rd('mc_runtime_center_z'))]}
                try: out['mask'] = arr('mc_render_cached_mask', cnt).hex()
                except Exception: pass
                out['grass'] = arr('mc_block_column_grass', 2304*4).hex(); out['foliage'] = arr('mc_block_column_foliage', 2304*4).hex()
                out['slots'] = [g.rd('mc_block_color_window_slots', '<9i'[0:1]+'i') for _ in [0]]
                Path(f'{a.dump_cache}_{n}.json').write_text(json.dumps(out))
            if n >= a.crossings:
                for (cmd, caller), v in (g.file_log or {}).items(): print('FILES', cmd, caller, v, flush=True)
                if a.after:
                    st['walking'] = 0; g.keys.append((0x1a, 2))
                    if a.pitch is not None: g.uc.mem_write(g.gaddr('mc_player') + 28, struct.pack('<f', a.pitch))
                    st['settle'] = 3; st['s'] = 4; g.prof = collections.Counter(); return
                g.uc.emu_stop(); return
            st['stream_t0'] = None; g.prof = collections.Counter(); st['post_prof'] = 1; st['post_c0'] = g.cycles; st['tp_wait'] = 3; return
        if t > st['walk_end']:
            print('WALK ended without a completed stream', flush=True); g.uc.emu_stop(); return
    if st['s'] == 0 and g.presents >= 2:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 118)
        g.keys.extend([(ENTER, 1), (ENTER, 2)]); st['s'] = 1; st['at'] = t
        print(f'title: ENTER at {t:.2f}s', flush=True)
    elif st['s'] == 10:
        # scenario script driven by simulated time after gameplay starts
        script = st['script']
        while script and t >= st['t_play'] + script[0][0]:
            when, key, action, label = script.pop(0)
            g.keys.append((key, action)); print(f'scenario {label} at {t:.2f}s present {g.presents}', flush=True)
        if not script and t >= st['t_play'] + st['end']:
            st['s'] = 2; st['game_frames'] = 0; print('scenario done', flush=True)
    elif st['s'] == 1 and t > st['at'] + 0.5:
        g.wr('mc_menu_pointer_x', 160); g.wr('mc_menu_pointer_y', 50)
        g.keys.extend([(ENTER, 1), (ENTER, 2), (ENTER, 1), (ENTER, 2)]); st['s'] = 2; st['at'] = t
        if a.profile_load: g.prof = collections.Counter(); st['load_t0'] = t; st['load_c0'] = g.cycles; g.file_log = collections.Counter()
        print(f'world select: double ENTER at {t:.2f}s', flush=True)

def shift_player(g, dx, dz):
    base = g.gaddr('mc_fp_values')
    for slot, d in ((0, dx), (6, dx), (9, dx), (2, dz), (8, dz), (11, dz)):
        if not d: continue
        v = struct.unpack('<d', bytes(g.uc.mem_read(base + slot*8, 8)))[0]
        g.uc.mem_write(base + slot*8, struct.pack('<d', v + d))

def on_frame(g):
    f = g.frames[-1]
    st = stage
    if st.get('post_prof'):
        st['post_prof'] = 0
        print(f"FIRST FRAME after crossing {st['crossed']}: {(g.cycles - st['post_c0'])/375000:.1f} ms after the stream", flush=True)
        print(g.report(g.prof, 25, out=a.out + f"_post{st['crossed']}.txt"), flush=True); g.prof = None
    if st.get('walking') and st.get('stream_t0') is None and (st.get('crossed') or a.f3):
        ms = (f.get('instr_text', 0)*a.cpi_text + f.get('instr_fast', 0)*a.cpi_fast)/375000
        fp = struct.unpack('<3d', bytes(g.uc.mem_read(g.gaddr('mc_fp_values'), 24)))
        print(f"AFTER crossing {st['crossed']}: frame {ms:.1f} ms CPU, {f.get('file_calls', 0)} SD calls, "
              f"gpu tris {g.rd('mc_render_gpu_last_triangles', '<I')}, greedy {g.rd('mc_render_greedy_count')}, "
              f"geometry {g.rd('mc_render_geometry_count')}, cull frame {g.rd('mc_render_cull_frame_allowed')}, "
              f"pos {fp[0]:.1f} {fp[1]:.1f} {fp[2]:.1f}", flush=True)
    if a.teleport and st.get('walking') and st.get('stream_t0') is None:
        st['tp_wait'] = st.get('tp_wait', 0) - 1
        if st['tp_wait'] <= 0:
            n = st.get('crossed', 0)
            dz = 16.0 if n % 2 == 1 else 0.0
            shift_player(g, 16.0, dz); st['tp_wait'] = 1000000
            print(f'TELEPORT +16 x, +{dz:.0f} z (after crossing {n})', flush=True)
    if st['s'] == 2:
        if g.rd('mc_render_cache_ready') and g.rd('mc_render_terrain_ready') and f.get('passes', 0):
            st['game_frames'] += 1
            if a.fixed_clock and st['game_frames'] == 1:
                # Same phase of the game clock in every build from here on.
                g.free_yields = True; g.cycles = (g.cycles // 375000000 + 2) * 375000000
                now = int(g.now_us() / 1000)
                for name in ('mc_game_last_time', 'mc_game_last_look'): g.wr(name, now, '<I')
                for name in ('mc_game_accumulator', 'mc_game_tick_backlog'): g.wr(name, 0)
            if a.f3 and st['game_frames'] == 1: g.keys.extend([(F3, 1), (F3, 2)])
            if a.time is not None and st['game_frames'] == 1: g.set_time(a.time)
            if a.yaw is not None and st['game_frames'] == 1:
                g.uc.mem_write(g.gaddr('mc_player') + 24, struct.pack('<f', a.yaw))
            if a.pitch is not None and st['game_frames'] == 1:
                g.uc.mem_write(g.gaddr('mc_player') + 28, struct.pack('<f', a.pitch))
            if a.camera and st['game_frames'] == 1: g.wr('mc_game_camera_toggle_pending', a.camera)
            if a.hold and st['game_frames'] == 1:
                # struct MCItemStack {id,count,damage,tag_offset,tag_bytes}
                slot = g.gaddr('mc_inventory_slots') + 20 * g.rd('mc_inventory_selected')
                g.uc.mem_write(slot, struct.pack('<5i', a.hold, 1, 0, 0, 0))
            if a.scenario and not st.get('scenario_done') and st['game_frames'] >= 2:
                ESC, E, LEFT = 0x29, 0x08, 0x50
                st['scenario_done'] = 1; st['s'] = 10; st['t_play'] = g.now_us()/1e6; st['end'] = 9.0
                st['script'] = [(0.5, ESC, 1, 'ESC pause'), (0.6, ESC, 2, ''), (1.5, ESC, 1, 'ESC resume'), (1.6, ESC, 2, ''),
                                (2.5, F3, 1, 'F3'), (2.6, F3, 2, ''), (3.5, E, 1, 'E inventory'), (3.6, E, 2, ''),
                                (4.5, ESC, 1, 'ESC close'), (4.6, ESC, 2, ''), (5.0, LEFT, 1, 'turn left'), (8.0, LEFT, 2, 'stop turning')]
                print('scenario start', flush=True)
            if st['game_frames'] == a.warm:
                st['s'] = 3; g.prof = g.prof if a.profile_load else collections.Counter(); st['t0'] = g.now_us()
                if not a.profile_load: g.file_log = collections.Counter()
                if a.yaw_step: g.keys.append((0x50, 1))  # hold LEFT: turn during the measured frames
                print(f'gameplay reached at present {g.presents}, t={g.now_us()/1e6:.1f}s sim, {time.time()-wall:.0f}s wall', flush=True)
                if a.walk:
                    if not a.teleport: g.keys.append((0x1a, 1))
                    if a.jump: g.keys.append((0x2c, 1))
                    st['tp_wait'] = 2
                    if a.start_shift: shift_player(g, a.start_shift, 0.0); st['tp_wait'] = 1000000
                    st['walking'] = 1; st['walk_end'] = g.now_us()/1e6 + a.walk; g.prof = None
                    st['s'] = 99
                if a.profile_load:
                    print(f'LOAD: {(g.now_us()/1e6) - st["load_t0"]:.2f} s simulated from world select to gameplay', flush=True)
                    print(g.report(g.prof, 60, out=a.out+'_load.txt'), flush=True)
                    for (cmd, caller), v in g.file_log.items(): print('FILES', cmd, caller, v, flush=True)
                    g.uc.emu_stop()
    elif st['s'] == 4:
        st['settle'] -= 1
        if st['settle'] <= 0: st['s'] = 3
    elif st['s'] == 3:
        results.append(f)
        for name in ('mc_render_gpu_last_triangles', 'mc_occ_culled', 'mc_render_greedy_count'):
            try: f[name.replace('mc_render_', '').replace('mc_', '')] = g.rd(name, '<I')
            except Exception: pass
        if len(results) >= a.frames:
            g.uc.emu_stop()
    if g.presents % 20 == 0:
        print(f'present {g.presents} stage {st["s"]} sim {g.now_us()/1e6:.2f}s wall {time.time()-wall:.0f}s', flush=True)

try:
    g.run(on_frame, on_tick)
except Exception as e:
    import traceback; traceback.print_exc()
    print('PC', hex(g.uc.reg_read(__import__('unicorn').arm_const.UC_ARM_REG_PC)), g.func_of(g.uc.reg_read(__import__('unicorn').arm_const.UC_ARM_REG_PC)))
print('exit', g.exit_status, 'presents', g.presents)
if results:
    keys = sorted({k for r in results for k in r})
    for r in results:
        r['ms_cpu'] = (r.get('instr_text', 0)*a.cpi_text + r.get('instr_fast', 0)*a.cpi_fast)/375000
    print('per-frame:')
    for r in results:
        print({k: r[k] for k in keys + ['ms_cpu'] if k in r})
    print(g.report(g.prof, 70, out=a.out+'_funcs.txt'))
    for k, v in watch.most_common(): print('WATCH', k, v)
    for (cmd, caller), v in (g.file_log or {}).items(): print('FILES', cmd, caller, v)
    Path(a.out+'_frames.json').write_text(json.dumps(results, indent=1))
    if a.dump_prof: Path(a.dump_prof).write_text(json.dumps({hex(k): v for k, v in g.prof.items()}))
if a.trace: Path(a.trace).write_bytes(g.trace)  # also for walk/stream runs
