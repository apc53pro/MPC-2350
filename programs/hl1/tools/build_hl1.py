"""Build the board's programs: python build_hl1.py. Output: data/sd/hl, ready to copy to the SD card."""
import collections
import functools
import hashlib
import os
import pickle
import sys
from pathlib import Path

from build_narm import BuildError, Library, build
from hlconv.assets import map_files
from hlconv.bsp import load_bsp
from hlconv.fontconv import build_fonts, loading_picture, menu_pictures
from hlconv.hudconv import build_hud
from hlconv.introconv import convert_film
from hlconv.musicconv import TRACKS, convert_track
from hlconv.pack import build_pack
from hlconv.sdkscan import scan_sdk
from hlconv.soundconv import build_sounds
from hlconv.soundscan import reachable, read_sentences
from hlconv.spriteconv import build_decals, convert_sprite, used_decals

ROOT = Path(__file__).resolve().parents[1]
SRC, SD = ROOT / "src", ROOT / "data/sd/hl"
VALVE = [flag for d in ("pm_shared", "common", "engine", "public", "dlls")
         for flag in ("-isystem", f"{ROOT}/vendor/halflife/{d}")]
WALK = ("main.c", "menu.c", "intro.c", "core/cinepak.c", "platform/plat_narm.c", "platform/divide.c", "platform/format.c", "core/arena.c", "core/pool.c", "core/package.c", "core/assets.c", "core/text_scan.c", "core/brushes.c",
        "core/trace.c", "core/move.c", "core/valve_pm.c", "core/valve_math.c", "render/world.c", "render/records.c",
        "render/surfcache.c", "render/draw.c", "render/figure.c", "render/text.c", "render/sheet.c", "render/decals.c", "render/sprite.c", "sound/sound.c", *(f"engine/{n}.c" for n in ("edict", "models", "body", "link", "physics", "monster_move", "callbacks", "messages", "client", "scene", "save", "events", "effects", "hud")))
HALFLIFE = ROOT / "vendor/halflife"
HEADERS = [HALFLIFE / d for d in ("dlls", "common", "engine", "public", "pm_shared", "game_shared")]
# Not part of the single-player game, or included by another file.
UNUSED = {"dlls/AI_BaseNPC_Schedule.cpp", "dlls/Wxdebug.cpp", "dlls/mpstubb.cpp", "dlls/stats.cpp", "dlls/glock.cpp"}
GAME = Library(
    [s for s in (*sorted(HALFLIFE.glob("dlls/*.cpp")), *sorted(HALFLIFE.glob("dlls/wpn_shared/*.cpp")),
                 HALFLIFE / "game_shared/voice_gamemgr.cpp")
     if s.relative_to(HALFLIFE).as_posix() not in UNUSED],
    # dynamic_cast is used only on players and their weapons, whose type is certain.
    ["-w", "-Os", "-D_LINUX", "-DLINUX", "-DNDEBUG", "-DHAVE_STDINT_H", "-DPATH_MAX=260", "-Ddynamic_cast=static_cast",
     "-Dstricmp=strcasecmp", "-D_stricmp=strcasecmp", "-Dstrnicmp=strncasecmp", "-D_strnicmp=strncasecmp",
     "-D_snprintf=snprintf", "-D_vsnprintf=vsnprintf", *(f"-I{d}" for d in HEADERS), f"-I{HALFLIFE}"],
    HEADERS, ["-fpermissive"],
    {"util.cpp": [
        # The engine knows who is near, without a look at every entity.
        ("int UTIL_EntitiesInBox(", "extern \"C\" int link_list( uint16_t *out, const float *low, const float *high, int flags );\n\nint UTIL_EntitiesInBox("),
        ("""	if ( !pEdict )
		return count;

	for ( int i = 1; i < gpGlobals->maxEntities; i++, pEdict++ )
	{
		if ( pEdict->free )	// Not in use
			continue;
		
		if ( flagMask""", """	static uint16_t found[900];
	const int near_by = link_list( found, mins, maxs, flagMask );
	edict_t *pFirst = pEdict - 1;
	for ( int i = 0; i < near_by; i++ )
	{
		pEdict = pFirst + found[i];
		
		if ( flagMask"""),
        # saved fields start at multiples of 4: this processor cannot load a float from elsewhere
        ("void CSave :: BufferHeader( const char *pname, int size )\n{\n",
         "void CSave :: BufferHeader( const char *pname, int size )\n{\n\twhile ( m_pdata && m_pdata->size & 3 && m_pdata->size < m_pdata->bufferSize )\n\t\tBufferData( \"\", 1 );\n"),
        ("\tASSERT( pheader!=NULL );\n", "\twhile ( m_pdata && m_pdata->size & 3 && !Empty() )\n\t\tBufferSkipBytes( 1 );\n"),
        ("\tHEADER\theader;\n\n\ti = ReadShort();\n", "\tHEADER\theader;\n\n\twhile ( m_pdata && m_pdata->size & 3 && !Empty() )\n\t\tBufferSkipBytes( 1 );\n\ti = ReadShort();\n"),
        # The second half of a pointer to a virtual method: src/engine/save.c names those "v" and a number.
        ("*((int *)pOutputData) = FUNCTION_FROM_NAME( (char *)pInputData );",
         "{ ((int *)pOutputData)[0] = FUNCTION_FROM_NAME( (char *)pInputData ); ((int *)pOutputData)[1] = *(char *)pInputData == 'v'; }")]})
