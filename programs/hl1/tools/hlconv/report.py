"""The memory report. Budgets come from docs/2026-12-23-hl1-port-design.md."""
from dataclasses import dataclass, field

MAP_KB, MODEL_KB, SOUND_KB = 3450, 1500, 900


@dataclass
class MapSizes:
    name: str
    geometry: int
    textures: int
    light: int
    models: int          # includes animations
    animations: int
    sprites: int
    sounds: int
    missing: set = field(default_factory=set)
    streamed: set = field(default_factory=set)

    @property
    def total(self):
        return self.geometry + self.textures + self.light + self.models + self.sprites + self.sounds

    def over(self):
        checks = (("map data", self.geometry + self.textures + self.light, MAP_KB),
                  ("models", self.models + self.sprites, MODEL_KB), ("sounds", self.sounds, SOUND_KB))
        return [name for name, size, limit in checks if size > limit * 1024]


def render(maps, failures, warnings):
    """maps: MapSizes list. failures and warnings: lists of text."""
    lines = ["# Half-Life map memory report", "",
             f"KB in PSRAM. Budgets: map data {MAP_KB:,}, models with sprites {MODEL_KB:,}, sounds {SOUND_KB:,}.",
             "Models include their animations. Every map includes the files the game always loads.",
             "Classes that pick files by a setting count every choice, so some maps are overestimated.",
             "Not counted: sounds played by model animations, about 100 KB on a typical map and up to about 240 KB.", "",
             "| Map | Geometry | Textures | Light | Models | of which animation | Sprites | Sounds | Total | Over budget |",
             "|---|---:|---:|---:|---:|---:|---:|---:|---:|---|"]
    for m in sorted(maps, key=lambda m: (-m.total, m.name)):
        sizes = (m.geometry, m.textures, m.light, m.models, m.animations, m.sprites, m.sounds, m.total)
        lines.append(f"| {m.name} | " + " | ".join(f"{s / 1024:,.0f}" for s in sizes)
                     + f" | {', '.join(m.over())} |")
    for title, items in (("Failed maps", failures), ("Warnings", warnings),
                         ("Missing or unreadable files", _by_file(maps, "missing")),
                         ("Streamed sounds", _by_file(maps, "streamed"))):
        if items:
            lines += ["", f"## {title}", "", *(f"- {item}" for item in items)]
    return "\n".join(lines) + "\n"


def _by_file(maps, attribute):
    users = {}
    for m in maps:
        for name in getattr(m, attribute):
            users.setdefault(name, []).append(m.name)
    return [f"`{name}` ({len(users[name])} maps)" for name in sorted(users)]
