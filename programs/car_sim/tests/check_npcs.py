"""Play the compiled demo, including a shooting and a drive through the bay."""
from play_car_sim import LEFT, RIGHT, ROOT, Player, build

FOOT, LIMP, SHOTS, HIT = 19, 22, 37, 39
HP1, HP2, HEAD1, HEAD2, TARGET, NOTICE = range(49, 55)


def demo(p):
    yield from p.wait(12)
    assert p.probe(FOOT) and p.probe(HP1) == p.probe(HP2) == 100
    p.motion = [-78, -16, 0]
    p.button(RIGHT)
    yield from p.wait(16)
    assert p.probe(TARGET) == 0 and p.probe(HP1) == 100
    for shot, health in enumerate((66, 32, 0), 1):
        p.button(LEFT)
        yield from p.wait(2)
        p.button(LEFT, False)
        assert p.probe(SHOTS) == shot and p.probe(HIT) == 2
        assert 0 <= p.probe(85) < 100
        assert p.probe(NOTICE) == 0 and p.probe(HP1) == health
        assert p.probe(HP2) == 100 and not p.probe(LIMP)
        yield from p.wait(10)
        assert p.probe(85) >= 240
    p.button(RIGHT, False)
    yield from p.wait(24)
    assert p.probe(HEAD1) < 500 and p.probe(HEAD2) > 1600
    yield from p.tap("E")
    assert not p.probe(FOOT) and p.probe(HP1) == 0
    p.button(RIGHT)
    p.motion = [0, -60, 0]
    yield from p.wait(3)
    p.button(RIGHT, False)
    p.key("W")
    yield from p.wait(42)
    assert p.probe(HP2) == 100
    yield from p.wait(16)
    assert p.probe(HP2) < 100 and p.probe(NOTICE) == 1
    p.key("W", False)
    p.key("S")
    yield from p.wait(50)
    p.key("S", False)
    yield from p.tap("F")
    assert p.probe(FOOT) and p.probe(HP1) == 0 and p.probe(HP2) < 100
    yield from p.tap("B")
    assert p.probe(HP1) == p.probe(HP2) == 100 and p.probe(NOTICE) == -1
    # At the bay, run straight into the bystander with a gun raised.
    # Sample both live pelvis positions rather than assuming a fixed NPC.
    p.motion = [-78, -16, 0]
    p.button(RIGHT)
    p.key("SHIFT")
    p.key("W")
    separations = []
    for _ in range(36):
        yield
        dx, dz = p.probe(24)-p.probe(71), p.probe(26)-p.probe(72)
        if not p.probe(LIMP):
            separations.append((dx*dx + dz*dz)**0.5)
    assert 510 <= min(separations) < 540, min(separations)
    assert p.probe(HP1) == 100 and p.probe(LIMP) and p.probe(84) >= 1000


if __name__ == "__main__":
    player = Player(demo)
    assert player.run(build(ROOT / "build/car_sim/npc_play.narm")) == 0
    assert all(f["passes"] == 1 for f in player.frames)
    print("PASS: aim, independent HP, lethal shots, driving, dismount, bay reset and body contact")
