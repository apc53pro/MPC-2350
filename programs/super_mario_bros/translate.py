"""Verify the supplied SMB disassembly and translate its reachable code to C."""

from collections import deque
import hashlib
from pathlib import Path
import re
import zipfile


# Each row is a run of official opcodes in NMOS 6502 opcode order.
# 0 = implied, a = accumulator, i = immediate, z = zero page, w = absolute,
# x/y = indexed, p/q = indirect indexed, j = indirect jump, r = relative.
OPCODES = {}
for row, description in enumerate((
    "brk0 ora p - - - ora z asl z - php0 ora i asl a - - ora w asl w -",
    "bpl r ora q - - - ora zx asl zx - clc0 ora wy - - - ora wx asl wx -",
    "jsr w and p - - bit z and z rol z - plp0 and i rol a - bit w and w rol w -",
    "bmi r and q - - - and zx rol zx - sec0 and wy - - - and wx rol wx -",
    "rti0 eor p - - - eor z lsr z - pha0 eor i lsr a - jmp w eor w lsr w -",
    "bvc r eor q - - - eor zx lsr zx - cli0 eor wy - - - eor wx lsr wx -",
    "rts0 adc p - - - adc z ror z - pla0 adc i ror a - jmp j adc w ror w -",
    "bvs r adc q - - - adc zx ror zx - sei0 adc wy - - - adc wx ror wx -",
    "- sta p - - sty z sta z stx z - dey0 - txa0 - sty w sta w stx w -",
    "bcc r sta q - - sty zx sta zx stx zy - tya0 sta wy txs0 - - sta wx - -",
    "ldy i lda p ldx i - ldy z lda z ldx z - tay0 lda i tax0 - ldy w lda w ldx w -",
    "bcs r lda q - - ldy zx lda zx ldx zy - clv0 lda wy tsx0 - ldy wx lda wx ldx wy -",
    "cpy i cmp p - - cpy z cmp z dec z - iny0 cmp i dex0 - cpy w cmp w dec w -",
    "bne r cmp q - - - cmp zx dec zx - cld0 cmp wy - - - cmp wx dec wx -",
    "cpx i sbc p - - cpx z sbc z inc z - inx0 sbc i nop0 - cpx w sbc w inc w -",
    "beq r sbc q - - - sbc zx inc zx - sed0 sbc wy - - - sbc wx inc wx -",
)):
    entries = re.findall(r"[a-z]{3} ?[a-z0-9]+|-", description)
    assert len(entries) == 16, (row, entries)
    for col, entry in enumerate(entries):
        if entry != "-":
            OPCODES[row * 16 + col] = (entry[:3], entry[3:].strip())

SIZES = {"0": 1, "a": 1, "i": 2, "z": 2, "zx": 2, "zy": 2, "p": 2,
         "q": 2, "r": 2, "w": 3, "wx": 3, "wy": 3, "j": 3}
BRANCHES = {"bpl": "!(nz & 384)", "bmi": "nz & 384", "bne": "nz & 255",
            "beq": "!(nz & 255)", "bcc": "!carry", "bcs": "carry"}


def input_bytes(path, extension):
    if path.suffix.lower() != ".zip":
        return path.read_bytes()
    with zipfile.ZipFile(path) as archive:
        names = [name for name in archive.namelist() if name.lower().endswith(extension)]
        if len(names) != 1:
            raise ValueError(f"Expected one {extension} entry in {path}")
        return archive.read(names[0])


def value(expr, symbols):
    expr = expr.strip()
    if expr.startswith("<"):
        return value(expr[1:], symbols) & 255
    if expr.startswith(">"):
        return value(expr[1:], symbols) >> 8
    parts = re.split(r"([+-])", expr)
    total, sign = 0, 1
    for part in parts:
        part = part.strip().lower()
        if part in ("+", "-"):
            sign = 1 if part == "+" else -1
            continue
        if part.startswith("$"):
            number = int(part[1:], 16)
        elif part.startswith("%"):
            number = int(part[1:], 2)
        elif part.isdecimal():
            number = int(part)
        else:
            number = symbols[part]
        total += sign * number
    return total


