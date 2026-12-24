# Step 1: Map Converter and Memory Report Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Convert all 103 Half-Life campaign maps from the user's install into compact packages, and report what each needs in PSRAM.

**Architecture:** A Python package, `hlconv`, reads BSP, WAD, MDL, SPR and WAV files and writes one `.hlp` package per map. A scanner reads Valve's game source to learn which models and sounds each entity loads. The report adds these up against the design's budget.

**Tech Stack:** Python 3.14, numpy 2.5 (both installed), standard `unittest` (pytest is not installed).

**Spec:** `programs/hl1/docs/2026-12-23-hl1-port-design.md`

## Global Constraints

- Input is the user's own install: `C:/Program Files (x86)/Steam/steamapps/common/Half-Life/valve`. Open it read-only.
- No game data in tracked files, including test fixtures. Tests build tiny synthetic files in code. Tests on real maps are skipped when `HL_VALVE` is unset.
- Everything lives under `MPC-2350_Firmware/programs/hl1` (Enzo, 2026-12-23). Converted game data goes in `data/`, third-party source in `vendor/`. Both are git-ignored.
- No MPC3D code or formats.
- Campaign maps match `^(c\d|t0)a\d`. There are 103, all BSP version 30.
- Budgets in KB: map data 3,450 (2,200 + 750 + 500), models 1,500, sounds 900.
- All package integers and floats are little-endian. Every section starts on a 4-byte boundary.
- Do not commit to the firmware repository unless Enzo asks. Tasks end with a passing test run.

Run tests from `programs/hl1/tools`: `python -m unittest discover -s tests -v`. For the real-map tests, first set `$env:HL_VALVE` to the install path above.

## Review Focus

1. **A texture is in no WAD and not in the map:** substitute a 16x16 gray texture, print a warning naming map and texture, continue. (Task 2)
2. **A truncated or non-version-30 BSP:** raise `FormatError` naming the file. Never write a partial package. (Tasks 1 and 3)
3. **An entity names a model or sound that does not exist:** list it as missing in the report and continue. Valve's data has such references. (Task 5)
4. **Sky, trigger and water faces with no lightmap:** `light_ofs` is `0xFFFFFFFF`, and nothing reads the lighting lump. (Task 3)
5. **The output folder is inside the Half-Life install:** refuse before writing. (Task 6)

## File Structure

| File in `programs/hl1/tools` | Responsibility |
|---|---|
| `hlconv/bsp.py` | Parse BSP lumps into numpy arrays |
| `hlconv/textures.py` | WAD lookup, mip selection, RGB565 palettes |
| `hlconv/package.py` | `.hlp` layout, writer and reader |
| `hlconv/mapconv.py` | BSP to package sections |
| `hlconv/sdkscan.py` | Entity class to models and sounds, from the SDK source |
| `hlconv/assets.py` | Sizes of models, sprites and sounds after conversion |
| `hlconv/report.py`, `hlconv/__main__.py` | Budget report and command line |
| `tests/fixtures.py`, `tests/test_*.py` | Synthetic files and tests |

---

### Task 1: BSP reader

**Files:** Create `hlconv/__init__.py`, `hlconv/bsp.py`, `tests/fixtures.py`, `tests/test_bsp.py`

**Interfaces — Produces:**
- `class FormatError(ValueError)`
- `load_bsp(path: Path) -> Bsp`
- `Bsp` fields: `name: str`, `entities: list[dict[str, str]]`, `entity_text: bytes`, structured arrays `planes, verts, nodes, texinfo, faces, clipnodes, leafs, marks, edges, surfedges, models`, and raw `textures, vis, light: bytes`
- `Bsp.face_verts(i: int) -> np.ndarray`: vertex indices, using edge end 1 when the surfedge is negative
- `fixtures.make_bsp(path, *, version=30, texture="WALL", embedded=False, light=True) -> Path`: one 64x64 square face at z=0, one solid leaf and one empty leaf

- [ ] **Step 1: Write the tests**

