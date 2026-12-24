"""Play the on-foot and driving modes through the compiled NARM input loop."""
from play_car_sim import LEFT, RIGHT, ROOT, Player, build

FOOT, NEAR, GROUNDED, LIMP, BODY = range(19, 24)
HIP_X, HIP_Y, HIP_Z = range(24, 27)
EYE_Y, CAR_X, CAR_Z, REACH, PITCH = 28, 30, 32, 33, 34
FX, FZ, YAW, TILT, VIEW_X, VIEW_Y, VIEW_Z = range(73, 80)


def check_eyes(p):
    # The eye strip is centred 107 mm forward and 9.5 mm above the
    # head joint in the head's own frame. Probes truncate to whole mm.
    delta = [p.probe(27+i)-p.probe(81+i) for i in range(3)]
    forward = [p.probe(VIEW_X+i)/1000 for i in range(3)]
    assert abs(sum(v*v for v in delta)**0.5-107.42) < 2.1, delta
    assert abs(sum(v*d for v, d in zip(forward, delta))-107) < 2.1, delta
    assert abs(delta[1]-107*forward[1]-9.5*(1-forward[1]**2)**0.5) < 2, delta


def free_look(p):
    def facing():
        return p.probe(FX), p.probe(FZ), p.probe(PITCH)

    p.button(RIGHT)
    yield from p.wait(22)
    heading = facing()
    check_eyes(p)
    bore = p.probe(41), p.probe(42)
    view = [p.probe(i) for i in (VIEW_X, VIEW_Y, VIEW_Z)]
    p.key("ALT")
    p.motion = [440, -130, 0]
    yield from p.wait(8)
    assert 1569 <= p.probe(YAW) <= 1571 and p.probe(TILT) < -510
    assert p.probe(VIEW_Z) < -650 and p.probe(VIEW_Y) > 200
    check_eyes(p)
    assert facing() == heading and p.probe(36) == 100
    assert abs(p.probe(41)-bore[0]) < 3 and abs(p.probe(42)-bore[1]) < 3
    # The shot still strikes the parked car while the eye faces away.
    p.button(LEFT)
    yield from p.wait(3)
    p.button(LEFT, False)
    assert p.probe(37) == 1 and p.probe(39) == 0
    p.key("ALT", False)
    yield from p.wait(2)
    assert 0 < p.probe(YAW) < 1570 and -520 < p.probe(TILT) < 0
    yield from p.wait(14)
    assert facing() == heading and p.probe(YAW) == p.probe(TILT) == 0
    assert all(abs(p.probe(VIEW_X+i)-value) < 5 for i, value in enumerate(view))
    # Alternate modifier and look keys work when moving. Walk backwards
    # away from the car while looking over the left shoulder.
    p.button(RIGHT, False)
    x, z = p.probe(HIP_X), p.probe(HIP_Z)
    p.key("RALT")
    p.key("DOWN")
    p.motion = [-500, 0, 0]
    p.key("S")
    yield from p.wait(11)
    assert facing() == heading and p.probe(YAW) < -1560 and p.probe(TILT) > 200
    assert p.probe(HIP_X) < x-200 and p.probe(HIP_Z) < z-200
    p.key("DOWN", False)
    p.key("S", False)
    p.key("RALT", False)
    p.motion = [80, 42, 0]
    yield from p.wait(2)
    assert p.probe(FX) > heading[0]+80 and p.probe(PITCH) > heading[2]+150
    yield from p.wait(10)
    assert p.probe(YAW) == p.probe(TILT) == 0
    print("PASS: both Alt keys, independent view, aim, shot, movement and smooth return")