def operand_form(operand, mode):
    patterns = {"i": r"#(.+)", "p": r"\((.+),x\)", "q": r"\((.+)\),y",
                "j": r"\((.+)\)", "x": r"([^#(),]+),x", "y": r"([^#(),]+),y"}
    pattern = patterns.get(mode[-1] if mode in ("zx", "zy", "wx", "wy") else mode,
                           r"([^#(),]+)")
    if mode in ("0", "a") and operand in ("", "a"):
        return None
    match = re.fullmatch(pattern, re.sub(r"\s+", "", operand))
    if mode in ("0", "a") or not match:
        raise ValueError(f"Operand {operand!r} does not match mode {mode}")
    return match[1]


def read_listing(assembly, prg):
    symbols = {}
    statements = {}
    checks = []
    constants = {}
    pc = 0
    for line_number, line in enumerate(assembly.decode("ascii").splitlines(), 1):
        line = line.split(";", 1)[0].strip().lower()
        if not line:
            continue
        if "=" in line:
            name, expr = line.split("=", 1)
            constants[name.strip()] = expr
            continue
        if ":" in line:
            label, line = line.split(":", 1)
            symbols[label.strip()] = pc
            line = line.strip()
        if not line:
            continue
        command, *rest = line.split(maxsplit=1)
        operand = rest[0] if rest else ""
        if command in (".index", ".mem"):
            continue
        if command == ".org":
            pc = value(operand, symbols)
            continue
        statements[pc] = command
        if command in (".db", ".dw"):
            width = 1 if command == ".db" else 2
            for expression in operand.split(","):
                checks.append((pc, width, expression, line_number, False))
                pc += width
            continue
        opcode = prg[pc - 0x8000]
        name, mode = OPCODES.get(opcode, (None, None))
        if command != name:
            raise ValueError(f"Line {line_number}, ${pc:04X}: {command} != ROM opcode ${opcode:02X}")
        expression = operand_form(operand, mode)
        size = SIZES[mode]
        if expression is not None:
            checks.append((pc + 1, size - 1, expression, line_number, mode == "r"))
        pc += size
    if pc != 0x10000:
        raise ValueError(f"Disassembly ends at ${pc:04X} instead of $10000")
    while constants:
        resolved = []
        for name, expr in constants.items():
            try:
                symbols[name] = value(expr, symbols)
            except KeyError:
                continue
            resolved.append(name)
        if not resolved:
            raise ValueError(f"Unresolved assembly constants: {', '.join(constants)}")
        for name in resolved:
            del constants[name]
    for address, width, expr, line_number, relative in checks:
        expected = value(expr, symbols)
        if relative:
            expected = (expected - address - 1) & 255
        actual = int.from_bytes(prg[address - 0x8000:address - 0x8000 + width], "little")
        if expected != actual:
            raise ValueError(f"Line {line_number}, ${address:04X}: {expr} = {expected:#x}, ROM has {actual:#x}")
    return symbols, statements


def discover(prg, symbols, statements):
    reset, nmi = symbols["start"], symbols["nonmaskableinterrupt"]
    jump_engine, idle = symbols["jumpengine"], symbols["endlessloop"]
    targets = {reset, nmi}
    dynamic_targets = set()
    queue = deque((reset, nmi))
    instructions = {}

    def word(address):
        return int.from_bytes(prg[address - 0x8000:address - 0x8000 + 2], "little")

    while queue:
        pc = queue.popleft()
        if pc in instructions:
            continue
        if pc not in statements:
            raise ValueError(f"Reached an unknown instruction boundary at ${pc:04X}")
        opcode = prg[pc - 0x8000]
        if opcode not in OPCODES:
            raise ValueError(f"Reached opcode ${opcode:02X} in {statements[pc]} at ${pc:04X}")
        op, mode = OPCODES[opcode]
        size = SIZES[mode]
        after = pc + size
        arg = 0 if size == 1 else prg[pc + 1 - 0x8000] if size == 2 else word(pc + 1)
        if mode == "r":
            arg = after + (arg if arg < 128 else arg - 256)
        instructions[pc] = (op, mode, arg)
        if pc == idle or op in ("rts", "rti") or mode == "j":
            continue
        if mode == "r" or op in ("jmp", "jsr"):
            targets.add(arg)
            queue.append(arg)
        if op == "jmp":
            continue
        if op == "jsr" and arg == jump_engine:
            # JumpEngine consumes the saved JSR address, then tail-jumps via the inline table.
            while statements.get(after) == ".dw":
                # Some listing lines have more than one table word.
                end = min(addr for addr in statements if addr > after)
                for entry in range(after, end, 2):
                    target = word(entry)
                    dynamic_targets.add(target)
                    queue.append(target)
                after = end
            continue
        if op == "jsr":
            dynamic_targets.add(after)
        if mode == "r" and statements.get(after) in (".db", ".dw"):
            if statements[after] == ".dw" or prg[after - 0x8000] != 0x2c:
                # A number of unconditional Bxx idioms sit just before tables.
                # Keep the branch and trap if the claimed dead edge is ever taken.
                continue
        queue.append(after)
    return instructions, targets | dynamic_targets, dynamic_targets