```python
def test_square(self):
    b = load_bsp(make_bsp(self.tmp / "a.bsp"))
    self.assertEqual(len(b.faces), 1)
    self.assertEqual(b.verts[b.face_verts(0)].tolist(),
                     [[0, 0, 0], [64, 0, 0], [64, 64, 0], [0, 64, 0]])
def test_bad_version(self):
    with self.assertRaisesRegex(FormatError, "a.bsp"):
        load_bsp(make_bsp(self.tmp / "a.bsp", version=29))
def test_truncated(self):
    p = make_bsp(self.tmp / "a.bsp"); p.write_bytes(p.read_bytes()[:-40])
    with self.assertRaises(FormatError): load_bsp(p)
def test_all_campaign_maps(self):       # needs HL_VALVE
    self.assertEqual(len([load_bsp(p) for p in campaign_maps(VALVE)]), 103)
```

- [ ] **Step 2:** Run them. Expected: import errors.
- [ ] **Step 3:** Implement `bsp.py`, plus `campaign_maps(valve: Path) -> list[Path]`, sorted by name. Reject any lump that runs past the end of the file or is not a multiple of its record size.
- [ ] **Step 4:** Run them. Expected: 4 pass.

### Task 2: Textures

**Files:** Create `hlconv/textures.py`, `tests/test_textures.py`

**Interfaces — Produces:**
- `class WadSet(paths: list[Path])`, with `find(name: str) -> bytes | None` (case-insensitive raw miptex)
- `Texture(name: str, width: int, height: int, first_mip: int, mips: list[bytes], palette: np.ndarray)`: `width` and `height` are the original size, the palette is 256 `uint16` RGB565 values
- `load_textures(bsp: Bsp, wads: WadSet, first_mip: int = 1) -> tuple[list[Texture], list[str]]`: textures in BSP order, and warnings

- [ ] **Step 1: Write the tests**
  - `test_rgb565`: palette entries `(255,0,0)`, `(0,255,0)`, `(0,0,255)` become `0xF800`, `0x07E0`, `0x001F`.
  - `test_first_mip`: a 64x32 texture gives mips of 512, 128 and 32 bytes.
  - `test_wad_name_case`: `wall` in the map finds `WALL` in the WAD.
  - `test_embedded_wins`: with `embedded=True`, the WAD copy is not used.
  - `test_missing`: result is 16x16 and the warning contains both the map name and `WALL`.
  - `test_real` (needs `HL_VALVE`): no warnings over the 103 maps, using `halflife`, `liquids`, `xeno` and `decals` WADs.
- [ ] **Step 2:** Run them. Expected: import errors.
- [ ] **Step 3:** Implement. Keep pixel index 255 unchanged in textures whose name starts with `{`, because it means transparent.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 3: Map package

**Files:** Create `hlconv/package.py`, `hlconv/mapconv.py`, `tests/test_package.py`, `tests/test_mapconv.py`

**Interfaces — Produces:**
- `write_package(path: Path, sections: dict[int, tuple[int, bytes]])`: maps section id to (record count, data). Writes `path.tmp`, then renames it.
- `read_package(path: Path) -> dict[int, tuple[int, bytes]]`
- `convert_map(bsp: Bsp, textures: list[Texture]) -> dict[int, tuple[int, bytes]]`

**File layout:** `b"HLP1"`, `u32 version = 1`, `u32 section_count`, `u32 file_size`. Then per section: `u32 id, offset, size, count`.

| Id | Section | Record |
|---:|---|---|
| 1 | planes | 16 bytes: `f32 normal[3], dist` |
| 2 | verts | 12 bytes: `f32[3]` |
| 3 | faces | 32 bytes, below |
| 4 | face verts | `u16`, in winding order |
| 5 | nodes | 24 bytes, as in the BSP |
| 6 | leafs | 28 bytes, as in the BSP |
| 7 | clipnodes | 8 bytes, as in the BSP |
| 8 | marks | `u16` |
| 9 | texinfo | 40 bytes, as in the BSP |
| 10 | visibility | bytes, still run-length packed |
| 11 | entities | text, zero-terminated |
| 12 | submodels | 64 bytes, as in the BSP |
| 13 | light | `u16` RGB565 per sample |
| 14 | texture table | 32 bytes: `char name[16], u16 width, height, u8 first_mip, mip_count, u16 flags, u32 data_ofs, u32 palette_ofs` |
| 15 | texture data | palettes, then mips |

