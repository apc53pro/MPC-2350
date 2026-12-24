"""Check the draw SDK's images, sprites, triangles, copies and drawing state.

Compiles a NARM program that uses every gpu_draw_* feature, runs it as Thumb
code under Unicorn while recording its GPU commands, replays them through the
firmware NanoGpu client and the Nano-20K-GPU oracle (which rejects any
invalid record), and compares the presented frames with images computed here
independently:

  * 1:1 sprites, keyed sprites, sprite sheet parts, clip rectangle, sprites
    partly off screen;
  * 2D depth with LESS and LEQUAL, depth-tested sprites;
  * transformed sprites: identity (bit-exact with a 1:1 sprite), 90 degree
    rotation, 2x scale, flip, arbitrary rotation and scale, color key, tint,
    sprites clipped at every screen edge;
  * general triangles: Gouraud with subpixel vertices, perspective textured
    triangles with repeat, flat triangles reaching off screen, culling;
  * copies: image blits ordered between draws, clipped blits, sprite-sheet
    parts, copies of the previous frame;
  * residency: an image uploads once, changed rows upload alone, a lost GPU
    memory uploads again, freed images release their memory.

  python tests/gpu/check_draw_sdk.py --gpu <Nano-20K-GPU checkout>
      [--compiler ../Compiler_For_NARM/narmcc.exe] [--png out_dir]

The GPU checkout must have its oracle objects built (make in Nano-20K-GPU).
Requires unicorn (build/mmbasic-gpu/python on PYTHONPATH) and numpy.
"""
import argparse
import math
import os
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, \
    UC_ARM_REG_R2, UC_ARM_REG_R3

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "programs/mc10_narm/tests"))
from player_arm import execute  # noqa: E402
import native_numeric_probe  # noqa: E402

KEY = 0xF81F
IMAGE_BASE = 0x3F0000  # GD_IMAGE_BASE with the default 1024-entry mask cache
IMAGE_END = 0x7FFF00
OBJECTS = ["setup", "renderer", "hw_mult18x18", "hw_bsram", "hw_tile_pipeline",
           "hw_perspective", "hw_texture", "hw_walker2d", "hw_blit", "hw_sdram",
           "hw_host_link", "hw_scanout", "hw_protocol", "hw_system_copy", "hw_system",
           "hw_reciprocal", "hw_fragment_pipeline"]
WRITES = (3, 0x10B)


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def a_pixel(x, y, changed=False):
    if (x + 2 * y) % 7 == 0:
        return KEY
    r = (x * 3 + y + (9 if changed else 0)) & 31
    g = (x * 2 + y * 5) & 63
    b = (31 - y * 2 - x) & 31
    value = r << 11 | g << 5 | b
    return value ^ 1 if value == KEY else value


def t_pixel(x, y):
    value = ((x * 8) & 31) << 11 | ((y * 2) & 63) << 5 | ((x ^ y) & 31)
    return value ^ 1 if value == KEY else value


A_W, A_H = 20, 12
A = [[a_pixel(x, y) for x in range(A_W)] for y in range(A_H)]
A_CHANGED = [[a_pixel(x, y, y in (3, 4)) for x in range(A_W)] for y in range(A_H)]
T = [[t_pixel(x, y) for x in range(32)] for y in range(32)]
B = [[(x * 4 + y * 512) & 0xFFFF for x in range(8)] for y in range(8)]

# Transformed sprites of frame 1: (cx, cy, angle, sx, sy, key, rgb).
SPRITES = [
    (70.0, 16.0, 0.0, 1.0, 1.0, False, 0xFFFFFF),     # identity, 1:1 at (60, 10)
    (120.0, 40.0, math.pi / 2, 1.0, 1.0, False, 0xFFFFFF),
    (200.0, 40.0, 0.0, 2.0, 2.0, False, 0xFFFFFF),
    (260.0, 40.0, 0.0, -1.0, 1.0, False, 0xFFFFFF),
    (340.0, 60.0, 0.5236, 1.5, 1.5, True, 0xFFFFFF),
    (450.0, 60.0, 0.3, 2.0, 2.0, False, 0x808080),
    (5.0, 300.0, 0.3, 3.0, 3.0, False, 0xFFFFFF),      # off the left edge
    (600.0, 470.0, -0.7, 4.0, 4.0, False, 0xFFFFFF),   # off the right and bottom
    (320.0, 2.0, 1.1, 3.0, 2.0, False, 0xFFFFFF),      # off the top
]