def instruction_c(pc, op, mode, arg, symbols):
    if pc == symbols["endlessloop"]:
        return "return 0;"
    after = pc + SIZES[mode]
    if op in BRANCHES:
        return f"if ({BRANCHES[op]}) goto L{arg:04X};"
    if op == "jmp":
        return f"destination = zp_word({arg}); goto dispatch;" if mode == "j" else f"goto L{arg:04X};"
    if op == "jsr":
        return f"PUSH(0x{(after - 1) >> 8:02x}); PUSH(0x{(after - 1) & 255:02x}); goto L{arg:04X};"
    if op == "rts":
        return "destination = PULL(); destination += (PULL() << 8) + 1; goto dispatch;"
    if op == "rti":
        return "return 0;"
    if op in ("sei", "cld", "nop"):
        return "(void)0;"
    if op in ("clc", "sec"):
        return f"carry = {int(op == 'sec')};"
    if op in ("inx", "iny", "dex", "dey"):
        register = op[-1]
        return f"nz = {'++' if op[0] == 'i' else '--'}{register};"
    if op in ("tax", "tay", "txa", "tya"):
        return f"nz = {op[2]} = {op[1]};"
    if op == "txs":
        return "s = x;"
    if op == "pha":
        return "PUSH(a);"
    if op == "pla":
        return "nz = a = PULL();"

    base = f"0x{arg:02x}"
    address = {"z": base, "zx": f"(uint8_t)({base} + x)", "zy": f"(uint8_t)({base} + y)",
               "w": base, "wx": f"(uint16_t)({base} + x)", "wy": f"(uint16_t)({base} + y)",
               "p": f"zp_word((uint8_t)({base} + x))", "q": f"(uint16_t)(zp_word({base}) + y)"}.get(mode)
    if mode == "a":
        read, store = "a", "a = result;"
    elif mode == "i":
        read, store = base, None
    else:
        direct_ram = mode.startswith("z") or (mode.startswith("w") and arg < 0x700)
        if direct_ram:
            read, store = f"ram[{address}]", f"ram[{address}] = result;"
        elif mode.startswith("w") and arg >= 0x8000 and arg <= 0xff00:
            read, store = f"prg[{address} - 0x8000]", None
        else:
            read, store = f"bus_read({address})", f"bus_write({address}, result);"
    if op.startswith("ld"):
        return f"nz = {op[-1]} = {read};"
    if op.startswith("st"):
        return store.replace("result", op[-1])
    if op in ("ora", "and", "eor"):
        return f"nz = a {'|&^'[('ora', 'and', 'eor').index(op)]}= {read};"
    if op in ("cmp", "cpx", "cpy"):
        register = "a" if op == "cmp" else op[-1]
        return f"result = {register} - {read}; carry = result < 256; nz = (uint8_t)result;"
    if op in ("adc", "sbc"):
        rhs = read if op == "adc" else f"(uint8_t)~({read})"
        return f"result = a + {rhs} + carry; carry = result >> 8; nz = a = result;"
    if op == "bit":
        return f"result = {read}; nz = ((result & 128) << 1) | (uint8_t)(a & result);"
    if op in ("inc", "dec"):
        change = "+" if op == "inc" else "-"
        return f"result = (uint8_t)({read} {change} 1); nz = result; {store}"
    if op in ("asl", "lsr", "rol", "ror"):
        shift = {"asl": "result << 1", "rol": "(result << 1) | carry",
                 "lsr": "result >> 1", "ror": "(result >> 1) | (carry << 7)"}[op]
        bit = "result >> 7" if op in ("asl", "rol") else "result & 1"
        return f"result = {read}; nz = (uint8_t)({shift}); carry = {bit}; result = nz; {store}"
    raise ValueError(f"Unsupported instruction {op} at ${pc:04X}")