**Face:** `u16 plane, u16 side, u32 first_vert, u16 nverts, u16 texinfo, u8 styles[4], u32 light_ofs, i16 light_min[2], u8 light_w, u8 light_h, u16 flags, u16 average_rgb565, u16 zero`

- `light_ofs` counts samples, not bytes. `light_min` is `floor(min / 16)`. `light_w` and `light_h` are `ceil(max / 16) - floor(min / 16) + 1`.
- Face flags: 1 sky, 2 water (`!`), 4 not drawn (`aaatrigger`, `clip`, `origin`, `null`), 8 masked (`{`).
- `average_rgb565` is the texture's average color times the face's average light. It is what the renderer shows while a surface waits to be baked.

- [ ] **Step 1: Write the tests**
  - `test_round_trip`: sections of 0, 1 and 5 bytes come back equal, and every offset is a multiple of 4.
  - `test_failed_write`: when a section raises while writing, the final path does not exist.
  - `test_square_face`: the fixture gives `light_w == light_h == 5`, `nverts == 4` and vertex order as in Task 1.
  - `test_no_light`: with `light=False`, `light_ofs == 0xFFFFFFFF`.
  - `test_real_matches_source` (needs `HL_VALVE`): for every map, each face's vertices, plane and texinfo equal the BSP's, and `light_ofs + light_w * light_h * used_styles` never exceeds the light section. A style of 255 is unused.
- [ ] **Step 2:** Run them. Expected: import errors.
- [ ] **Step 3:** Implement `package.py`, then `mapconv.py`.
- [ ] **Step 4:** Run them. Expected: all pass. A light range failure means the extents were rounded differently from the original tools: recompute them in 32-bit floats before changing the test.

### Task 4: SDK scanner

**Files:** Create `hlconv/sdkscan.py`, `tests/test_sdkscan.py`

**Interfaces — Produces:**
- `scan_sdk(dlls: Path) -> dict[str, Needs]`, keyed by entity class name
- `Needs(models: set[str], sounds: set[str])`: paths relative to `valve`, lower case, sounds beginning `sound/`

Valve's source is in `vendor/halflife`.

- [ ] **Step 1: Write the tests**
  - `test_direct`: `LINK_ENTITY_TO_CLASS( monster_x, CX );` with `PRECACHE_MODEL("models/x.mdl")` inside `CX::Precache` gives that model for `monster_x`.
  - `test_other`: `UTIL_PrecacheOther("monster_y")` adds everything `monster_y` needs, and a cycle between two classes ends.
  - `test_sound_array`: `PRECACHE_SOUND_ARRAY(pAttackSounds)` resolves the class's string array.
  - `test_inherited`: a class without `Precache` uses its base class's.
  - `test_real_sdk`: `monster_zombie` includes `models/zombie.mdl`, and `monster_headcrab` includes `models/headcrab.mdl`.
- [ ] **Step 2:** Run them. Expected: import errors.
- [ ] **Step 3:** Implement with regular expressions and brace matching. This is not a C++ parser: names built at run time are out of scope, and the report says so.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 5: Asset sizes

**Files:** Create `hlconv/assets.py`, `tests/test_assets.py`

**Interfaces**
- Consumes: `Needs`, `Bsp.entities`
- Produces: `map_assets(bsp: Bsp, needs: dict[str, Needs], valve: Path) -> Assets`, where `Assets` has `model_bytes, anim_bytes, sprite_bytes, sound_bytes: int`, `streamed: set[str]`, `missing: set[str]`

