"""Switch maps and visit every district through the compiled game's menu."""
from play_car_sim import LEFT, RIGHT, Player, ROOT, build

MENU, MASS, TAB, FOOT, NEAR, SHOTS, LOOSE = 5, 6, 12, 19, 20, 37, 45
CITY, PATCHES, WALLS, OVERFLOW, BROKEN, SHARDS = range(86, 92)


def maps(p):
    yield from p.tap("ESC")
    assert p.probe(MENU)
    yield from p.click(576, 20)
    assert p.probe(TAB) == 5


def check(p, city):
    assert p.probe(CITY) == city and p.probe(FOOT) and p.probe(NEAR) == 0
    assert not p.probe(MENU) and not p.probe(OVERFLOW)
    assert not p.probe(SHOTS) and not p.probe(LOOSE)
    assert not p.probe(BROKEN) and not p.probe(SHARDS)
    assert p.probe(49) == p.probe(50) == 100 and p.probe(38) == 12
    if city:
        assert p.probe(PATCHES) == 0 and p.probe(WALLS) > 100
    else:
        assert p.probe(PATCHES) == 9 and p.probe(WALLS) == 4


def tour(p):
    yield from p.wait(6)
    check(p, 0)
    yield from p.tap("Q")
    assert p.probe(LOOSE)
    yield from p.tap("ESC")
    yield from p.click(460, 290)  # change mass on the vehicles tab
    assert p.probe(MASS) == 1275
    yield from p.click(576, 20)
    yield from p.click(471, 318)
    yield from p.wait(4)
    check(p, 1)
    assert p.probe(MASS) == 1275
    # Clicking the active card resumes the same session.
    yield from p.tap("Q")
    yield from maps(p)
    yield from p.click(471, 318)
    yield from p.wait(3)
    assert p.probe(CITY) and p.probe(LOOSE) and not p.probe(MENU)
    yield from p.tap("B")
    check(p, 1)
    p.key("ALT")
    for i, (x, z) in enumerate(((7.85, -22.7), (-26, 0), (26, 0), (-52, 42),
                                (80.6, -104), (-156, -100), (104, 52), (-52, 156), (0, -156))):
        yield from p.tap(str(i+1))
        assert abs(p.probe(24)-x*1000) < 60 and abs(p.probe(26)-z*1000) < 60, i
        assert p.probe(CITY) and p.probe(FOOT)
    p.key("ALT", False)
    yield from p.tap("B")
    yield from p.tap("E")
    assert not p.probe(FOOT)
    yield from p.tap("5")
    assert abs(p.probe(30)-80600) < 100 and abs(p.probe(32)+104000) < 100
    yield from maps(p)
    yield from p.click(168, 318)
    yield from p.wait(5)
    check(p, 0)
    assert p.probe(MASS) == 1275
    yield from p.tap("E")
    assert not p.probe(FOOT)
    yield from p.tap("2")
    assert abs(p.probe(32)-66000) < 100
    yield from maps(p)
    yield from p.click(471, 318)
    yield from p.wait(5)
    check(p, 1)
    # Look all the way around each location. The dense district views
    # should fit one GPU pass even with both arms and the M16 on screen.
    yield from p.tap("1")
    p.button(RIGHT)
    yield from p.wait(8)
    assert p.probe(35) == 2
    p.button(LEFT)
    yield from p.wait(9)
    assert p.probe(SHOTS) > 0
    p.button(LEFT, False)
    p.button(RIGHT, False)
    for i in range(1, 10):
        p.key("ALT")
        yield from p.tap(str(i))
        p.key("ALT", False)
        for _ in range(10):
            p.motion = [126, 0, 0]
            yield
    yield from p.tap("B")
    yield from p.tap("E")
    assert not p.probe(FOOT)
    for _ in range(5):
        yield from p.tap("C")
        for _ in range(7):
            p.motion = [178, 0, 0]
            yield


def bank_walk(p):
    # Use real controls, with no position writes. The bank faces shortcut 2.
    yield from p.wait(6)
    p.key("ALT")
    yield from p.tap("2")
    p.key("ALT", False)
    yield from p.wait(3)

    def travel(button, axis, stop, run):
        p.key(button)
        p.key("SHIFT", run)
        for _ in range(160):
            if p.probe(axis) > stop:
                break
            yield
        p.key(button, False)
        p.key("SHIFT", False)
        yield from p.wait(8)
        assert p.probe(FOOT) and not p.probe(22) and p.probe(axis) > stop

    yield from travel("W", 26, 11920, True)
    yield from p.tap("E")
    yield from p.wait(10)
    yield from travel("W", 26, 15900, False)
    yield from travel("D", 24, -14700, True)
    yield from travel("W", 26, 31100, False)
    assert 4750 < p.probe(25) < 5150 and p.probe(21)


def bank_window(p):
    yield from p.wait(6)
    p.key("ALT")
    yield from p.tap("2")
    p.key("ALT", False)
    yield from p.wait(3)
    p.key("D")
    for _ in range(70):
        if p.probe(24) > -21600:
            break
        yield
    p.key("D", False)
    p.button(RIGHT)
    yield from p.wait(12)
    assert not p.probe(BROKEN) and not p.probe(SHARDS)
    p.button(LEFT)
    yield
    p.button(LEFT, False)
    yield from p.wait(2)
    p.button(RIGHT, False)
    broken = p.probe(BROKEN)
    assert p.probe(SHOTS) == 1 and broken >= 1
    assert p.probe(SHARDS) == min(72, 24 * broken)
    yield from p.wait(39)
    assert p.probe(BROKEN) == broken and not p.probe(SHARDS)


if __name__ == "__main__":
    p = Player(tour)
    assert p.run(build(ROOT / "build/car_sim/city_play.narm")) == 0
    # Idle menu presents can reuse the last image or just update the pointer.
    assert any(f["passes"] for f in p.frames)
    for frame in p.frames:
        assert not frame["again"] and frame["passes"] <= 1, frame
        if frame["bytes"] > 108:
            assert frame["passes"] == 1, frame
    print("PASS: both maps, reload, settings, respawn, all shortcuts, driving, one GPU pass and art residency")
    bank = build(ROOT / "build/car_sim/bank_walk.narm", "CS_CITY_START=1")
    p = Player(bank_walk)
    assert p.run(bank) == 0
    assert all(not f["again"] and f["passes"] <= 1 for f in p.frames)
    print("PASS: enter the bank from the street and climb to the next floor")
    p = Player(bank_window)
    assert p.run(bank) == 0
    assert all(not f["again"] and f["passes"] <= 1 for f in p.frames)
    print("PASS: aim through the bank window, fire once and leave the frame open after the shards expire")