PROBE = ("probe.c", "platform/plat_narm.c", "render/text.c")
FLASH_SOUNDS = 1_280_000        # bytes of sounds in flash, limited by build_narm.INSTALL_BYTES; the rest is on the card
COMMON = 10                     # models and sprites used on so many maps are in flash; the others are on the card with each map
MAPS = ("c1a0", "c2a5", "c5a1", "c0a0", "c1a0d")            # the ones the tests use
CAMPAIGN = tuple(sorted(p.stem for p in (ROOT / "data/maps").glob("*.hlp")))


# The user's own copy of the game. Only read, and what is copied from it stays in data/.
INSTALL = Path(os.environ.get("HL_VALVE") or "C:/Program Files (x86)/Steam/steamapps/common/Half-Life/valve")
TEXTS = ("skill.cfg", "titles.txt", "sound/sentences.txt", "sound/materials.txt")


def _digest(*things):
    return hashlib.sha256(repr(things).encode()).hexdigest()[:16]


def _kept(name, key, make):
    """make()'s result, from data/build if it was made before."""
    path = ROOT / f"data/build/{name}-{key}.pickle"
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        part = path.with_suffix(f".{os.getpid()}")
        part.write_bytes(pickle.dumps(make()))
        os.replace(part, path)
    return pickle.loads(path.read_bytes())


def _tools(*names):
    return [(ROOT / f"tools/hlconv/{n}.py").read_bytes() for n in names]


@functools.cache
def map_models():
    """{map: names of the models it can use, without folder and ending}, for the whole campaign."""
    def make():
        needs = scan_sdk(HALFLIFE / "dlls")
        return {m: {Path(f).stem.lower() for f in map_files(load_bsp(INSTALL / f"maps/{m}.bsp"), needs).models if f.lower().endswith(".mdl")}
                for m in CAMPAIGN}
    listing = [(m, (INSTALL / f"maps/{m}.bsp").stat().st_size) for m in CAMPAIGN]
    return _kept("models", _digest(listing, _tools("sdkscan", "assets", "bsp")), make)


@functools.cache
def common_models():
    uses = collections.Counter(n for names in map_models().values() for n in names)
    return {n for n, count in uses.items() if count >= COMMON or n.startswith("v_")}


EFFECTS = {"muzzleflash1", "muzzleflash2", "muzzleflash3", "richo1"}      # sprites that src/engine names itself


@functools.cache
def map_sprites():
    """{map: names of the sprites it can use}"""
    def make():
        needs = scan_sdk(HALFLIFE / "dlls")
        return {m: {Path(f).stem.lower() for f in map_files(load_bsp(INSTALL / f"maps/{m}.bsp"), needs).models if f.lower().endswith(".spr")}
                for m in CAMPAIGN}
    listing = [(m, (INSTALL / f"maps/{m}.bsp").stat().st_size) for m in CAMPAIGN]
    return _kept("sprites", _digest(listing, _tools("sdkscan", "assets", "bsp")), make)


@functools.cache
def common_sprites():
    uses = collections.Counter(n for names in map_sprites().values() for n in names)
    return EFFECTS | {n for n, count in uses.items() if count >= COMMON}


@functools.cache
def _sprites():
    names = sorted(EFFECTS.union(*map_sprites().values()))
    sources = {n: (INSTALL / f"sprites/{n}.spr").read_bytes() for n in names if (INSTALL / f"sprites/{n}.spr").exists()}
    return _kept("spritedata", _digest([(n, len(d)) for n, d in sources.items()], _tools("spriteconv")), lambda: {n: convert_sprite(d) for n, d in sources.items()})


def sprite_files(names):
    return {f"sprites/{n}.spr": _sprites()[n] for n in sorted(names) if n in _sprites()}


@functools.cache
def decals():
    def make():
        source = "".join(p.read_text("latin-1") for p in sorted((HALFLIFE / "dlls").glob("*.cpp")))
        return build_decals((INSTALL / "decals.wad").read_bytes(), used_decals(source, [load_bsp(INSTALL / f"maps/{m}.bsp") for m in CAMPAIGN]))
    return _kept("decals", _digest(CAMPAIGN, (INSTALL / "decals.wad").stat().st_size, _tools("spriteconv", "bsp", "textures")), make)


def model_files(names):
    """The parts of the models that are read in place: animation tables, and corners with animation."""
    paths = [ROOT / f"data/models/{n}.{e}" for n in sorted(names) if n != "player" for e in ("hls", "hlm")]
    if "player" in names:                       # seen on few maps (map_pack), so the tables are enough
        paths.append(ROOT / "data/models/player.hls")
    return {f"models/{p.name}": p.read_bytes() for p in paths if p.exists()}


