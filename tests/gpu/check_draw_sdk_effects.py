#!/usr/bin/env python3
"""Check the draw SDK's blending and added color.

One scene holds every kind of draw: rectangle, line, glyph mask, sprites with
and without key, a transformed sprite, flat, Gouraud and textured triangles
(joined fans, depth, clipped at the screen edge and by the clip rectangle).
It is drawn solid over black and over white, which gives its colors and the
pixels it covers, and then blended over a picture in each mode. Every pixel of
the blended frames must follow the GPU's formula (GPU_CONTROL.md, "Blending
and added color"), computed here.

Further frames check blending across a flush and where draws overlap, fans
whose halves have different opacities, added color with constant and varying
amounts, fog, and that a solid draw after blending has no effects word.

  python tests/gpu/check_draw_sdk_effects.py --gpu <Nano-20K-GPU checkout>
      [--compiler ../Compiler_For_NARM/narmcc.exe] [--png out_dir]

The checkout needs the effects word (capability feature bit 9) and its
reference objects built.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_draw_sdk as base  # noqa: E402

ROOT = base.ROOT
MODES = [(1, 10), (1, 16), (1, 0), (2, 7), (2, 16), (3, 0)]
ADDED, CORNER, AMOUNT = (40, 200, 255), (200, 100, 30), 90


def packed(rgb):
    return rgb[0] | rgb[1] << 8 | rgb[2] << 16


PROGRAM = r"""
#include "narm.tch"
%(defines)s
#include "narm_gpu_draw.tch"
unsigned short pixels[32 * 32], backPixels[64 * 64], white[4];
struct GpuDrawImage image, back, blank;
uint glyph[2] = {0xF99F9990u, 0};
struct GpuDrawVertex v[4];

void vertex(int i, int x, int y, uint z, uint rgb, float u, float w, float q) {
    v[i].x = x; v[i].y = y; v[i].z = z << 8; v[i].rgb = rgb; v[i].u = u; v[i].v = w; v[i].q = q;
}
void quad(int x, int y, uint flags, uint shade, uint rgb, struct GpuDrawImage *texture) {
    for (int i = 0; i < 4; ++i) { v[i].x += x * 16; v[i].y += y * 16; }
    gpu_draw_triangle_ex(&v[0], &v[1], &v[2], flags, shade, rgb, texture, 0, 0xF81Fu);
    gpu_draw_triangle_ex(&v[0], &v[2], &v[3], flags, shade, rgb, texture, 0, 0xF81Fu);
    for (int i = 0; i < 4; ++i) { v[i].x -= x * 16; v[i].y -= y * 16; }
}
void corners(uint a, uint b, uint c, uint d) {
    vertex(0, 3, 5, 1000u, a, 0.0f, 0.0f, 1.0f);
    vertex(1, 1500, 60, 2000u, b, 32.0f, 0.0f, 0.5f);
    vertex(2, 1400, 1100, 3000u, c, 32.0f, 32.0f, 0.25f);
    vertex(3, 70, 1000, 2500u, d, 0.0f, 32.0f, 0.5f);
}
// Nothing in it overlaps.
void scene(void) {
    uint depth = NARM_GPU_COLOR_WRITE | NARM_GPU_DEPTH_TEST | NARM_GPU_DEPTH_WRITE;
    gpu_draw_rect(5, 5, 100, 70, 0x3060C0u);
    gpu_draw_line(110, 5, 180, 60, 0x20F0F0u);
    gpu_draw_mask(190, 5, 4, 7, glyph, 2, 0xE040FFu);
    gpu_draw_sprite(&image, 230, 10, GPU_DRAW_NO_KEY);
    gpu_draw_sprite(&image, 270, 10, 0xF81Fu);
    gpu_draw_sprite_ex(&image, 360.0f, 45.0f, 0.5f, 1.5f, 1.3f, 0xF81Fu, 0x80FFC0u);
    gpu_draw_set_2d_depth(NARM_GPU_DEPTH_TEST, 500u);
    gpu_draw_rect(420, 5, 470, 40, 0x90A000u);
    gpu_draw_line(420, 50, 470, 64, 0x00FF80u);
    gpu_draw_sprite(&image, 480, 10, 0xF81Fu);
    gpu_draw_set_2d_depth(0, 0);
    corners(0x0000FFu, 0x00FF00u, 0xFF0000u, 0xFFFFFFu);
    quad(5, 100, NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_FLAT, 0x705030u, 0);
    quad(110, 100, depth, NARM_GPU_SHADE_FLAT, 0x30C050u, 0);
    quad(215, 100, NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_GOURAUD, 0, 0);
    quad(320, 100, depth, NARM_GPU_SHADE_GOURAUD, 0, 0);
    quad(425, 100, depth, NARM_GPU_SHADE_TEXTURE_REPLACE, 0, &image);
    quad(5, 200, depth | NARM_GPU_COLOR_KEY, NARM_GPU_SHADE_TEXTURE_FLAT_MODULATE, 0x80C0FFu, &image);
    quad(110, 200, depth | NARM_GPU_COLOR_KEY, NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE, 0, &image);
    quad(-40, 300, depth, NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE, 0, &image);
    quad(600, 420, NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_GOURAUD, 0, 0);
    gpu_draw_set_clip(230, 215, 60, 40);
    quad(215, 200, depth, NARM_GPU_SHADE_FLAT, 0x9040F0u, 0);
    gpu_draw_set_clip(335, 215, 60, 40);
    quad(320, 200, depth | NARM_GPU_COLOR_KEY, NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE, 0, &image);
    gpu_draw_set_clip(440, 215, 60, 40);
    gpu_draw_line(430, 210, 520, 260, 0xFFFFFFu);
    gpu_draw_reset_clip();
}
void picture(uint clear) {
    gpu_draw_clear(clear);
    for (int y = 0; y < 480; y += 64) for (int x = 0; x < 640; x += 64) gpu_draw_sprite(&back, x, y, GPU_DRAW_NO_KEY);
}
int finish(void) { return gpu_draw_present() && !gdFault; }

