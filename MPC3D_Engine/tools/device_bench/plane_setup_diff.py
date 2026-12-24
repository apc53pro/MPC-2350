"""Differential test: the draw SDK's word-pair plane setup (gd_plane_fast and
helpers in sdk/narm_gpu_draw.tch) against the original long long version
(narm_gpu_draw.tch.bak-20261124), compiled natively, on random triangles.
  python tools/device_bench/plane_setup_diff.py [--count 2000000]
"""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SDK = ROOT / "MPC-2350_Firmware" / "sdk"
if not SDK.is_dir():
    SDK = ROOT / "sdk"  # the engine is inside the firmware repository


def section(text, start, end):
    a = text.index(start)
    b = text.index(end, a)
    return text[a:b]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--count", type=int, default=2000000)
    args = ap.parse_args()
    new = (SDK / "narm_gpu_draw.tch").read_text(encoding="utf-8")
    old = (SDK / "narm_gpu_draw.tch.bak-20261124").read_text(encoding="utf-8")
    new_code = section(new, "GD_HOT int gd_round_even", "#ifdef GD_EXACT_SETUP")
    old_code = section(old, "GD_HOT int gd_round_even", "#ifdef GD_EXACT_SETUP")
    names = set(re.findall(r"\b(gd_[a-z0-9_]+)\s*\(", old_code)) | {"gdExactFallbacks"}
    for n in sorted(names, key=len, reverse=True):
        old_code = re.sub(r"\b" + n + r"\b", "old_" + n, old_code)
    program = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
typedef unsigned uint;
#define GD_HOT static
""" + new_code + "\n" + old_code + r"""
static uint64_t state = 88172645463325252ull;
static uint64_t rnd(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return state; }
static long long range(long long lo, long long hi) { return lo + (long long)(rnd() % (uint64_t)(hi - lo + 1)); }
int main(int argc, char **argv) {
    long count = 0; sscanf(argv[1], "%ld", &count);
    long bad = 0, fallbacks = 0, rejected = 0;
    for (long i = 0; i < count; ++i) {
        int x0 = (int)range(0, 10240), y0 = (int)range(0, 7680), x1, y1, x2, y2;
        int kind = (int)(rnd() % 4);
        if (kind == 0) {   // sliver
            x1 = (int)range(0, 10240); y1 = (int)range(0, 7680);
            x2 = x1 + (int)range(-3, 3); y2 = y1 + (int)range(-3, 3);
        } else if (kind == 1) {   // small
            x1 = x0 + (int)range(-64, 64); y1 = y0 + (int)range(-64, 64);
            x2 = x0 + (int)range(-64, 64); y2 = y0 + (int)range(-64, 64);
        } else {
            x1 = (int)range(0, 10240); y1 = (int)range(0, 7680);
            x2 = (int)range(0, 10240); y2 = (int)range(0, 7680);
        }
        int dx1 = x1 - x0, dy1 = y1 - y0, dx2 = x2 - x0, dy2 = y2 - y0;
        int area = dx1 * dy2 - dy1 * dx2;
        if (area == 0) continue;
        if (area < 0) { int t = dx1; dx1 = dx2; dx2 = t; t = dy1; dy1 = dy2; dy2 = t; area = -area; }
        int sx = (int)range(-10240, 10240), sy = (int)range(-7680, 7680);
        long long lim = (rnd() % 3 == 0) ? (1ll << 40) : (rnd() % 2 ? (1ll << 36) : (1ll << 24));
        long long a = range(-lim, lim), b, c;
        if (rnd() % 4 == 0) { b = a + range(-1000, 1000); c = a + range(-1000, 1000); }
        else { b = range(-lim, lim); c = range(-lim, lim); }
        uint wa[2] = {(uint)a, (uint)((unsigned long long)a >> 32)};
        uint wb[2] = {(uint)b, (uint)((unsigned long long)b >> 32)};
        uint wc[2] = {(uint)c, (uint)((unsigned long long)c >> 32)};
        uint pn[6], po[6];
        memset(pn, 0xa5, sizeof pn); memset(po, 0xa5, sizeof po);
        uint before = gdExactFallbacks;
        int rn = gd_plane_fast(pn, wa, wb, wc, dx1, dy1, dx2, dy2, sx, sy, area);
        int ro = old_gd_plane_fast(po, a, b, c, dx1, dy1, dx2, dy2, sx, sy, area);
        fallbacks += gdExactFallbacks != before;
        rejected += !rn;
        if (rn != ro || (rn && memcmp(pn, po, sizeof pn))) {
            if (bad < 5) printf("mismatch: a=%lld b=%lld c=%lld d=(%d,%d,%d,%d) s=(%d,%d) area=%d ret %d/%d\n",
                                a, b, c, dx1, dy1, dx2, dy2, sx, sy, area, rn, ro);
            ++bad;
        }
        // gd_q16 and gd_w_float on their own.
        float f = (float)((double)range(-2000000000ll, 2000000000ll) / (double)(1 + rnd() % 100000));
        uint w[2]; gd_w_q16(w, f);
        long long q = old_gd_q16(f);
        if (w[0] != (uint)q || w[1] != (uint)((unsigned long long)q >> 32)) {
            if (bad < 5) printf("q16 mismatch for %.9g\n", f);
            ++bad;
        }
        long long v = range(-(1ll << 54), 1ll << 54);
        uint wv[2] = {(uint)v, (uint)((unsigned long long)v >> 32)};
        float fn = gd_w_float(wv), fo = old_gd_i64_float(v);
        if (memcmp(&fn, &fo, 4)) { if (bad < 5) printf("float mismatch for %lld\n", v); ++bad; }
    }
    printf("%ld cases, %ld mismatches (%ld exact-setup fallbacks, %ld rejected planes)\n", count, bad, fallbacks, rejected);
    return bad != 0;
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "diff.c"
        exe = Path(tmp) / "diff.exe"
        src.write_text(program)
        subprocess.run(["gcc", "-O2", "-ffp-contract=off", "-fwrapv", "-o", str(exe), str(src)], check=True)
        r = subprocess.run([str(exe), str(args.count)])
        raise SystemExit(r.returncode)


if __name__ == "__main__":
    main()
