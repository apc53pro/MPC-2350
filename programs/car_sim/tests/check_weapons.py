"""Exercise the compiled on-foot controls, real fixed steps and GPU passes."""
from play_car_sim import LEFT, RIGHT, ROOT, Player, build

FOOT, LIMP = 19, 22
GUN, AIM, SHOTS, ROUNDS, HIT, RELOAD, BORE_Y, BORE_X = range(35, 43)
MAIN, OFF, LOOSE, OFF_ROUNDS, LINKS, THROW = range(43, 49)
PALM = 80


def hands(p):
    return p.probe(MAIN), p.probe(OFF)


def opposite(p, key):
    p.key("SHIFT")
    yield from p.tap(key)
    p.key("SHIFT", False)
    yield


def firing(p):
    yield from p.wait(12)
    assert hands(p) == (1, 0) and p.probe(LINKS) == 3 and p.probe(PALM) == 13
    assert p.probe(ROUNDS) == 12 and not p.probe(AIM)
    low = p.probe(BORE_Y)
    p.button(LEFT)
    yield from p.wait(2)
    assert p.probe(SHOTS) == 1 and p.probe(HIT) == 0
    assert p.probe(BORE_Y) > low+8, (low, p.probe(BORE_Y))
    yield from p.wait(12)
    assert p.probe(SHOTS) == 1 and abs(p.probe(BORE_Y)-low) < 4
    p.button(LEFT, False)
    p.button(RIGHT)
    yield from p.wait(14)
    assert p.probe(AIM) == 100 and p.probe(SHOTS) == 1
    # A quick tap between polls still fires once while sighted.
    p.button(LEFT)
    p.button(LEFT, False)
    yield from p.wait(3)
    p.button(RIGHT, False)
    assert p.probe(SHOTS) == 2 and p.probe(ROUNDS) == 10 and p.probe(HIT) == 0
    yield from p.tap("R")
    assert p.probe(RELOAD)
    p.button(LEFT)
    yield from p.wait(24)
    assert p.probe(SHOTS) == 2 and not p.probe(ROUNDS) and hands(p) == (1, 6)
    assert p.probe(OFF_ROUNDS) == 10 and not p.probe(68)
    p.button(LEFT, False)
    yield from opposite(p, "4")
    yield from opposite(p, "3")  # incompatible M16 magazine
    yield from p.tap("R")
    assert not p.probe(RELOAD) and hands(p) == (1, 4)
    yield from opposite(p, "3")
    yield from opposite(p, "2")
    yield from p.tap("R")
    yield from p.wait(21)
    assert p.probe(68) == 3 and p.probe(ROUNDS) == 12 and hands(p) == (1, 0)
    yield from p.tap("1")
    yield from p.wait(12)
    assert hands(p) == (2, 0)
    p.button(LEFT)
    yield from p.wait(16)
    assert 5 <= p.probe(SHOTS) <= 10 and p.probe(ROUNDS) == 26-p.probe(SHOTS)
    p.button(RIGHT)
    yield from p.wait(16)
    assert p.probe(AIM) == 100
    count = p.probe(SHOTS)
    p.lose_focus(sleeps=3)
    yield from p.wait(12)
    assert p.probe(SHOTS) <= count+1, "held trigger resumed after focus loss"
    p.button(RIGHT, False)
    p.button(LEFT, False)
    yield from p.wait(4)
    yield from p.tap("G")
    assert p.probe(LIMP)
    count = p.probe(SHOTS)
    p.button(LEFT)
    yield from p.wait(10)
    assert p.probe(SHOTS) == count
    p.button(LEFT, False)
    print("PASS: hip fire, aim, recoil, both triggers, reload, focus and limp state")


def inventory(p):
    yield from p.wait(10)
    yield from opposite(p, "5")
    yield from p.wait(10)
    assert hands(p) == (1, 5) and p.probe(LINKS) == 6 and not p.probe(PALM)
    yield from p.tap("F")
    assert hands(p) == (5, 1) and p.probe(GUN) == 1 and p.probe(70)
    yield from p.wait(12)
    p.button(LEFT)
    yield from p.wait(4)
    p.button(LEFT, False)
    assert p.probe(SHOTS) == 1 and p.probe(OFF_ROUNDS) == 11
    yield from p.tap("5")
    assert hands(p) == (0, 1) and p.probe(LINKS) == 3 and p.probe(PALM) == 14
    yield from p.tap("F")
    yield from opposite(p, "1")
    yield from p.wait(10)
    p.button(LEFT)
    yield from p.wait(4)
    p.button(LEFT, False)
    assert hands(p) == (1, 2) and p.probe(SHOTS) == 2 and p.probe(OFF_ROUNDS) == 24
    yield from p.tap("F")
    yield from p.wait(10)
    assert hands(p) == (2, 1) and p.probe(OFF_ROUNDS) == 10
    yield from opposite(p, "Q")
    assert hands(p) == (2, 0) and p.probe(LOOSE) == 1
    yield from p.wait(35)
    yield from opposite(p, "1")
    assert hands(p) == (2, 0), "duplicated a dropped item"
    yield from opposite(p, "Q")
    assert hands(p) == (2, 1) and p.probe(OFF_ROUNDS) == 10 and p.probe(LOOSE) == 0
    yield from p.wait(12)
    p.key("Q")
    yield from p.wait(16)
    assert p.probe(THROW) == 2
    p.key("Q", False)
    yield from p.wait(18)
    assert hands(p) == (0, 1) and p.probe(LOOSE) == 1
    yield from p.tap("E")
    assert not p.probe(FOOT)
    p.button(LEFT)
    yield from p.tap("F")
    yield from p.wait(12)
    assert p.probe(FOOT) and hands(p) == (0, 1) and p.probe(SHOTS) == 2
    p.button(LEFT, False)
    yield from p.tap("B")
    assert hands(p) == (1, 0) and p.probe(ROUNDS) == 12 and p.probe(LOOSE) == 0
    print("PASS: independent hands, left trigger, stow, swap, pickup, throw, vehicle and resupply")


if __name__ == "__main__":
    binary = build(ROOT / "build/car_sim/weapons_play.narm")
    for test in (firing, inventory):
        game = Player(test)
        assert game.run(binary) == 0
        assert all(f["passes"] == 1 for f in game.frames if not f["again"])
        registered, started = game.check_voices(game.uc)
        assert registered == 25 and started >= 19, (registered, started)
