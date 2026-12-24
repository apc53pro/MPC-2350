"""Run the compiled game's inventory controls and check the resulting hands and belt."""
from play_car_sim import LEFT, RIGHT, ROOT, Player, build
from check_hud import ART, ART_END, art_uploads
from check_weapons import AIM, FOOT, LOOSE, ROUNDS, SHOTS, hands

OPEN, DIGIT, HAND = 65, 66, 67


def check(p, held, slots, second=(0, 0, 0, 0, 0)):
    items = tuple(p.probe(i) for i in range(55, 65))
    assert hands(p) == held and items == slots + second, (hands(p), items, held, slots, second)
    ids = [i for i in items + held + (p.probe(68), p.probe(69)) if i]
    assert len(ids) == len(set(ids)) == 7 - p.probe(LOOSE)


def inventory(p):
    yield from p.wait(10)
    default = (2, 3, 4, 0, 5)
    check(p, (1, 0), default)
    p.key("TAB")
    yield from p.wait(3)
    assert p.probe(OPEN) and not p.probe(HAND)
    pitch = p.probe(34)
    p.motion = [92, 110, 0]
    yield from p.click(169, 438)  # gutter
    yield from p.click(218, 445)  # guns cannot go in gear slots
    check(p, (1, 0), default)
    assert p.probe(34) == pitch
    yield from p.click(115, 450)  # right hand exchanges Glock for M16
    check(p, (2, 0), (1, 3, 4, 0, 5))
    yield from p.click(240, 397)
    assert p.probe(HAND)
    yield from p.click(218, 437)
    check(p, (2, 3), (1, 0, 4, 0, 5))
    yield from p.click(115, 450)  # a magazine cannot displace the Glock
    check(p, (2, 3), (1, 0, 4, 0, 5))
    yield from p.click(319, 441)  # two spares fit in one slot
    check(p, (2, 0), (1, 0, 3, 0, 5), (0, 0, 4, 0, 0))
    yield from p.click(319, 459)
    check(p, (2, 4), (1, 0, 3, 0, 5))
    yield from p.click(419, 449)
    # A press and release between rendered frames still count as one click.
    p.mouse[:2] = [519, 447]
    p.button(LEFT)
    p.button(LEFT, False)
    yield from p.wait(3)
    check(p, (2, 5), (1, 0, 3, 4, 0))
    p.key("TAB", False)
    yield from p.wait(3)
    yield from p.tap("F")
    yield from p.tap("2")  # move the case to slot 2
    check(p, (0, 2), (1, 5, 3, 4, 0))
    yield from p.tap("F")
    yield from p.wait(12)
    assert not p.probe(SHOTS) and not p.probe(AIM)
    p.key("2")
    yield from p.wait(2)
    assert p.probe(DIGIT) == 2
    p.button(LEFT)
    yield from p.wait(2)
    p.key("2", False)
    yield from p.wait(10)
    assert not p.probe(AIM) and not p.probe(SHOTS)
    p.button(LEFT, False)
    check(p, (2, 5), (1, 0, 3, 4, 0))
    p.key("1")
    p.button(RIGHT)
    yield from p.wait(3)
    p.key("1", False)
    yield from p.wait(16)
    check(p, (1, 5), (2, 0, 3, 4, 0))
    assert not p.probe(AIM) and not p.probe(SHOTS) and p.probe(ROUNDS) == 12
    p.button(RIGHT, False)
    yield from p.wait(3)
    yield from p.tap("E")
    assert not p.probe(FOOT)
    yield from p.tap("F")
    check(p, (1, 5), (2, 0, 3, 4, 0))
    yield from p.tap("B")
    check(p, (1, 0), default)
    p.key("TAB")
    yield from p.wait(3)
    p.lose_focus(sleeps=3)
    yield from p.wait(6)
    assert not p.probe(OPEN)
    p.key("TAB", False)
    yield from p.wait(3)
    check(p, (1, 0), default)


if __name__ == "__main__":
    game = Player(inventory)
    assert game.run(build(ROOT / "build/car_sim/inventory_play.narm")) == 0
    assert all(f["passes"] == 1 for f in game.frames if not f["again"])
    uploads = [n for n in art_uploads(game) if n]
    assert uploads == [ART_END-ART, ART_END-ART], uploads
    print("PASS: both hands, pointer, magazine stacks, keys, trigger guard, vehicles, focus and GPU uploads")
