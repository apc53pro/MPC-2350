"""Convert Half-Life campaign maps for the MPC-2350 and report their memory use."""
import argparse
import os
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from .assets import map_assets
from .bsp import FormatError, campaign_maps, load_bsp
from .drawmodel import convert_drawings
from .mapconv import GEOMETRY_SECTIONS, LIGHT, TEXTURE_SECTIONS, convert_map
from .modelinfo import convert_models
from .package import write_package
from .report import MapSizes, render
from .sdkscan import scan_sdk
from .textures import WadSet, load_textures

ROOT = Path(__file__).resolve().parents[2]
_shared = {}


def _start(valve, needs, first_mip):
    _shared.update(valve=valve, needs=needs, first_mip=first_mip, wads=WadSet.for_game(valve))


def _convert(source, target):
    """(sizes, warnings), or (None, [reason]) when the map cannot be converted."""
    try:
        target.unlink(missing_ok=True)       # never leave an old package behind a failure
        bsp = load_bsp(source)
        textures, warnings = load_textures(bsp, _shared["wads"], _shared["first_mip"])
        sections = convert_map(bsp, textures)
        assets = map_assets(bsp, _shared["needs"], _shared["valve"])
        write_package(target, sections)
    except (FormatError, OSError) as error:
        return None, [f"{source.stem}: {error}"]

    def size(ids):
        return sum(len(sections[i][1]) for i in ids)

    return MapSizes(bsp.name, size(GEOMETRY_SECTIONS), size(TEXTURE_SECTIONS), size([LIGHT]),
                    assets.model_bytes, assets.anim_bytes, assets.sprite_bytes, assets.sound_bytes,
                    assets.missing, assets.streamed), warnings


def main(argv=None):
    parser = argparse.ArgumentParser(prog="hlconv", description=__doc__)
    parser.add_argument("--valve", type=Path, required=True, help="the valve folder of your Half-Life install")
    parser.add_argument("--sdk", type=Path, default=ROOT / "vendor/halflife/dlls")
    parser.add_argument("--out", type=Path, default=ROOT / "data")
    parser.add_argument("--map", help="convert only this map")
    parser.add_argument("--models-only", action="store_true", help="write only the models and their animation tables")
    parser.add_argument("--first-mip", type=int, choices=(0, 1), default=1, help="0 keeps full-size textures")
    args = parser.parse_args(argv)

    def refuse(reason):
        print(f"hlconv: {reason}", file=sys.stderr)
        return 2

    valve, out = args.valve.resolve(), args.out.resolve()
    if out.is_relative_to(valve.parent):
        return refuse("--out is inside the Half-Life install")
    if not args.sdk.is_dir():
        return refuse(f"{args.sdk} is not a folder")
    if args.models_only:
        files, size, warnings = convert_models(valve, out / "models")
        print(*warnings, sep="\n", end="\n" if warnings else "", file=sys.stderr)
        print(f"{files} animation tables, {size // 1024} KB")
        files, size, warnings = convert_drawings(valve, out / "models", workers=max(1, (os.cpu_count() or 2) // 2))
        print(*warnings, sep="\n", end="\n" if warnings else "", file=sys.stderr)
        print(f"{files} models, {size // 1024} KB")
        return 0
    maps = [p for p in campaign_maps(valve) if args.map in (None, p.stem)]
    if not maps:
        return refuse(f"no campaign map {args.map or ''} in {valve / 'maps'}")
    try:
        needs = scan_sdk(args.sdk)
        WadSet.for_game(valve)
    except (FormatError, OSError) as error:
        return refuse(error)

    if args.map is None:
        convert_models(valve, out / "models")
        convert_drawings(valve, out / "models", workers=max(1, (os.cpu_count() or 2) // 2))
    (out / "maps").mkdir(parents=True, exist_ok=True)
    targets = [out / "maps" / f"{p.stem}.hlp" for p in maps]
    setup = (valve, needs, args.first_mip)
    if len(maps) == 1:
        _start(*setup)
        results = [_convert(maps[0], targets[0])]
    else:
        workers = min(8, len(maps), os.cpu_count() or 1)
        with ProcessPoolExecutor(workers, initializer=_start, initargs=setup) as pool:
            results = list(pool.map(_convert, maps, targets))

    sizes = [r for r, _ in results if r]
    failures = [text for r, notes in results if not r for text in notes]
    warnings = [text for r, notes in results if r for text in notes]
    (out / "report.md").write_text(render(sizes, failures, warnings), encoding="utf-8", newline="\n")
    for text in failures + warnings:
        print(text, file=sys.stderr)
    print(f"{len(sizes)} of {len(maps)} maps converted. Report: {out / 'report.md'}")
    return 1 if failures else 0

