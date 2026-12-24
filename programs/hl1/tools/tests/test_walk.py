import struct
import unittest

from build_hl1 import build_walk, copy_card_files
from narm_emu import Emu
from make_font import rows
from tests.fixtures import TempCase
from tests.test_pc_move import MAPS

W, L, F1, ENTER, UP, ESCAPE = 0x1A, 0x0F, 0x3A, 0x28, 0x52, 0x29
START = {"first_map": b"c1a0\0"}


def leave(frame):
    """The keys that end the program from a game: the menu, its last entry, and yes."""
    return {ESCAPE: [(frame, frame)], UP: [(frame + 2, frame + 2)], ENTER: [(frame + 4, frame + 4), (frame + 6, frame + 6)]}



@unittest.skipUnless(all(m.exists() for m in MAPS), "no converted maps in data/maps")
class WalkTest(TempCase):
    def start(self, maps=MAPS, kind=Emu, **options):
        out = self.tmp / "hl1.narm"
        info = build_walk(out)
        (self.tmp / "hl/maps").mkdir(parents=True, exist_ok=True)
        if maps:
            copy_card_files(self.tmp / "hl", ["c1a0"])
        options = {"values": START, "frames": 200} | options
        emu = kind(out.read_bytes(), root=self.tmp, symbols=info.symbols, **options)
        return emu, emu.run(4_000_000_000)

    def player(self, emu):
        return struct.unpack("<3f", emu.uc.mem_read(emu.address("view_eye"), 12))

    def passes(self, emu):
        return sum(c == 4 for c, _ in emu.commands)

    def test_walk_forward_and_exit(self):
        still, status = self.start(frame_us=50000, keys=leave(12))
        self.assertEqual(status, 0)
        moved, status = self.start(frame_us=50000, keys={W: [(2, 30)]} | leave(34))
        self.assertEqual(status, 0)
        self.assertGreater(self.passes(moved), 30)
        a, b = self.player(still), self.player(moved)
        self.assertGreater(abs(a[0] - b[0]) + abs(a[1] - b[1]), 32)

    def test_new_walls_overlap_drawing(self):
        """The emulator refuses an upload that overwrites what the GPU reads; here, that most need not wait for it."""
        sent = {0x10B: 0, 3: 0}

        class Watch(Emu):
            def _do_gpu(self, command, pointer, words):
                if command in sent and self.frame > 6:
                    address, _, size = self._args(pointer, words)
                    sent[command] += size if address < 0x528000 else 0
                return super()._do_gpu(command, pointer, words)
        self.start(kind=Watch, frame_us=50000, frames=60, keys={W: [(8, 60)]}, mouse={f: (60, 0) for f in range(8, 60)})
        self.assertGreater(sent[0x10B], 9 * sent[3])

    def test_overlay_text(self):
        """The overlay's first line, read back from its records and the uploaded font."""
        emu, _ = self.start(frames=12, keys={F1: [(3, 3)]})
        font = {b"".join(struct.pack("<H", 0xFFFF * (row >> (15 - x) & 1)) for row in glyph for x in range(16)): chr(32 + i)
                for i, glyph in enumerate(rows())}
        address, = struct.unpack("<I", [p for c, p in emu.commands if c == 4][-1])
        table, = struct.unpack_from("<I", emu.vram, address + 20)
        records = set()                                     # of the top row of tiles, as place and words
        for at, count in struct.iter_unpack("<2I", emu.vram[table:table + 20 * 8]):
            records |= {(r & 0x7FFFFF, r >> 24) for r in struct.unpack_from(f"<{count}I", emu.vram, at)}
        text = ""
        for at, words in sorted(records):
            head, texture, *_, corner, _ = struct.unpack_from(f"<{words}I", emu.vram, at)
            if head >> 24 & 3 == 3 and corner >> 20 & 0x3FF == 0:       # a sprite at the top edge
                glyph = (texture & 0x1FFFFF) * 4
                text += font[bytes(emu.vram[glyph:glyph + 512])]
        self.assertRegex(text, r"^\d+\.\dfps\d+\.\dmsc1a0")

    def test_focus_loss_uploads_again(self):
        emu, status = self.start(events={6: 2, 7: 1}, keys=leave(14))
        self.assertEqual(status, 0)
        fonts = sum(c == 3 and p[:4] == struct.pack("<I", 0x7F4000) for c, p in emu.commands)
        self.assertEqual(fonts, 2)

    def test_log(self):
        emu, status = self.start(frame_us=400000, keys={F1: [(3, 3)], L: [(6, 7)]} | leave(36))
        self.assertEqual(status, 0)
        lines = (self.tmp / "hl/walk.txt").read_text().splitlines()
        self.assertGreaterEqual(len(lines), 3)
        columns = len(lines[0].split())
        self.assertTrue(all(len(line.split()) == columns for line in lines[1:]), lines)
        self.assertEqual({line.split()[0] for line in lines[1:]}, {"c1a0"})

    def test_missing_map(self):
        """Back to the menu, which says what is wrong. Its last entry still leaves the program."""
        emu, status = self.start(maps=(), keys={UP: [(6, 6)], ENTER: [(8, 8), (10, 10)]})
        self.assertEqual(status, 0)
        note, = struct.unpack("<I", emu.uc.mem_read(emu.address("trouble"), 4))
        self.assertIn("is not on the SD card", emu._cstr(note))


if __name__ == "__main__":
    unittest.main()
