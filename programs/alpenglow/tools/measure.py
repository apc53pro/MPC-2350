"""Runs alpenglow.narm under Unicorn and checks the frame it sends to the GPU.

  python tools/measure.py IMAGE.narm MAP [--png out.png] [--reference preview.ppm]

Replays the uploads and copies into a framebuffer (the picture the board would
show), and estimates the render time: every basic block is priced with
Cortex-M33 cycle counts and the uploads with the link rate measured on the
board. The strips are shared among worker processes, so every instruction of
the frame is priced (with --quick a third of them, about 5% off). The estimate
leaves out PSRAM and flash cache misses, and nothing here was timed on a board.
"""
import argparse, collections, re, struct, subprocess, sys, tempfile, os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "MPC3D_Engine/tools/device_bench"))
import device_bench as db  # noqa: E402
from unicorn import UC_HOOK_BLOCK, UC_HOOK_CODE, UcError  # noqa: E402
from unicorn.arm_const import *  # noqa: E402,F403

OBJDUMP = r"C:\Program Files (x86)\Arm GNU Toolchain arm-none-eabi\14.3 rel1\bin\arm-none-eabi-objdump.exe"
WORKERS = 8
QUICK = 3        # --quick prices one strip in this many
LATE = "AG_LATE" in os.environ     # reaches the worker processes


def cost(m, ops):
    m = m.split(".")[0]
    if m.startswith(("sdiv", "udiv")): return 8
    if m.startswith(("vdiv", "vsqrt")): return 14
    if m.startswith(("push", "pop", "ldm", "stm", "vpush", "vpop", "vldm", "vstm")):
        n = 0
        for part in re.findall(r"\{([^}]*)\}", ops):
            for item in part.split(","):
                ab = [int(re.sub(r"\D", "", x) or 14) for x in item.strip().split("-")]
                n += ab[-1] - ab[0] + 1 if len(ab) == 2 else 1
        return 1 + n
    if m.startswith(("ldr", "vldr")): return 2
    return 1


def disassemble(blob, base):
    """address -> (size, cycles), with one more cycle when a VFP result is used at once."""
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as f:
        f.write(blob)
    text = subprocess.run([OBJDUMP, "-D", "-b", "binary", "-marm", "-Mforce-thumb", f"--adjust-vma={base:#x}", f.name],
                          capture_output=True, text=True, check=True).stdout
    os.unlink(f.name)
    table, last = {}, None
    for line in text.splitlines():
        q = re.match(r"\s*([0-9a-f]+):\s+((?:[0-9a-f]{4} ?)+)\s+(\S+)\s*(.*)$", line)
        if not q: continue
        m, ops = q.group(3), q.group(4)
        regs = re.findall(r"\bs\d+\b", ops)
        c = cost(m, ops) + (1 if last and last in regs[1 if not m.startswith(("vcmp", "vstr", "vmov")) else 0:] else 0)
        last = regs[0] if m.startswith("v") and regs and not m.startswith(("vcmp", "vstr")) else None
        table[int(q.group(1), 16)] = (2 * len(q.group(2).split()), c)
    return table