int main(void) {
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x)
        pixels[y * 32 + x] = (x / 4 + y / 4) %% 5 == 0 ? 0xF81F : (unsigned short)(x << 11 | (y * 2) << 5 | ((x ^ y) & 31));
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x)
        backPixels[y * 64 + x] = (unsigned short)((x >> 1) << 11 | y << 5 | (((x + y) >> 1) & 31));
    for (int i = 0; i < 4; ++i) white[i] = 0xFFFF;
    if (!gpu_draw_image_create(&image, pixels, 32, 32) || !gpu_draw_image_create(&back, backPixels, 64, 64) ||
        !gpu_draw_image_create(&blank, white, 2, 2)) return 1;
    // 0, 1: the scene solid over black and white. 2: the picture.
    gpu_draw_clear(0); scene(); if (!finish()) return 2;
    gpu_draw_clear(0xFFFFFFu); scene(); if (!finish()) return 3;
    picture(0x000008u); if (!finish()) return 4;
    // 3..: the scene blended over the picture.
    uint modes[12] = {%(modes)s};
    for (uint i = 0; i < 6u; ++i) {
        picture((i + 2u) << 3);
        gpu_draw_set_blend(modes[i * 2], modes[i * 2 + 1]);
        scene();
        gpu_draw_set_blend(NARM_GPU_BLEND_REPLACE, 0);
        if (!finish()) return 5;
    }
    // 9: overlapping draws, a flush between them, and a solid draw on top.
    picture(0x000048u);
    gpu_draw_set_blend(NARM_GPU_BLEND_OPACITY, 8);
    gpu_draw_rect(100, 100, 299, 299, 0x0000FFu);
    gpu_draw_rect(200, 200, 399, 399, 0x00FF00u);
    gpu_draw_flush();
    gpu_draw_set_blend(NARM_GPU_BLEND_ADDITIVE, 99);
    gpu_draw_rect(250, 150, 349, 349, 0x400000u);
    gpu_draw_set_blend(7, 3);
    gpu_draw_rect(500, 0, 509, 9, 0x400000u);
    gpu_draw_set_blend(NARM_GPU_BLEND_REPLACE, 5);
    gpu_draw_rect(260, 160, 269, 169, 0x00FF00u);
    if (!finish()) return 6;
    // 10: a fan whose halves have different opacities stays two records.
    gpu_draw_clear(0x000050u);
    corners(0, 0, 0, 0);
    gpu_draw_set_blend(NARM_GPU_BLEND_OPACITY, 8);
    gpu_draw_triangle_ex(&v[0], &v[1], &v[2], NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_FLAT, 0xFFFFFFu, 0, 0, 0);
    gpu_draw_set_blend(NARM_GPU_BLEND_OPACITY, 4);
    gpu_draw_triangle_ex(&v[0], &v[2], &v[3], NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_FLAT, 0xFFFFFFu, 0, 0, 0);
    // Nothing to blend: no color is written.
    gpu_draw_triangle_ex(&v[0], &v[2], &v[3], NARM_GPU_DEPTH_WRITE, NARM_GPU_SHADE_FLAT, 0, 0, 0, 0);
    gpu_draw_set_blend(NARM_GPU_BLEND_REPLACE, 0);
    if (!finish()) return 7;
    // 11: the plain texture; the same with one corner color, a constant
    // amount, then amount 0 (no effects word), then blended as well.
    uint texture = NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE, lit = %(corner)du, some = %(amount)du << 24;
    gpu_draw_clear(0x000058u);
    corners(0, 0, 0, 0);
    quad(10, 10, NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_TEXTURE_REPLACE, 0, &image);
    gpu_draw_set_added_color(%(added)du);
    corners(lit | some, lit | some, lit | some, lit | some);
    quad(110, 10, NARM_GPU_COLOR_WRITE, texture, 0, &image);
    corners(lit, lit, lit, lit);
    quad(210, 10, NARM_GPU_COLOR_WRITE, texture, 0, &image);
    corners(lit | some, lit | some, lit | some, lit | some);
    gpu_draw_set_blend(NARM_GPU_BLEND_OPACITY, 6);
    quad(310, 10, NARM_GPU_COLOR_WRITE, texture, 0, &image);
    gpu_draw_set_blend(NARM_GPU_BLEND_REPLACE, 0);
    if (!finish()) return 8;
    // 12: white added to black by varying amounts equals a white texture lit
    // by those amounts, also when clipped at the screen edges.
    gpu_draw_clear(0x000060u);
    gpu_draw_set_added_color(0xFFFFFFu);
    uint depth = NARM_GPU_COLOR_WRITE | NARM_GPU_DEPTH_TEST;
    corners(0, 0x50000000u, 0xFF000000u, 0x90000000u);
    quad(10, 10, depth, texture, 0, &blank); quad(-50, 150, depth, texture, 0, &blank);
    gpu_draw_set_added_color(0);
    corners(0, 0x505050u, 0xFFFFFFu, 0x909090u);
    quad(10, 250, depth, texture, 0, &blank); quad(-50, 380, depth, texture, 0, &blank);
    if (!finish()) return 9;
    // 13: fog. None, half and full, over a white texture.
    gpu_draw_clear(0x000068u);
    gpu_draw_set_added_color(0x804020u);
    uint fogs[3] = {0, 128u, 999u};
    for (int i = 0; i < 3; ++i) {
        uint c = gpu_draw_fog(0x2040FFu, fogs[i]);
        corners(c, c, c, c);
        quad(10 + i * 100, 10, NARM_GPU_COLOR_WRITE, texture, 0, &blank);
    }
    // Untextured triangles ignore amounts.
    corners(0xFF0000FFu, 0xFF0000FFu, 0x100000FFu, 0xFF0000FFu);
    quad(310, 10, NARM_GPU_COLOR_WRITE, NARM_GPU_SHADE_GOURAUD, 0, 0);
    gpu_draw_set_added_color(0);
    if (!finish()) return 10;
    return 0;
}
"""
VARIANTS = {"records in PSRAM": "",
            "small hot staging": "#define GD_HOT_RECORD_WORDS 200u\n#define GD_HOT_REFS 300u"}


def split(p):
    p = np.asarray(p).astype(np.int64)
    return p >> 11, p >> 5 & 63, p & 31


def join(r, g, b):
    return r << 11 | g << 5 | b


def widen(p):
    r, g, b = split(p)
    return r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2


def pack(rgb):
    return join(rgb[0] >> 3, rgb[1] >> 2, rgb[2] >> 3)


def blend(old, new, mode, opacity):
    out = []
    for o, n, w, top in zip(split(old), split(new), widen(new), (31, 63, 31)):
        a = 0 if mode == 3 else 16 * opacity
        b = 256 - a if mode == 1 else 256 if mode == 2 else w + (w >> 7)
        out.append(np.minimum(top, (n * a + o * b + 128) >> 8))
    return join(*out)


def modulate_add(texel, corner, added, amount):
    return pack([np.minimum(255, (t * c + a * amount + 127) // 255) for t, c, a in zip(widen(texel), corner, added)])


def check(frames, passes, failures):
    checked = 0

    def same(got, want, label):
        nonlocal checked
        got, want = np.broadcast_arrays(np.asarray(got).astype(np.int64), want)
        checked += got.size
        wrong = int(np.count_nonzero(got != want))
        if wrong:
            failures.append(f"{label}: {wrong} of {got.size} pixels differ")

    f = [frame.astype(np.int64) for frame in frames]
    covered = f[0] == f[1]
    # Every draw must be there: a point or box inside each one.
    for x, y, w, h in ((5, 5, 96, 66), (110, 5, 71, 56), (190, 5, 8, 14), (230, 10, 32, 32), (270, 10, 32, 32),
                       (340, 25, 40, 40), (420, 5, 51, 36), (420, 50, 51, 15), (480, 10, 32, 32),
                       *((5 + 105 * i, 100, 90, 60) for i in range(5)), (5, 200, 90, 60), (110, 200, 90, 60),
                       (0, 300, 50, 60), (600, 420, 40, 60), (230, 215, 60, 40), (335, 215, 60, 40),
                       (440, 215, 60, 40)):
        if not covered[y:y + h, x:x + w].any():
            failures.append(f"nothing drawn at ({x},{y})")
    if not 40000 < covered.sum() < 120000:
        failures.append(f"the scene covers {covered.sum()} pixels")
    for i, (mode, opacity) in enumerate(MODES):
        same(f[3 + i], np.where(covered, blend(f[2], f[0], mode, opacity), f[2]), f"blend mode {mode} opacity {opacity}")
    if np.array_equal(f[3], f[2]) or np.array_equal(f[6], f[2]) or np.array_equal(f[8], f[2]):
        failures.append("blending changed nothing")

    want = f[2].copy()

    def rect(x0, y0, x1, y1, rgb, mode, opacity):
        part = want[y0:y1 + 1, x0:x1 + 1]
        part[:] = blend(part, np.full(part.shape, pack(rgb)), mode, opacity) if mode else pack(rgb)
    rect(100, 100, 299, 299, (255, 0, 0), 1, 8)
    rect(200, 200, 399, 399, (0, 255, 0), 1, 8)
    rect(250, 150, 349, 349, (0, 0, 64), 2, 16)
    rect(500, 0, 509, 9, (0, 0, 64), 2, 16)
    rect(260, 160, 269, 169, (0, 255, 0), 0, 0)
    same(f[9], want, "overlap across a flush")

    bg = pack((0x50, 0, 0))
    for x, y, opacity in ((60, 15, 8), (20, 50, 4)):
        same(f[10][y, x], blend(bg, 0xFFFF, 1, opacity), f"fan half with opacity {opacity}")

    bg = pack((0x58, 0, 0))
    box = lambda n, x, y: f[n][y:y + 75, x:x + 95]
    plain = box(11, 10, 10)
    inside = plain != bg
    lit = modulate_add(plain, CORNER, ADDED, AMOUNT)
    same(box(11, 110, 10), np.where(inside, lit, bg), "constant added color")
    same(box(11, 210, 10), np.where(inside, modulate_add(plain, CORNER, ADDED, 0), bg), "added color with amount 0")
    same(box(11, 310, 10), np.where(inside, blend(bg, lit, 1, 6), bg), "added color, then opacity")
    same(f[12][10:90], f[12][250:330], "varying amounts")
    same(f[12][150:230], f[12][380:460], "varying amounts, clipped")
    if len(np.unique(f[12][10:90])) < 20 or len(np.unique(f[12][150:230])) < 20:
        failures.append("the amounts do not vary")
    fog = [(255, 64, 32), tuple((c * 127 + 127) // 255 + (a * 128) / 255 for c, a in zip((255, 64, 32), (32, 64, 128))),
           (32, 64, 128)]
    for i, rgb in enumerate(fog):
        same(f[13][50, 50 + 100 * i], pack([int(c + 0.5) for c in rgb]), f"fog {i}")
    same(f[13][50, 350], pack((255, 0, 0)), "amounts on an untextured triangle")

    # Record lengths. Solid draws carry no effects word and fans still join.
    solid, blended = passes[0], passes[3][-len(passes[0]):]
    if [w + 1 for w, _ in solid] != [w for w, _ in blended]:
        failures.append(f"blended records are not one word longer: {solid} {blended}")
    if sum(h >> 26 & 1 for _, h in solid) < 5 or [h for _, h in solid] != [h for _, h in blended]:
        failures.append("fans join differently when blended")
    # Frame 9 has two passes, so frame n's pass is n + 1 from there on.
    if [w for w, _ in passes[11]] != [5, 5, 7]:
        failures.append(f"mixed fan records {passes[11]}")
    if [w for w, _ in passes[12]] != [14, 14, 18, 18, 14, 14, 18, 18]:
        failures.append(f"added color records {passes[12]}")
    return checked


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--gpu", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, default=ROOT.parent / "Compiler_For_NARM/narmcc.exe")
    parser.add_argument("--png", type=Path, help="also write the frames as PNG files here")
    args = parser.parse_args()
    gpu, compiler = args.gpu.resolve(), args.compiler.resolve()
    out = ROOT / "build/draw-sdk-effects"
    frames_dir = out / "frames"
    frames_dir.mkdir(parents=True, exist_ok=True)
    replay = out / ("replay_effects.exe" if os.name == "nt" else "replay_effects")
    subprocess.run(["g++", "-std=c++17", "-O2", "-static", "-I", str(gpu / "reference/include"),
                    str(ROOT / "tests/gpu/replay_effects.cpp"),
                    *(str(gpu / "build" / (o + ".o")) for o in base.OBJECTS), "-o", str(replay)], check=True)
    failures, checked = [], 0
    for name, defines in VARIANTS.items():
        for old in frames_dir.glob("frame*.raw"):
            old.unlink()
        source = out / "draw_sdk_effects.tc"
        binary = source.with_suffix(".narm")
        source.write_text(PROGRAM % {
            "defines": defines, "modes": ", ".join(f"{m}, {o}" for m, o in MODES), "corner": packed(CORNER),
            "amount": AMOUNT, "added": packed(ADDED)}, encoding="utf-8")
        subprocess.run([str(compiler), str(source), "-O3", "--stack-bytes", "16384", "-I", str(ROOT / "sdk"),
                        "-I", str(compiler.parent), "-o", str(binary)], check=True, capture_output=True)
        capture = base.Capture()
        status = base.execute(binary, capture.setup, budget=400_000_000)
        assert status == 0, f"{name}: test program failed with code {status}"
        trace = out / "draw_sdk_effects.gdcmd"
        trace.write_bytes(capture.trace())
        result = subprocess.run([str(replay), str(trace), str(frames_dir)], capture_output=True, text=True)
        assert result.returncode == 0, f"{name}: replay failed: {result.stdout[-300:]}{result.stderr}"
        passes = [[(int(w), int(h, 16)) for w, h in (r.split(":") for r in line.split()[1:])]
                  for line in result.stdout.splitlines()]
        frames = base.load_frames(frames_dir)
        assert len(frames) == 14, len(frames)
        found = []
        checked += check(frames, passes, found)
        failures += [f"{name}: {text}" for text in found]
    if args.png:
        from PIL import Image
        args.png.mkdir(parents=True, exist_ok=True)
        for i, frame in enumerate(frames):
            Image.fromarray(np.stack(widen(frame), -1).astype(np.uint8)).save(args.png / f"frame{i}.png")
    if failures:
        print("FAIL: " + "\n".join(failures))
        sys.exit(1)
    print(f"PASS draw SDK effects: {checked} pixels follow the GPU's blending and added-color formulas")


if __name__ == "__main__":
    main()