**Rules**
- Include each entity's class needs, any `model` key ending in `.mdl` or `.spr`, and any `message` key ending in `.wav`.
- Always include what `player` and every `weapon_*` class needs. This is the worst case, because the player can carry every weapon.
- Models: file size including the separate `T.mdl` texture file and numbered sequence files. Textures count at half width and height. `anim_bytes` is the animation part of the total.
- Sounds: samples x 2 bytes. Anything longer than 2 seconds streams, and all streams together cost 4 buffers of 32 KB.

- [ ] **Step 1: Write the tests**
  - `test_wav`: 11,025 mono 8-bit samples count as 22,050 bytes, and a 3-second file is in `streamed`.
  - `test_shared_once`: two zombies count the model once.
  - `test_texture_file`: `x.mdl` with no textures adds `xt.mdl`.
  - `test_missing`: a nonexistent model appears in `missing`, and nothing raises.
- [ ] **Step 2:** Run them. Expected: import errors.
- [ ] **Step 3:** Implement.
- [ ] **Step 4:** Run them. Expected: all pass.

### Task 6: Command line and report

**Files:** Create `hlconv/report.py`, `hlconv/__main__.py`, `tests/test_cli.py`, `programs/hl1/README.md`

**Interfaces — Produces:** `python -m hlconv --valve DIR --sdk DIR --out DIR [--map NAME] [--first-mip 0|1]`, which writes `DIR/maps/<name>.hlp` and `DIR/report.md`. Exit code 0 means everything converted, 1 means a map failed, 2 means bad arguments. Exceeding a budget is reported but is not a failure in this step.

**Report columns:** map, geometry, textures, light, models, animations, sprites, sounds, total, over budget. Sort by total, largest first. Then list missing files and streamed sounds.

- [ ] **Step 1: Write the tests**
  - `test_one_map`: the fixture gives exit code 0, a readable package and one report row.
  - `test_bad_map_continues`: with one truncated map, the other converts and the exit code is 1.
  - `test_refuses_install`: `--out` inside `--valve` gives exit code 2 and creates nothing.
- [ ] **Step 2:** Run them. Expected: failures.
- [ ] **Step 3:** Implement, using one worker process per map up to 8.
- [ ] **Step 4:** Run them. Expected: all pass.
- [ ] **Step 5:** Convert the campaign. Expected: 103 packages. Map data (geometry + textures + light) should be close to the plan's early measurement of 2,368 KB for `c5a1` and a median of about 1,390 KB. Explain any difference above 5%.
- [ ] **Step 6:** Add the results to the design's memory budget, and list the maps whose models or sounds exceed theirs.

## Not in this step

Writing model, sprite and sound packages, splitting animations, and far-distance models. Their formats depend on the renderer and sound code, so they belong to steps 2 and 4. This step only sizes them.

## Changes made while building (2026-12-23)

- **Always-loaded files** come from `W_Precache` and `ClientPrecache`, not from the `player` and `weapon_*` classes as Task 5 says. That is how the game does it.
- **The scanner also follows `Spawn`**, because many classes load their files there.
- **Sounds and models in any entity key** count, not only `model` and `message`.
- **The command line lives in `hlconv/cli.py`.** Windows worker processes cannot import from `__main__`.
- **Tests run with** `python -m unittest discover -s tests -t .`.
- **Nothing is committed**, and the firmware repository stays on its current branch.

Fixed after an independent review:

- **Report:** the grunt is no longer counted on every map. Monsters from `monstermaker`, items dropped by breakables, and entity names given by macro are now counted.
- **Water flag:** follows Xash3D's rule, which also accepts names starting `*`, `water` or `laser`.
- **Submodel head nodes** 1 to 3 equal to the clipnode count mean "no clip hull". The package stores -1 for them, so section 12 is not always a byte copy.
- **Safety:** output anywhere in the Half-Life folder is refused, and damaged references are rejected.

Left as they are: `scroll*` conveyor faces have no flag of their own (the texture name is in the package), and synthetic tests do not cover animation size or uneven light. The reviewer checked animation sizes on all 211 models that have them.
