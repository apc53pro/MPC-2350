"""Plays DRIVE LAB with rebound controls: the throttle on the middle mouse
button and the gear stick on F, set in the program's data (CS_BIND_TEST), must
pull away in 1st; X and R with E held must not disturb either car's engine.

  python programs/car_sim/tests/check_controls.py
"""
from play_car_sim import MIDDLE, RIGHT, ROOT, Player, build


def rebound(p):
    yield from p.wait(3)
    yield from p.tap("E")
    yield from p.wait(30)
    assert p.probe(19) == 0
    p.key("F")                              # the stick's key: the mouse moves it
    yield
    p.motion = [0, -60, 0]
    yield from p.wait(3)
    p.key("F", False)
    yield from p.wait(2)
    assert p.probe(1) == 1, ("gear", p.probe(1))
    p.motion = [0, 500, 0]                  # the stick is not held: the camera's
    yield from p.wait(2)
    assert p.probe(1) == 1, ("gear after a free motion", p.probe(1))
    p.key("W")                              # no longer the throttle
    yield from p.wait(10)
    assert p.probe(15) == 0, ("W still works", p.probe(15))
    p.key("W", False)
    p.button(MIDDLE)
    yield from p.wait(60)
    assert p.probe(15) == 100 and p.probe(0) > 150, ("speed", p.probe(0))
    p.button(MIDDLE, False)
    print(f"rebound: 1st with F and the mouse, {p.probe(0) / 10} km/h with the middle button")


def key_and_cars(p):
    yield from p.tap("E")
    yield from p.wait(10)
    assert (p.probe(2), p.probe(4), p.probe(13)) == (1, 1, 0)
    p.key("E")                              # running: the ignition goes off
    yield from p.wait(3)
    assert p.probe(2) == 0
    p.key("E", False)
    yield from p.wait(3)
    yield from p.tap("E")                   # on again, no starter
    assert (p.probe(2), p.probe(3)) == (1, 0)
    p.key("E")
    yield from p.wait(3)
    yield from p.tap("X")                   # to the other car with E held
    yield from p.wait(60)
    assert p.probe(9) == 1 and (p.probe(2), p.probe(3)) == (0, 0), "E held through X worked the other car"
    p.key("E", False)
    yield from p.wait(3)
    assert p.probe(2) == 0
    yield from p.tap("E")
    assert p.probe(2) == 1
    p.key("E")
    yield from p.wait(7)
    assert p.probe(3) == 0, "cranks before 0.3 s"
    yield from p.wait(6)
    assert p.probe(3) == 1, "does not crank after 0.3 s"
    yield from p.wait(60)
    assert (p.probe(2), p.probe(3), p.probe(4)) == (1, 0, 1), "not started by a hold"
    p.key("E", False)
    yield from p.wait(3)
    assert (p.probe(2), p.probe(4)) == (1, 1)
    print("E key: tap off/on, hold through X, crank after 0.3 s, engine started")


def key_while_away(p):
    yield from p.tap("E")
    yield from p.wait(10)
    assert (p.probe(2), p.probe(4)) == (1, 1)
    p.lose_focus(sleeps=5)
    p.key("E")                              # pressed in another program, held on return
    yield from p.wait(10)
    assert (p.probe(2), p.probe(4)) == (1, 1), "an E press made in another program worked"
    p.key("E", False)
    yield from p.wait(3)
    yield from p.tap("E")
    assert p.probe(2) == 0, "E does not work after the focus came back"
    print("E pressed in another program: no effect; the next press works")


def row_at(row):
    """The middle of a CONTROLS row's box."""
    return 400, 44 + row * 15 + 7


THROTTLE, LOCK30, CONTROLS_TAB = 0, 17, (16 + 4 * 102 + 50, 20)


def menu_bindings(p):
    yield from p.tap("E")
    yield from p.wait(5)
    yield from p.tap("ESC")
    yield from p.wait(10)
    assert p.probe(5) == 1
    yield from p.click(*CONTROLS_TAB)
    assert p.probe(12) == 4
    yield from p.click(*row_at(THROTTLE))
    assert p.probe(17) == THROTTLE, "does not listen"
    yield from p.tap("ESC")                     # cancels, and does not close the menu
    assert (p.probe(17), p.probe(5), p.probe(7)) == (-1, 1, 0x1A)
    yield from p.click(*row_at(THROTTLE))
    yield from p.click(*row_at(THROTTLE))       # a second click cancels too
    assert p.probe(17) == -1
    yield from p.click(*row_at(THROTTLE))
    yield from p.tap("F1")                      # refused: still listening
    assert (p.probe(17), p.probe(7)) == (THROTTLE, 0x1A)
    yield from p.wait(60)
    yield from p.tap("S")                       # swaps with the brake
    assert (p.probe(17), p.probe(7)) == (-1, 0x16)
    yield from p.click(*row_at(THROTTLE))
    yield from p.click(*CONTROLS_TAB)           # anything else clicked cancels
    assert p.probe(17) == -1
    yield from p.click(*row_at(THROTTLE))
    p.lose_focus(sleeps=10)                     # so does losing focus
    yield
    yield from p.wait(3)
    assert p.probe(17) == -1
    yield from p.click(*row_at(THROTTLE))
    p.button(MIDDLE)                            # a mouse button
    yield
    p.button(MIDDLE, False)
    yield from p.wait(3)
    assert p.probe(7) == 0x104
    yield from p.click(*row_at(THROTTLE))
    p.key("W")                                  # bound, and held when the menu closes
    yield from p.wait(3)
    assert p.probe(7) == 0x1A
    yield from p.click(75, 458)                 # RESUME
    yield from p.wait(3)
    assert p.probe(5) == 0 and p.probe(15) > 0
    p.key("W", False)
    yield from p.tap("ESC")
    yield from p.click(*row_at(LOCK30))
    p.key("T")                                  # held when the menu closes: not a press
    yield from p.wait(3)
    yield from p.click(75, 458)
    yield from p.wait(3)
    assert (p.probe(5), p.probe(14)) == (0, 0), "a key held at RESUME worked"
    p.key("T", False)
    yield from p.wait(2)
    yield from p.tap("T")
    assert p.probe(14) == 1
    print("CONTROLS tab: listen, cancel (Esc, click, tab, focus), refuse, swap, mouse button")


if __name__ == "__main__":
    out = ROOT / "build/car_sim"
    plain = build(out / "play.narm")
    bound = build(out / "play_bound.narm", "CS_BIND_TEST=1")
    for test, binary in ((rebound, bound), (key_and_cars, plain), (key_while_away, plain), (menu_bindings, plain)):
        player = Player(test)
        assert player.run(binary) == 0
    print("PASS: controls")
