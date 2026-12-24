"""Find which models and sounds each entity class loads, from Valve's game source.

This matches text, it does not parse C++. Every branch of a Precache function
counts, so classes that choose files by a setting (breakable materials, door
sounds) are overestimated. File names built at run time are not found.
"""
import re
from dataclasses import dataclass, field
from pathlib import Path

ALWAYS = "*always*"                       # loaded on every map
ALWAYS_FUNCTIONS = ("W_Precache", "ClientPrecache")
OFF_BY_DEFAULT = ("giPrecacheGrunt",)     # set only by a cheat
FILE = re.compile(r'"([^"\n]+\.(?:mdl|spr|wav))"', re.I)


@dataclass
class Needs:
    models: set = field(default_factory=set)      # .mdl and .spr
    sounds: set = field(default_factory=set)

    def add_file(self, name):
        name = name.lower().replace("\\", "/").lstrip("/")
        if name.endswith(".wav"):
            self.sounds.add("sound/" + name.lstrip("*!?#").lstrip("/"))
        else:
            self.models.add(name)


def _strip_comments(text):
    pattern = r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/'
    return re.sub(pattern, lambda m: " " if m[0].startswith("/") else m[0], text, flags=re.S)


def _block(text, start):
    """The text of the {...} block opening at `start`."""
    depth = 0
    for m in re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|[{}]').finditer(text, start):
        depth += {"{": 1, "}": -1}.get(m[0], 0)
        if depth == 0:
            return text[start:m.end()]
    return text[start:]


def scan_sdk(dlls):
    dlls = Path(dlls)
    files = sorted(p for p in dlls.rglob("*") if p.suffix in (".cpp", ".h"))
    text = "\n".join(_strip_comments(p.read_text("latin-1")) for p in files)

    for flag in OFF_BY_DEFAULT:
        text = re.sub(rf"\bif\s*\(\s*{flag}\s*\)[^;{{}}]*;", ";", text)

    links = dict(re.findall(r"LINK_ENTITY_TO_CLASS\s*\(\s*(\w+)\s*,\s*(\w+)\s*\)", text))
    bases = dict(re.findall(r"\bclass\s+(\w+)\s*:\s*public\s+(\w+)", text))
    macros = dict(re.findall(r'#define[ \t]+(\w+)[ \t]+"(\w+)"', text))
    named, bodies = {}, {}            # both keyed by (class or None, name)
    for m in re.finditer(r"#define[ \t]+(\w+)[ \t]+(.*)", text):
        if FILE.search(m[2]):
            named[None, m[1]] = FILE.findall(m[2])

    def index(source, owner):
        for m in re.finditer(r"\b(?:(\w+)\s*::\s*)?(\w+)\s*(?:\[[^\]]*\])?\s*=\s*(\{|\"[^\"\n]*\")", source):
            found = FILE.findall(_block(source, m.start(3)) if m[3] == "{" else m[3])
            if found:
                named.setdefault((m[1] or owner, m[2]), []).extend(found)
        for m in re.finditer(r"\b(?:(\w+)\s*::\s*)?(\w+)\s*\([^(){};]*\)\s*(?:const\s*)?(?=\{)", source):
            if m[2] not in ("if", "for", "while", "switch"):
                bodies.setdefault((m[1] or owner, m[2]), _block(source, m.end()))

    outside, at = [], 0
    for m in re.finditer(r"\bclass\s+(\w+)[^;{}()]*(?=\{)", text):
        if m.start() >= at:
            block = _block(text, m.end())
            index(block, m[1])
            outside.append(text[at:m.start()])
            at = m.end() + len(block)
    index("".join(outside) + text[at:], None)

    def lookup(table, cls, name):
        """`name` in cls, its bases, then the global scope."""
        seen = set()
        while cls and cls not in seen:
            if (cls, name) in table:
                return cls, name
            seen.add(cls)
            cls = bases.get(cls)
        return (None, name) if (None, name) in table else None

    def find_method(cls, name):
        found = lookup(bodies, cls, name)
        return found if found and found[0] else None

    def collect(*roots):
        needs, seen, queue = Needs(), set(), list(roots)
        while queue:
            key = queue.pop()
            if key is None or key in seen or key not in bodies:
                continue
            seen.add(key)
            body = bodies[key]
            for name in FILE.findall(body):
                needs.add_file(name)
            for word in set(re.findall(r"\b[A-Za-z_]\w*\b", body)):
                for name in named.get(lookup(named, key[0], word), ()):
                    needs.add_file(name)
            for quoted, macro in re.findall(r'UTIL_PrecacheOther(?:Weapon)?\s*\(\s*(?:"(\w+)"|(\w+)\s*\))', body):
                queue.append(find_method(links.get(quoted or macros.get(macro)), "Precache"))
            for cls, name in re.findall(r"\b(?:(\w+)\s*::\s*)?(\w+)\s*\(", body):
                if cls:
                    queue.append(find_method(cls, name) if name == "Precache" else None)
                elif re.search(r"precache|model", name, re.I) or "PRECACHE_" in bodies.get((None, name), ""):
                    queue.append(find_method(key[0], name) or (None, name))
        return needs

    result = {entity: collect(find_method(cls, "Precache"), find_method(cls, "Spawn")) for entity, cls in links.items()}
    # Breakables name what they drop by its place in this table.
    table = re.search(r"\bpSpawnObjects\s*\[\s*\]\s*=\s*\{([^}]*)\}", text)
    for i, item in enumerate(table[1].split(",") if table else ()):
        entity = item.strip().strip('"')
        if entity in links:
            result[f"spawnobject:{i}"] = collect(find_method(links[entity], "Precache"))
    always = Needs()
    for name in ALWAYS_FUNCTIONS:
        found = collect((None, name))
        always.models |= found.models
        always.sounds |= found.sounds
    result[ALWAYS] = always
    return result