def emit_bytes(name, payload):
    rows = (", ".join(f"0x{b:02x}" for b in payload[i:i+16]) for i in range(0, len(payload), 16))
    return f"static const uint8_t {name}[] = {{\n    " + ",\n    ".join(rows) + "\n};\n"


def generate(asm_path, rom_path, stage):
    assembly = input_bytes(asm_path, ".asm")
    rom = input_bytes(rom_path, ".nes")
    if (len(rom) != 40976 or rom[:7] != b"NES\x1a\x02\x01\x01" or
            hashlib.sha256(rom[16:]).hexdigest() !=
            "fcb6a0ef3a20c19b356005fbb21dc8009563b1cb5a9aaebc8e9386b4a8c5912e"):
        raise ValueError("Expected the supplied Super Mario Bros. World ROM payload")
    prg = rom[16:0x8010]
    symbols, statements = read_listing(assembly, prg)
    instructions, labels, dispatch = discover(prg, symbols, statements)
    ordered = sorted(instructions)
    nonadjacent = {}
    for i, pc in enumerate(ordered[:-1]):
        op, mode, _ = instructions[pc]
        if op in ("jmp", "jsr", "rts", "rti"):
            continue
        after = pc + SIZES[mode]
        if after in instructions and ordered[i + 1] != after:
            # SMB uses a raw BIT opcode to skip an embedded two-byte instruction.
            # Both entry points are valid, but only one runs on each path.
            nonadjacent[pc] = after
            labels.add(after)
    names = {addr: name for name, addr in symbols.items() if addr >= 0x8000}
    # The ROM bytes also serve as game tables, including the inline jump tables.
    (stage / "cart.inc").write_text(emit_bytes("prg", prg) + emit_bytes("chr", rom[0x8010:]))
    # Evaluate the same integer mixer curves once, outside the real-time loop.
    mixer = (("pulse_mix", 31, 75800, 8128), ("tnd_mix", 203, 163670, 24329))
    (stage / "mixer.inc").write_text("".join(
        f"static const uint16_t {name}[{length}] = {{\n    " +
        ", ".join(str(36 * (num * i // (base + 100 * i))) for i in range(length)) + "\n};\n"
        for name, length, num, base in mixer))
    lines = ["static int game_code(int nmi) {", "    uint8_t a = 0, x = 0, y = 0, s = 255;",
             "    uint16_t result, destination;", "    unsigned nz = 0, carry = 0;",
             "#define PUSH(v) (ram[0x100u + s--] = (v))",
             "#define PULL() (ram[0x100u + ++s])",
             f"    if (nmi) goto L{symbols['nonmaskableinterrupt']:04X};",
             f"    goto L{symbols['start']:04X};"]
    for pc in ordered:
        op, mode, arg = instructions[pc]
        if pc in names:
            lines.append(f"    // {names[pc]}")
        if pc in labels:
            lines.append(f"L{pc:04X}:;")
        if pc in (symbols["vblank1"], symbols["vblank2"]):
            lines.append("    ppu.status |= 0x80;")
        if pc == symbols["sprite0clr"]:
            lines.append("    ppu.status &= ~0xc0;")
        if pc == symbols["sprite0hit"]:
            lines.append("    ppu.status |= 0x40;")
        if pc == symbols["skipsprite0"]:
            lines.append("    ppu_capture_scroll();")
        lines.append(f"    {instruction_c(pc, op, mode, arg, symbols)}")
        if pc in nonadjacent:
            lines.append(f"    goto L{nonadjacent[pc]:04X};")
        elif mode == "r" and pc + 2 not in instructions:
            lines.append(f"    return 0x{pc + 2:04x};")
    lines += ["dispatch:", "    switch (destination) {"]
    lines += [f"    case 0x{addr:04x}: goto L{addr:04X};" for addr in sorted(dispatch)]
    lines += ["    default: return destination ? destination : -1;", "    }", "#undef PUSH", "#undef PULL", "}"]
    (stage / "game.inc").write_text("\n".join(lines) + "\n")
    print(f"Verified 32 KiB PRG against the listing and translated {len(instructions):,} instructions.", flush=True)