@functools.cache
def sounds():
    """(files for flash, the speech file for the card). Kept, as packing takes a while."""
    listing = sorted((p.as_posix(), p.stat().st_size, p.stat().st_mtime_ns) for p in (INSTALL / "sound").rglob("*") if p.is_file())

    def make():
        text = (INSTALL / "sound/sentences.txt").read_text("latin-1")
        direct, words = reachable(INSTALL, HALFLIFE, CAMPAIGN, [ROOT / "src/engine/events.c", ROOT / "src/engine/hud.c", ROOT / "src/engine/effects.c"])
        table, blocks, card, sentences, bad = build_sounds(INSTALL / "sound", direct, words, read_sentences(text), FLASH_SOUNDS)
        for name in bad:
            print(f"warning: cannot read sound/{name}")
        return {"sounds.tab": table, "sounds.bin": blocks, "sentences.tab": sentences}, card
    events = [(ROOT / f"src/engine/{n}.c").read_bytes() for n in ("events", "hud", "effects")]
    return _kept("sounds", _digest(CAMPAIGN, FLASH_SOUNDS, listing, events, _tools("soundconv", "soundscan", "sdkscan", "assets")), make)


@functools.cache
def asset_pack():
    """What stays in flash with the program: text files, models that many maps use, sounds and the display's pictures."""
    files = {name: (INSTALL / name).read_bytes() for name in TEXTS if (INSTALL / name).exists()} | model_files(common_models())
    for name in ("models/scientist.hls", "models/scientist.hlm", *TEXTS):
        if name not in files:
            raise BuildError(f"{name} is missing: run python -m hlconv --valve <your valve folder> --models-only, and set HL_VALVE to it")
    files |= sprite_files(common_sprites()) | {"decals.bin": decals(), "palette.lmp": (INSTALL / "gfx/palette.lmp").read_bytes()}
    return build_pack(files | sounds()[0] | {"hud.bin": build_hud(INSTALL / "sprites", menu_pictures(INSTALL)), "fonts.bin": build_fonts(INSTALL),
                                         "loading.bin": loading_picture(INSTALL)})


def map_pack(name):
    """The models and sprites of one map that are not in flash, and its path graph if it has one."""
    files = model_files(map_models()[name] - common_models()) | sprite_files(map_sprites()[name] - common_sprites())
    if b"monster_hevsuit_dead" in (INSTALL / f"maps/{name}.bsp").read_bytes():         # it wears the player's model
        files["models/player.hlm"] = (ROOT / "data/models/player.hlm").read_bytes()
    graph = INSTALL / f"maps/graphs/{name}.nod"
    return build_pack(files), graph.read_bytes() if graph.exists() else None


def _put(path, data):
    """Leaves a file that is right already, so that copying only new files to the card is quick."""
    if not path.exists() or path.read_bytes() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def copy_card_files(folder, maps=CAMPAIGN):
    """What the card holds: maps with their own models and path graphs, textures and long speech.
    The speech file must match the program."""
    _put(folder / "speech.bin", sounds()[1])
    for name in maps:
        _put(folder / f"maps/{name}.hlp", (ROOT / f"data/maps/{name}.hlp").read_bytes())
        pack, graph = map_pack(name)
        _put(folder / f"maps/{name}.hla", pack)
        if graph:
            _put(folder / f"maps/graphs/{name}.nod", graph)
    for name in sorted(set().union(*(map_models()[m] for m in maps)) | {n for n in common_models() if n.startswith("v_")}):
        if (ROOT / f"data/models/{name}.tex").exists():
            _put(folder / f"models/{name}.tex", (ROOT / f"data/models/{name}.tex").read_bytes())


def copy_music(folder):
    for track, name in TRACKS.items():
        source = INSTALL / f"media/{name}.mp3"
        if source.exists():
            data = _kept(f"track{track}", _digest(name, source.stat().st_size, _tools("musicconv")), lambda: convert_track(source))
            _put(folder / f"music/{track:02}.adp", data)


def copy_intro(folder):
    """Valve's film, and its sound as track 1."""
    source = INSTALL / "media/valve.webm"
    if source.exists():
        film, sound = _kept("intro", _digest(source.stat().st_size, _tools("introconv", "musicconv")), lambda: (convert_film(source), convert_track(source)))
        _put(folder / "media/valve.hlv", film)
        _put(folder / "music/01.adp", sound)


def build_walk(out, **options):
    return build([SRC / s for s in WALK], out, name="hl1", flags=VALVE, stack=24576, library=GAME, assets=asset_pack(), **options)


def build_probe(out):
    return build([SRC / s for s in PROBE], out, name="hlprobe")


def main():
    print("hl1.narm", build_walk(SD / "hl1.narm"))
    print("probe.narm", build_probe(SD / "probe.narm"))
    copy_card_files(SD)
    copy_music(SD)
    copy_intro(SD)


if __name__ == "__main__":
    try:
        main()
    except (BuildError, OSError) as error:
        sys.exit(f"build_hl1: {error}")
