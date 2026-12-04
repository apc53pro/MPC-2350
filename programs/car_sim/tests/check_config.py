"""Plays DRIVE LAB with a scripted SD card: its settings must survive a
restart (car_sim.cfg), and a failed write must lose nothing.

  python programs/car_sim/tests/check_config.py
"""
from play_car_sim import ROOT, Player, build

CFG, NEW = "/car_sim.cfg", "/car_sim.new"
MASS_PLUS = (330 + 130, 66 + 12 * 18 + 8)       # VEHICLES, MASS KG "+"
RESUME, QUIT = (75, 458), (570, 458)
WRITES = (2, 3, 4, 7)                           # create, delete, rename, write


def writes(p):
    return [entry for entry in p.file_log if entry[0] in WRITES]


def open_menu(p):
    yield from p.tap("ESC")
    yield from p.wait(8)
    assert p.probe(5) == 1, "the menu is not open"


def play(test, files, binary, short=False):
    p = Player(test, files)
    p.short_write = short
    assert p.run(binary) == 0
    return p


def first_run(p):
    yield from p.wait(5)
    assert p.probe(6) == 1250
    yield from open_menu(p)
    yield from p.click(*RESUME)                 # nothing changed: nothing written
    assert p.probe(5) == 0 and not writes(p), p.file_log
    yield from open_menu(p)
    yield from p.click(*MASS_PLUS)
    assert p.probe(6) == 1275
    assert not writes(p), "written while the menu is open"
    yield from p.click(*RESUME)
    assert b"\ncar1.mass=1275\n" in p.files[CFG] and NEW not in p.files
    print("first run: defaults, no write until something changed, then saved")


def second_run(p):
    yield from p.wait(3)
    assert p.probe(6) == 1275, ("mass", p.probe(6))
    yield from open_menu(p)
    yield from p.tap("ESC")                     # Esc closes it: unchanged, no write
    assert p.probe(5) == 0 and not writes(p), p.file_log
    print("second run: the mass is read, closing unchanged writes nothing")


def lock_and_close(p):
    yield from p.wait(3)
    yield from p.tap("L")
    assert p.probe(14) == 1
    assert not writes(p)                        # saved by the close request, after this


def quit_button(p):
    yield from p.wait(3)
    assert p.probe(14) == 1, "the lock was not saved on a close request"
    yield from open_menu(p)
    yield from p.click(*MASS_PLUS)
    yield from p.click(*QUIT)
    yield from p.wait(50)
    raise AssertionError("QUIT did not end the game")


def full_card(p):
    yield from p.wait(3)
    before = p.files[CFG]
    yield from open_menu(p)
    yield from p.click(*MASS_PLUS)
    yield from p.click(*RESUME)
    assert p.files[CFG] == before, "a failed write touched the old file"
    assert p.probe(18) == 1, "no notice"
    yield from p.wait(5)
    p.short_write = False                       # room again: the next close saves it
    yield from open_menu(p)
    yield from p.click(*RESUME)
    assert p.files[CFG] != before and NEW not in p.files
    print("a full card: the old file stays, the HUD says so, the next close saves")


def only_new(p):
    yield from p.wait(3)
    assert p.probe(6) == 1500, "car_sim.new was not read"
    assert CFG in p.files and NEW not in p.files, "car_sim.new did not become car_sim.cfg"
    print("only car_sim.new (power cut): read, and renamed")


def old_and_cut_new(p):
    yield from p.wait(3)
    assert p.probe(6) == 1500, "car_sim.cfg comes first"
    print("car_sim.cfg and a cut car_sim.new: car_sim.cfg is read")


def only_cut_new(p):
    yield from p.wait(3)
    assert p.probe(6) == 1250, "a cut car_sim.new was read"
    assert CFG not in p.files, "a cut car_sim.new became car_sim.cfg"
    print("only a cut car_sim.new (a save that failed part-way): defaults, not kept")


def noise(p):
    yield from p.wait(3)
    assert p.probe(6) == 1250
    print("a damaged and too long car_sim.cfg: defaults")


if __name__ == "__main__":
    binary = build(ROOT / "build/car_sim/play.narm")
    card = {}
    play(first_run, card, binary)
    play(second_run, card, binary)
    play(lock_and_close, card, binary)
    assert b"\ndrive.lock30=1\n" in card[CFG]
    play(quit_button, card, binary)
    assert b"\ncar1.mass=1300\n" in card[CFG], "QUIT did not save"
    play(full_card, card, binary, short=True)
    play(only_new, {NEW: b"car1.mass=1500\n"}, binary)
    play(old_and_cut_new, {CFG: b"car1.mass=1500\n", NEW: b"car1.ma"}, binary)
    play(only_cut_new, {NEW: b"car1.mass=1500\ncar1.mass=13"}, binary)
    play(noise, {CFG: b"\xff\x00=" * 3000}, binary)
    print("PASS: saved settings")