class Run(db.Bench):
    def __init__(self, image, fmap, phase, every=1):
        super().__init__(image, fmap, [], 1)
        self.phase, self.strip, self.handle, self.cycles = phase, 0, None, collections.Counter()
        self.every, self.setup, self.by_strip = every, collections.Counter(), {}
        self.table = {}

    def now_us(self):
        # With --late, every look at the clock finds a second gone.
        self.reads = getattr(self, "reads", 0) + 1
        return self.reads * (1000000 if LATE else 1)

    def price(self, uc, address, size, _):
        info = self.block_info.get(address)
        if info is None:
            c, n, a = 0, 0, address
            if address not in self.table:
                self.block_info[address] = (0, 0, "?")
                return
            while a < address + size:
                s, k = self.table.get(a, (2, 1)); a += s; c += k; n += 1
            info = self.block_info[address] = (c + 1, n, self.fmap.lookup(address))   # +1: refill after a branch
        self.cycles[info[2]] += info[0]
        self.instructions += info[1]

    def gate(self):
        # Strips are priced evenly spaced; worker 0 also prices the setup before them.
        want = (self.strip == 0 and self.phase == 0) or (
            self.strip > 0 and self.strip % self.every == 0 and self.strip // self.every % WORKERS == self.phase)
        if want and self.handle is None:
            self.handle = self.uc.hook_add(UC_HOOK_BLOCK, self.price)
            self.uc.ctl_flush_tb()      # blocks translated before the hook would not call it
        if not want and self.handle is not None:
            self.uc.hook_del(self.handle); self.handle = None
            self.uc.ctl_flush_tb()

    def gpu(self, uc, cmd, ptr, words):
        r = super().gpu(uc, cmd, ptr, words)
        if cmd == 5:
            if self.strip == 0: self.setup, self.cycles = self.cycles, collections.Counter()   # setup, strips 0 and 1
            if self.handle: self.by_strip[self.strip] = sum(self.cycles.values()) - sum(self.by_strip.values())
            self.strip += 1; self.gate()
        return r

    def go(self):
        self.load()
        uc = self.uc
        if self.phase is not None:
            for kind, base in self.loaded.placement.base.items():
                sec = self.loaded.image.section(kind) if hasattr(self.loaded, "image") else None
                if kind in db.narm_image.CODE_SECTIONS and sec and sec.memory_bytes:
                    self.table.update(disassemble(sec.contents, base))
        uc.reg_write(UC_ARM_REG_SP, db.STACK + 0x1F000)
        uc.reg_write(UC_ARM_REG_LR, db.STOP | 1)
        uc.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        self.gate()
        try:
            uc.emu_start(self.entry, db.STOP)
        except UcError as e:
            pc = uc.reg_read(UC_ARM_REG_PC)
            raise RuntimeError(f"{e} at {pc:#x} in {self.fmap.lookup(pc)}")
        return self


def work(job):
    image, fmap, phase, every = job
    r = Run(image, db.FunctionMap(fmap, image), phase, every).go()
    # Everything up to the first strip (grids, plants) runs once: never scaled.
    cycles = r.setup + collections.Counter({k: v * every for k, v in r.cycles.items()})
    return phase, cycles, r.instructions, (r.commands if phase == 0 else None), sum(f["link_bytes"] for f in r.per_frame), sum(r.setup.values()), r.by_strip


def picture(commands):
    heap, frame = bytearray(0x800000), [bytearray(640 * 480 * 2) for _ in range(2)]
    shown = None
    for cmd, data in commands:
        w = struct.unpack_from(f"<{len(data) // 4}I", data) if cmd not in (3, 0x10B) else None
        if cmd in (3, 0x10B):
            at = struct.unpack_from("<I", data)[0]; heap[at:at + len(data) - 4] = data[4:]
        elif cmd == 5:
            a = struct.unpack("<14i", data) if len(data) == 56 else struct.unpack("<14i", heap[0:56])
            kind, _, target, sx, sy, dx, dy, wd, ht, base, iw, ih, pitch, _ = a
            for y in range(ht):
                s = base + (sy + y) * pitch + sx * 2; d = ((dy + y) * 640 + dx) * 2
                frame[target][d:d + wd * 2] = heap[s:s + wd * 2]
        elif cmd == 7:
            shown = frame[w[0]]
    return shown


def rgb(px):
    import numpy as np
    v = np.frombuffer(bytes(px), "<u2").reshape(480, 640).astype(int)
    return np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], 2).astype("uint8")


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("image"); ap.add_argument("map")
    ap.add_argument("--png"); ap.add_argument("--reference")
    ap.add_argument("--profile", action="store_true", help="also print the time each part is done (not with --quick)")
    ap.add_argument("--late", action="store_true", help="make the program believe that it runs late")
    ap.add_argument("--json", help="write the cost of each strip, in ms (not with --quick)")
    ap.add_argument("--quick", action="store_true", help=f"price one strip in {QUICK}"); a = ap.parse_args()
    if a.late: os.environ["AG_LATE"] = "1"
    with ProcessPoolExecutor(WORKERS) as pool:
        out = list(pool.map(work, [(a.image, a.map, p, QUICK if a.quick else 1) for p in range(WORKERS)]))
    cycles = sum((o[1] for o in out), collections.Counter())
    total, link = sum(cycles.values()), out[0][4]
    cpu, up = total / 375e3, link / db.LINK_BYTES_PER_S * 1e3
    for fn, c in cycles.most_common(22):
        print(f"  {c / 375e3:7.1f} ms  {fn}")
    print(f"CPU {cpu:.0f} ms ({total / 1e6:.0f} M cycles)")
    print(f"upload {up:.0f} ms ({link / 1024:.0f} KB) by DMA during the rendering, copies and swap up to 30 ms: "
          f"about {cpu + 30:.0f} ms, or {cpu + up + 30:.0f} ms if nothing overlapped")
    if a.json:
        import json
        Path(a.json).write_text(json.dumps([out[0][5] / 375e3] + [v / 375e3 for _, v in sorted((k, v) for o in out for k, v in o[6].items())]))
    if a.profile:       # when each eighth of the strips is done, for the schedule in alpenglow.tc
        strips, at = {k: v for o in out for k, v in o[6].items()}, out[0][5] / 375e3
        print("done at (ms), by strip: ", end="")
        for k in range(1, max(strips) + 1):
            at += strips.get(k, 0) / 375e3
            if k % 10 == 9 or k == max(strips): print(f"{k}:{at:.0f} ", end="")
        print()
    img = rgb(picture(out[0][3]))
    if a.png:
        from PIL import Image
        Image.fromarray(img).save(a.png)
    if a.reference:
        import numpy as np
        from PIL import Image
        ref = np.asarray(Image.open(a.reference)).astype(int)
        d = np.abs(ref - img).max(2)
        print(f"against the PC preview: {100 * (d == 0).mean():.2f}% identical pixels, mean difference {d.mean():.3f}/255")


if __name__ == "__main__":
    main()