GOURAUD = [(40 * 16 + 3, 300 * 16 + 5, 0x0000FF), (200 * 16 + 11, 320 * 16, 0x00FF00),
           (90 * 16, 460 * 16 + 7, 0xFF0000)]
# Perspective textured quad of frame 2, two triangles with repeat on U and V.
PERSPECTIVE = [(300 * 16, 260 * 16, 0.0, 0.0, 1.0), (620 * 16 + 5, 262 * 16, 64.0, 0.0, 1.0),
               (600 * 16, 460 * 16 + 9, 64.0, 64.0, 0.25), (330 * 16, 450 * 16, 0.0, 64.0, 0.25)]
OFFSCREEN = [(-100 * 16, 20 * 16), (150 * 16, 40 * 16), (-50 * 16, 200 * 16)]


def c_array(name, rows):
    values = ",".join(str(v) for row in rows for v in row)
    return f"unsigned short {name}[] = {{{values}}};"


def program():
    sprites = []
    for cx, cy, angle, sx, sy, keyed, rgb in SPRITES:
        key = "0xf81fu" if keyed else "GPU_DRAW_NO_KEY"
        sprites.append(f"    if (!gpu_draw_sprite_ex(&imgA, {cx!r}f, {cy!r}f, {angle!r}f, {sx!r}f, "
                       f"{sy!r}f, {key}, 0x{rgb:06x}u)) return 20;")
    gouraud = "".join(f"    set_vertex(&tv[{i}], {x}, {y}, 0x{c:06x}u, 0.0f, 0.0f, 1.0f);\n"
                      for i, (x, y, c) in enumerate(GOURAUD))
    persp = "".join(f"    set_vertex(&tv[{i}], {x}, {y}, 0u, {u!r}f, {v!r}f, {q!r}f);\n"
                    for i, (x, y, u, v, q) in enumerate(PERSPECTIVE))
    offscreen = "".join(f"    set_vertex(&tv[{i}], {x}, {y}, 0u, 0.0f, 0.0f, 1.0f);\n"
                        for i, (x, y) in enumerate(OFFSCREEN))
    return f"""
#include "narm.tch"
#include "narm_gpu_draw.tch"
{c_array("pixA", A)}
{c_array("pixA2", A_CHANGED)}
{c_array("pixT", T)}
{c_array("pixB", B)}
struct GpuDrawImage imgA, imgT, imgB;
struct GpuDrawVertex tv[4];
#define RW (NARM_GPU_DEPTH_TEST | NARM_GPU_DEPTH_WRITE)

void set_vertex(struct GpuDrawVertex *v, int x, int y, uint rgb, float u, float w, float q) {{
    v->x = x; v->y = y; v->z = 0; v->rgb = rgb; v->u = u; v->v = w; v->q = q;
}}

int main(void) {{
    if (!gpu_draw_image_create(&imgA, pixA, {A_W}, {A_H})) return 2;
    if (!gpu_draw_image_create(&imgT, pixT, 32, 32)) return 3;
    if (imgA.base != {IMAGE_BASE}u) return 4;

    // Frame 0: sprites, clip rectangle, 2D depth.
    gpu_draw_clear(0);
    if (!gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 10;
    if (!gpu_draw_sprite(&imgA, 40, 10, 0xf81fu)) return 11;
    if (!gpu_draw_sprite_part(&imgA, 4, 2, 8, 6, 70, 10, GPU_DRAW_NO_KEY)) return 12;
    gpu_draw_set_clip(100, 12, 10, 6);
    if (!gpu_draw_sprite(&imgA, 95, 8, GPU_DRAW_NO_KEY)) return 13;
    if (gpu_draw_sprite(&imgA, 200, 200, GPU_DRAW_NO_KEY)) return 14; // Outside the clip.
    gpu_draw_reset_clip();
    if (!gpu_draw_sprite(&imgA, -5, 474, GPU_DRAW_NO_KEY)) return 15;
    gpu_draw_set_2d_depth(RW, 1000);
    gpu_draw_rect(200, 10, 229, 29, 0x0000ffu);
    gpu_draw_set_2d_depth(RW, 2000);
    gpu_draw_rect(210, 20, 239, 39, 0x00ff00u);
    gpu_draw_set_2d_depth(NARM_GPU_DEPTH_TEST, 1500);
    if (!gpu_draw_sprite(&imgA, 222, 25, GPU_DRAW_NO_KEY)) return 16;
    gpu_draw_set_depth_function(NARM_GPU_DEPTH_LEQUAL);
    gpu_draw_set_2d_depth(RW, 1000);
    gpu_draw_rect(250, 10, 269, 29, 0xff0000u);
    gpu_draw_rect(255, 15, 264, 24, 0xffffffu);
    gpu_draw_set_depth_function(NARM_GPU_DEPTH_LESS);
    gpu_draw_rect(300, 10, 319, 29, 0xff0000u);
    gpu_draw_rect(305, 15, 314, 24, 0xffffffu);
    gpu_draw_set_2d_depth(0, 0);
    if (!gpu_draw_present()) return 19;

    // Frame 1: transformed sprites.
    gpu_draw_clear(0);
    if (!gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 21;
{chr(10).join(sprites)}
    if (!gpu_draw_present()) return 29;

    // Frame 2: general triangles.
    gpu_draw_clear(0);
{gouraud}    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], NARM_GPU_COLOR_WRITE,
                              NARM_GPU_SHADE_GOURAUD, 0, 0, 0, 0)) return 30;
{persp}    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], NARM_GPU_COLOR_WRITE,
                              NARM_GPU_SHADE_TEXTURE_REPLACE, 0, &imgT,
                              NARM_GPU_U_REPEAT | NARM_GPU_V_REPEAT, 0)) return 31;
    if (!gpu_draw_triangle_ex(&tv[0], &tv[2], &tv[3], NARM_GPU_COLOR_WRITE,
                              NARM_GPU_SHADE_TEXTURE_REPLACE, 0, &imgT,
                              NARM_GPU_U_REPEAT | NARM_GPU_V_REPEAT, 0)) return 32;
{offscreen}    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], NARM_GPU_COLOR_WRITE,
                              NARM_GPU_SHADE_FLAT, 0x00ff00u, 0, 0, 0)) return 33;
    // Counterclockwise on screen: culled with GPU_DRAW_CULL, drawn without.
    set_vertex(&tv[0], 500 * 16, 20 * 16, 0u, 0.0f, 0.0f, 1.0f);
    set_vertex(&tv[1], 520 * 16, 100 * 16, 0u, 0.0f, 0.0f, 1.0f);
    set_vertex(&tv[2], 600 * 16, 30 * 16, 0u, 0.0f, 0.0f, 1.0f);
    if (gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], NARM_GPU_COLOR_WRITE | GPU_DRAW_CULL,
                             NARM_GPU_SHADE_FLAT, 0xffffffu, 0, 0, 0)) return 34;
    set_vertex(&tv[0], 500 * 16, 120 * 16, 0u, 0.0f, 0.0f, 1.0f);
    set_vertex(&tv[1], 520 * 16, 200 * 16, 0u, 0.0f, 0.0f, 1.0f);
    set_vertex(&tv[2], 600 * 16, 130 * 16, 0u, 0.0f, 0.0f, 1.0f);
    if (!gpu_draw_triangle_ex(&tv[0], &tv[1], &tv[2], NARM_GPU_COLOR_WRITE,
                              NARM_GPU_SHADE_FLAT, 0xffffffu, 0, 0, 0)) return 35;
    if (!gpu_draw_present()) return 39;

    // Frame 3: copies ordered with draws, clipped and partial copies.
    gpu_draw_clear(0);
    gpu_draw_rect(10, 10, 59, 59, 0x0000ffu);
    if (!gpu_draw_blit(&imgA, 0, 0, {A_W}, {A_H}, 30, 30)) return 40;
    gpu_draw_rect(45, 35, 54, 44, 0xffffffu);
    if (!gpu_draw_copy_screen(300, 260, 100, 80, 100, 100)) return 41;
    gpu_draw_set_clip(200, 200, 8, 5);
    if (!gpu_draw_blit(&imgA, 0, 0, {A_W}, {A_H}, 195, 198)) return 42;
    gpu_draw_reset_clip();
    if (!gpu_draw_blit(&imgA, 5, 3, 6, 4, 260, 200)) return 43;
    if (!gpu_draw_present()) return 49;

    // Frame 4: two changed rows upload alone.
    for (int i = 3 * {A_W}; i < 5 * {A_W}; ++i) pixA[i] = pixA2[i];
    gpu_draw_image_changed(&imgA, 3, 2);
    gpu_draw_clear(0);
    if (!gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 50;
    if (!gpu_draw_present()) return 51;
    // Frame 5: resident, nothing uploads.
    gpu_draw_clear(0);
    if (!gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 52;
    if (!gpu_draw_present()) return 53;
    // Frame 6: GPU memory lost: the whole image uploads again.
    gpu_draw_invalidate_assets();
    gpu_draw_clear(0);
    if (!gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 54;
    if (!gpu_draw_present()) return 55;
    // Frame 7: freed images release their memory and stop drawing.
    gpu_draw_free_images();
    if (!gpu_draw_image_create(&imgB, pixB, 8, 8)) return 56;
    if (imgB.base != {IMAGE_BASE}u) return 57;
    gpu_draw_clear(0);
    if (gpu_draw_sprite(&imgA, 10, 10, GPU_DRAW_NO_KEY)) return 58;
    if (!gpu_draw_sprite(&imgB, 10, 10, GPU_DRAW_NO_KEY)) return 59;
    if (!gpu_draw_present()) return 60;
    return 0;
}}
"""