def walk(p):
    yield from p.wait(6)
    assert (p.probe(FOOT), p.probe(NEAR), p.probe(BODY)) == (1, 0, 0)
    assert 1650 < p.probe(EYE_Y) < 1760
    x, z = p.probe(HIP_X), p.probe(HIP_Z)
    # Ignition, switch, place, and the stick must leave the parked cars alone.
    for key in ("F", "F", "P", "T", "Q"):
        yield from p.tap(key)
    assert p.probe(35) == 0  # drop the pistol to reach with empty hands
    p.button(LEFT)
    p.motion = [0, 340, 0]
    yield from p.wait(8)
    assert p.probe(PITCH) > 1450 and p.probe(REACH) == 100
    check_eyes(p)
    assert (p.probe(1), p.probe(2), p.probe(9), p.probe(16)) == (-1, 1, 0, 0)
    p.button(LEFT, False)
    yield from p.tap("V")
    assert p.probe(PITCH) == 0
    check_eyes(p)
    p.key("CTRL")
    yield from p.wait(12)
    assert p.probe(EYE_Y) < 1450
    p.key("CTRL", False)
    yield from p.wait(12)
    yield from p.tap("SPACE")
    yield from p.wait(4)
    assert not p.probe(GROUNDED) and p.probe(HIP_Y) > 1600
    yield from p.tap("E")
    assert p.probe(FOOT), "boarded in mid-air"
    yield from p.wait(16)
    p.key("SHIFT")
    p.key("S")
    yield from p.wait(15)
    p.key("S", False)
    p.key("SHIFT", False)
    assert p.probe(HIP_X) < x-2000 and p.probe(HIP_Z) < z-1500
    assert p.probe(NEAR) == -1 and p.probe(15) == 0
    yield from p.tap("E")
    assert p.probe(FOOT), "boarded from far away"
    p.key("ALT")
    yield from p.tap("3")
    p.key("ALT", False)
    assert p.probe(HIP_X) > 59000 and abs(p.probe(CAR_X)) < 20
    yield from p.tap("B")
    assert abs(p.probe(HIP_X)-x) < 30 and abs(p.probe(HIP_Z)-z) < 30
    yield from p.tap("C")
    assert p.probe(BODY) == 1
    p.key("W")
    yield from p.wait(13)
    p.key("W", False)
    yield from p.tap("G")
    yield from p.wait(45)
    assert p.probe(LIMP) and p.probe(HIP_Y) < 350 and p.probe(NEAR) == -1
    yield from p.tap("G")
    yield from p.wait(32)
    assert not p.probe(LIMP) and p.probe(GROUNDED) and p.probe(NEAR) == 0
    yield from p.tap("C")
    assert p.probe(BODY) == 0 and 1600 < p.probe(EYE_Y) < 1800
    print("PASS: first-person body, input separation, run, jump, teleport, fall and recovery")


def drive(p):
    yield from p.wait(6)
    p.lose_focus(sleeps=3)
    yield
    p.key("E")
    yield from p.wait(6)
    assert p.probe(FOOT), "focus restored with E held"
    p.key("E", False)
    yield from p.wait(2)
    p.key("E")
    yield from p.wait(10)
    assert not p.probe(FOOT) and p.probe(9) == 0
    p.key("E", False)
    p.button(RIGHT)
    p.motion = [0, -60, 0]
    yield from p.wait(3)
    p.button(RIGHT, False)
    p.key("W")
    yield from p.wait(35)
    assert p.probe(1) == 1 and p.probe(0) > 120
    yield from p.tap("F")
    assert not p.probe(FOOT), "exited at speed"
    p.key("W", False)
    p.key("S")
    yield from p.wait(45)
    p.key("S", False)
    assert abs(p.probe(0)) < 10
    gear, ignition, z = p.probe(1), p.probe(2), p.probe(CAR_Z)
    yield from p.tap("F")
    assert p.probe(FOOT) and p.probe(NEAR) == 0 and p.probe(BODY) == 0
    assert 1500 < abs(p.probe(HIP_X)-p.probe(CAR_X)) < 2200
    assert abs(p.probe(HIP_Z)-z) < 150
    yield from p.tap("E")
    assert not p.probe(FOOT) and (p.probe(1), p.probe(2)) == (gear, ignition)
    yield from p.tap("X")
    assert p.probe(9) == 1
    yield from p.tap("F")
    assert p.probe(FOOT) and p.probe(NEAR) == 1
    yield from p.tap("E")
    assert not p.probe(FOOT) and p.probe(9) == 1 and p.probe(2) == 0
    print("PASS: focus, held E, driving, moving exit refused, brake, exit and re-enter either car")


if __name__ == "__main__":
    binary = build(ROOT / "build/car_sim/human_play.narm")
    for test in (free_look, walk, drive):
        game = Player(test)
        assert game.run(binary) == 0
        # Focus loss drops a pending presentation. That interval between
        # presents includes the old pass and the newly uploaded scene.
        repeated = [f for f in game.frames if f["again"]]
        assert len(repeated) == (1 if test == drive else 0)
        assert all(f["passes"] == 1 for f in game.frames if not f["again"])