class Capture:
    """Mocks the GPU and core services and records the GPU command trace."""

    def __init__(self):
        self.back = 1
        self.commands = []
        self.image_bytes = [0]

    def setup(self, cpu, ctx):
        gpu_api = ctx + 0x200
        gpu, get, invoke = ctx + 0x1C00, ctx + 0x1C20, ctx + 0x1C40
        core_api = ctx + 0x100
        for address, value in ((ctx + 8, core_api), (ctx + 56, gpu_api), (gpu_api + 8, gpu | 1),
                               (core_api + 28, get | 1), (core_api + 16, invoke | 1)):
            cpu.mem_write(address, struct.pack("<I", value))
        for address in (gpu, get, invoke):
            cpu.mem_write(address, b"\x70\x47")

        def hook(uc, address, _size, _data):
            cmd, ptr, words = (uc.reg_read(r) for r in (UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            result = 0
            if address == get:
                result = {0x500: gpu_api}[cmd]
            elif address == invoke:
                if cmd == 0x12:
                    result = native_numeric_probe.invoke(uc, ptr, words)
                elif cmd in (6, 7):
                    (bits,) = struct.unpack("<I", bytes(uc.mem_read(ptr, 4)))
                    value = struct.unpack("<f", struct.pack("<I", bits))[0]
                    out = f32(math.sin(value) if cmd == 6 else math.cos(value))
                    result = struct.unpack("<I", struct.pack("<f", out))[0]
                elif cmd in (1, 2):
                    result = 1000
                else:
                    raise AssertionError(f"unexpected core service {cmd:#x}")
            else:
                args = struct.unpack(f"<{words}I", bytes(uc.mem_read(ptr, words * 4))) if words else ()
                payload = struct.pack(f"<{words}I", *args)
                if cmd == 0x100:
                    result = self.back
                elif cmd in (3, 0x10B):  # WRITE_HEAP, WRITE_HEAP_DURING_PASS
                    dest, src, length = args
                    assert 0 < length <= 956 and 0x280000 <= dest < 0x800000, args
                    payload = struct.pack("<I", dest) + bytes(uc.mem_read(src, length))
                    if IMAGE_BASE <= dest < IMAGE_END:
                        self.image_bytes[-1] += length
                elif cmd == 7:
                    assert args[0] == self.back, (args, self.back)
                    self.back ^= 1
                    self.image_bytes.append(0)
                else:
                    assert cmd in (4, 5, 6), hex(cmd)
                self.commands.append((cmd, payload))
            uc.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, hook, begin=gpu, end=invoke)

    def trace(self):
        return b"".join(struct.pack("<II", c, len(d)) + d for c, d in self.commands)


def build_replay(gpu, out):
    exe = out / ("replay_frames.exe" if os.name == "nt" else "replay_frames")
    subprocess.run(["g++", "-std=c++17", "-O2", "-static", "-I", str(ROOT), "-I", str(gpu / "reference/include"),
                    str(ROOT / "programs/filemgr/tools/replay_frames.cpp"), str(ROOT / "nano_gpu.cpp"),
                    str(ROOT / "font.cpp"), *(str(gpu / "build" / (o + ".o")) for o in OBJECTS),
                    "-o", str(exe)], check=True, capture_output=True)
    return exe


def load_frames(directory):
    frames = []
    for raw in sorted(directory.glob("frame*.raw"), key=lambda p: int(p.stem[5:])):
        frames.append(np.frombuffer(raw.read_bytes(), dtype="<u2").reshape(480, 640).copy())
    return frames


def expand(value):
    r, g, b = value >> 11, (value >> 5) & 63, value & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def channels(value):
    return (value >> 11, (value >> 5) & 63, value & 31)


class Checker:
    def __init__(self):
        self.failures = []
        self.checked = 0

    def expect(self, frame, x, y, value, label):
        self.checked += 1
        if 0 <= x < 640 and 0 <= y < 480 and frame[y, x] != value:
            self.failures.append(f"{label}: ({x},{y}) is {frame[y, x]:#06x}, expected {value:#06x}")

    def near(self, frame, x, y, rgb565, tolerance, label):
        self.checked += 1
        got = channels(int(frame[y, x]))
        want = channels(rgb565) if isinstance(rgb565, int) else rgb565
        if any(abs(g - w) > tolerance for g, w in zip(got, want)):
            self.failures.append(f"{label}: ({x},{y}) is {got}, expected {want} +-{tolerance}")


def check_frame0(c, f):
    for y in range(A_H):
        for x in range(A_W):
            c.expect(f, 10 + x, 10 + y, A[y][x], "1:1 sprite")
            c.expect(f, 40 + x, 10 + y, 0 if A[y][x] == KEY else A[y][x], "keyed sprite")
    for y in range(6):
        for x in range(8):
            c.expect(f, 70 + x, 10 + y, A[2 + y][4 + x], "sprite part")
    for y in range(4, 24):
        for x in range(90, 120):
            inside = 100 <= x < 110 and 12 <= y < 18
            c.expect(f, x, y, A[y - 8][x - 95] if inside else 0, "clipped sprite")
    for y in range(474, 480):
        for x in range(0, 15):
            c.expect(f, x, y, A[y - 474][x + 5], "sprite off the screen corner")
    red, green, blue, white = 0xF800, 0x07E0, 0x001F, 0xFFFF
    for y in range(8, 42):
        for x in range(198, 244):
            in_red = 200 <= x <= 229 and 10 <= y <= 29
            in_green = 210 <= x <= 239 and 20 <= y <= 39
            in_sprite = 222 <= x < 222 + A_W and 25 <= y < 25 + A_H
            want = red if in_red else green if in_green else 0
            # Depth 1500 passes over green (2000) and the clear depth, not red (1000).
            if in_sprite and not in_red:
                want = A[y - 25][x - 222]
            c.expect(f, x, y, want, "2D depth and depth-tested sprite")
    for y in range(10, 30):
        for x in range(250, 270):
            c.expect(f, x, y, white if 255 <= x <= 264 and 15 <= y <= 24 else blue, "LEQUAL")
        for x in range(300, 320):
            c.expect(f, x, y, blue, "LESS hides an equal depth")


def rne(value):
    return int(round(value))  # Python rounds half to even.


def sprite_corners(spec):
    """The Q4 corners the SDK computes for a transformed sprite (binary32)."""
    cx, cy, angle, sx, sy = (f32(v) for v in spec[:5])
    cs, sn = (f32(math.cos(angle)), f32(math.sin(angle))) if angle else (1.0, 0.0)
    hx, hy = f32(f32(0.5 * A_W) * sx), f32(f32(0.5 * A_H) * sy)
    ax, ay, bx, by = f32(hx * cs), f32(hx * sn), f32(-hy * sn), f32(hy * cs)
    corners = [(f32(f32(cx - ax) - bx), f32(f32(cy - ay) - by)), (f32(f32(cx + ax) - bx), f32(f32(cy + ay) - by)),
               (f32(f32(cx + ax) + bx), f32(f32(cy + ay) + by)), (f32(f32(cx - ax) + bx), f32(f32(cy - ay) + by))]
    uv = [(0, 0), (A_W, 0), (A_W, A_H), (0, A_H)]
    return [(rne(f32(x * 16)) / 16, rne(f32(y * 16)) / 16, u, v) for (x, y), (u, v) in zip(corners, uv)]


def sprite_samples(spec):
    """Pixels whose expected value is unambiguous: (x, y, value or None=background).

    Models the two triangles the SDK sends: the snapped corners, with texture
    coordinates interpolated across each triangle."""
    keyed = spec[5]
    corners = sprite_corners(spec)
    for tri in ((0, 1, 2), (0, 2, 3)):
        verts = [corners[i] for i in tri]
        points = [(x, y) for x, y, _, _ in verts]
        for x, y, w, inside, outside in triangle_pixels(points):
            if inside:
                u = sum(wi * v[2] for wi, v in zip(w, verts))
                v = sum(wi * vv[3] for wi, vv in zip(w, verts))
                fu, fv = u - math.floor(u), v - math.floor(v)
                if min(fu, 1 - fu) > 0.01 and min(fv, 1 - fv) > 0.01:
                    texel = A[min(A_H - 1, max(0, int(math.floor(v))))][min(A_W - 1, max(0, int(math.floor(u))))]
                    yield x, y, (None if keyed and texel == KEY else texel)
    # Background: pixels more than a pixel outside the whole quad.
    xs, ys = [p[0] for p in corners], [p[1] for p in corners]
    for y in range(max(0, int(min(ys)) - 3), min(480, int(max(ys)) + 4)):
        for x in range(max(0, int(min(xs)) - 3), min(640, int(max(xs)) + 4)):
            px, py = x + 0.5, y + 0.5
            if all(min(barycentric([(corners[i][0], corners[i][1]) for i in tri], px, py)) < 0 and
                   edge_distance([(corners[i][0], corners[i][1]) for i in tri], px, py) > 1.0
                   for tri in ((0, 1, 2), (0, 2, 3))):
                yield x, y, None


def check_frame1(c, f):
    for y in range(A_H):
        for x in range(A_W):
            c.expect(f, 10 + x, 10 + y, A[y][x], "reference sprite")
            # The identity transform matches the 1:1 sprite bit for bit.
            c.expect(f, 60 + x, 10 + y, A[y][x], "identity transformed sprite")
    for index, spec in enumerate(SPRITES):
        rgb = spec[6]
        for x, y, texel in sprite_samples(spec):
            if texel is None:
                c.expect(f, x, y, 0, f"sprite {index} background")
            elif rgb == 0xFFFFFF:
                c.expect(f, x, y, texel, f"sprite {index}")
            else:
                tint = (rgb & 255, (rgb >> 8) & 255, (rgb >> 16) & 255)
                r8, g8, b8 = (t * k / 255 for t, k in zip(expand(texel), tint))
                c.near(f, x, y, (r8 / 255 * 31, g8 / 255 * 63, b8 / 255 * 31), 1.01, f"tinted sprite {index}")


def barycentric(points, px, py):
    (x0, y0), (x1, y1), (x2, y2) = points
    area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
    l1 = ((px - x0) * (y2 - y0) - (py - y0) * (x2 - x0)) / area
    l2 = ((x1 - x0) * (py - y0) - (y1 - y0) * (px - x0)) / area
    return 1 - l1 - l2, l1, l2


def edge_distance(points, px, py):
    best = 1e9
    for i in range(3):
        (ax, ay), (bx, by) = points[i], points[(i + 1) % 3]
        length = math.hypot(bx - ax, by - ay)
        best = min(best, abs((bx - ax) * (py - ay) - (by - ay) * (px - ax)) / length)
    return best


def triangle_pixels(points):
    xs, ys = [p[0] for p in points], [p[1] for p in points]
    for y in range(max(0, int(min(ys)) - 2), min(480, int(max(ys)) + 3)):
        for x in range(max(0, int(min(xs)) - 2), min(640, int(max(xs)) + 3)):
            px, py = x + 0.5, y + 0.5
            weights = barycentric(points, px, py)
            far = edge_distance(points, px, py) > 1.0
            yield x, y, weights, far and min(weights) > 0, far and min(weights) < 0


def check_frame2(c, f):
    points = [(x / 16, y / 16) for x, y, _ in GOURAUD]
    for x, y, w, inside, _ in triangle_pixels(points):
        if inside:
            want = [sum(wi * ((col >> s) & 255) for wi, (_, _, col) in zip(w, GOURAUD)) for s in (0, 8, 16)]
            c.near(f, x, y, (want[0] / 255 * 31, want[1] / 255 * 63, want[2] / 255 * 31), 1.01, "Gouraud")
    for tri in ((0, 1, 2), (0, 2, 3)):
        verts = [PERSPECTIVE[i] for i in tri]
        points = [(x / 16, y / 16) for x, y, *_ in verts]
        for x, y, w, inside, _ in triangle_pixels(points):
            if not inside:
                continue
            q = sum(wi * v[4] for wi, v in zip(w, verts))
            u = sum(wi * v[2] * v[4] for wi, v in zip(w, verts)) / q
            v = sum(wi * v[3] * v[4] for wi, v in zip(w, verts)) / q
            fu, fv = u - math.floor(u), v - math.floor(v)
            if min(fu, 1 - fu) > 0.01 and min(fv, 1 - fv) > 0.01:
                c.expect(f, x, y, T[int(math.floor(v)) % 32][int(math.floor(u)) % 32], "perspective texture")
    points = [(x / 16, y / 16) for x, y in OFFSCREEN]
    for x, y, _, inside, outside in triangle_pixels(points):
        if inside or (outside and x < 300 and y < 260):
            c.expect(f, x, y, 0x07E0 if inside else 0, "flat triangle clipped at the screen edge")
    for x, y, _, inside, outside in triangle_pixels([(500, 20), (520, 100), (600, 30)]):
        c.expect(f, x, y, 0, "culled triangle")
    for x, y, _, inside, outside in triangle_pixels([(500, 120), (520, 200), (600, 130)]):
        if inside or outside:
            c.expect(f, x, y, 0xFFFF if inside else 0, "unculled counterclockwise triangle")


def check_frame3(c, f, previous):
    for y in range(8, 62):
        for x in range(8, 62):
            want = 0
            if 10 <= x <= 59 and 10 <= y <= 59:
                want = 0xF800
            if 30 <= x < 30 + A_W and 30 <= y < 30 + A_H:
                want = A[y - 30][x - 30]
            if 45 <= x <= 54 and 35 <= y <= 44:
                want = 0xFFFF
            c.expect(f, x, y, want, "blit ordered between draws")
    for y in range(80):
        for x in range(100):
            c.expect(f, 100 + x, 100 + y, int(previous[260 + y, 300 + x]), "copy of the previous frame")
    for y in range(195, 212):
        for x in range(190, 216):
            inside = 200 <= x < 208 and 200 <= y < 205
            c.expect(f, x, y, A[y - 198][x - 195] if inside else 0, "clipped blit")
    for y in range(4):
        for x in range(6):
            c.expect(f, 260 + x, 200 + y, A[3 + y][5 + x], "blit of an image part")


def check_sprite_frame(c, f, image, label):
    for y in range(len(image)):
        for x in range(len(image[0])):
            c.expect(f, 10 + x, 10 + y, image[y][x], label)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True, help="Nano-20K-GPU checkout with built oracle objects")
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--png", type=Path, help="also write the frames as PNG files here")
    args = parser.parse_args()
    out = ROOT / "build/draw-sdk"
    frames_dir = out / "frames"
    frames_dir.mkdir(parents=True, exist_ok=True)
    for old in frames_dir.glob("frame*.raw"):
        old.unlink()
    compiler = args.compiler.resolve()
    source = out / "draw_sdk_features.tc"
    binary = source.with_suffix(".narm")
    source.write_text(program(), encoding="utf-8")
    # The SDK first: the compiler folder may hold an older narm_gpu.tch.
    subprocess.run([str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-I", str(ROOT / "sdk"),
                    "-I", str(compiler.parent), "-o", str(binary)], check=True)
    capture = Capture()
    status = execute(binary, capture.setup, budget=400_000_000)
    assert status == 0, f"test program failed with code {status}"
    trace = out / "draw_sdk_features.gdcmd"
    trace.write_bytes(capture.trace())
    replay = build_replay(args.gpu.resolve(), out)
    result = subprocess.run([str(replay), str(trace), str(frames_dir)], capture_output=True, text=True)
    assert result.returncode == 0, f"oracle replay failed ({result.returncode}): {result.stdout}{result.stderr}"
    frames = load_frames(frames_dir)
    assert len(frames) == 8, len(frames)

    # Image uploads per frame (bytes into the image area).
    pitch_a = 64  # 20 wide -> 32-texel texture rows
    expected = [16 * pitch_a, 0, 32 * 64, 0, 2 * pitch_a, 0, 16 * pitch_a, 8 * 16]
    assert capture.image_bytes[:8] == expected, (capture.image_bytes, expected)

    c = Checker()
    check_frame0(c, frames[0])
    check_frame1(c, frames[1])
    check_frame2(c, frames[2])
    check_frame3(c, frames[3], frames[2])
    check_sprite_frame(c, frames[4], A_CHANGED, "changed rows")
    check_sprite_frame(c, frames[5], A_CHANGED, "resident image")
    check_sprite_frame(c, frames[6], A_CHANGED, "image uploaded again")
    check_sprite_frame(c, frames[7], B, "image after freeing")
    if args.png:
        from PIL import Image
        args.png.mkdir(parents=True, exist_ok=True)
        for i, frame in enumerate(frames):
            v = frame.astype(np.uint32)
            rgb = np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)
            Image.fromarray(rgb.astype(np.uint8)).save(args.png / f"frame{i}.png")
    if c.failures:
        print("\n".join(c.failures[:40]))
        print(f"FAIL: {len(c.failures)} of {c.checked} checked pixels differ")
        sys.exit(1)
    print(f"PASS draw SDK: {c.checked} pixels in 8 oracle frames (sprites, transformed sprites, "
          f"triangles, copies, clip, depth) and image residency {capture.image_bytes[:8]}")


if __name__ == "__main__":
    main()
