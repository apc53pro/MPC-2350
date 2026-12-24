"""Differential fuzzing of NARMCC against arm-none-eabi-gcc.

Generates random, UB-free Tiny-C programs (wrapping arithmetic, masked
indices and shift counts, guarded division), compiles each with NARMCC at the
requested levels and with GCC -O1 -fwrapv, executes all images in Unicorn and
compares main()'s result.  Failing programs are kept in --keep.
"""
from __future__ import annotations

import argparse
import random
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import narmcc_gcc_benchmark as bench  # noqa: E402

INT_TYPES = ["int", "unsigned", "short", "unsigned short", "char", "signed char"]


class Gen:
    def __init__(self, rng: random.Random, floats: bool):
        self.r = rng
        self.floats = floats
        self.globals: list[tuple[str, str]] = []   # (type, name) scalars
        self.arrays: list[tuple[str, str]] = []    # (element type, name) [16]
        self.funcs: list[tuple[str, list[tuple[str, str]], str]] = []
        self.struct_array = "sa"

    def type(self):
        return self.r.choice(INT_TYPES)

    def const(self):
        c = self.r.choice([0, 1, 2, 3, 7, 8, 15, 16, 31, 100, 255, 256, 1000, 4095, 65535, 0x7fffffff,
                           self.r.randrange(0, 1 << 32), self.r.randrange(-1000, 1000)])
        if c < 0:
            return f"({c})"
        return f"{c}u" if c > 0x7fffffff else str(c)

    def lvalue(self, scope, depth):
        choice = self.r.randrange(6)
        if choice == 0 and self.arrays:
            t, name = self.r.choice(self.arrays)
            return f"{name}[({self.expr(scope, depth + 1)}) & 15]"
        if choice == 1:
            return f"{self.struct_array}[({self.expr(scope, depth + 1)}) & 7].{self.r.choice(['a', 'b', 'c', 'd'])}"
        if choice == 2 and "p" in [n for _, n in scope]:
            return f"p[({self.expr(scope, depth + 1)}) & 15]"
        if choice == 3 and self.globals:
            return self.r.choice(self.globals)[1]
        scalars = [n for t, n in scope if t != "int *"]
        if scalars:
            return self.r.choice(scalars)
        return self.r.choice(self.globals)[1]

    def expr(self, scope, depth=0):
        r = self.r
        if depth > 3 or r.random() < 0.25:
            pick = r.randrange(4)
            if pick == 0:
                return self.const()
            if pick == 1 and scope:
                names = [n for t, n in scope if t != "int *"]
                if names:
                    return r.choice(names)
            return self.lvalue(scope, depth + 1) if depth < 4 else self.const()
        k = r.randrange(15)
        a = self.expr(scope, depth + 1)
        b = self.expr(scope, depth + 1)
        if k <= 5:
            op = r.choice(["+", "-", "*", "&", "|", "^", "+", "-"])
            return f"({a} {op} {b})"
        if k == 6:
            op = r.choice(["<<", ">>"])
            return f"({a} {op} (({b}) & 31))"
        if k == 7:
            op = r.choice(["/", "%"])
            # guarded divisor; avoid INT_MIN / -1 by making the divisor unsigned when signed
            return f"((unsigned)({a}) {op} (((unsigned)({b}) & 255u) + 1u))" if r.random() < 0.5 else \
                   f"(({a}) {op} (int)((((unsigned)({b})) & 127u) + 1u))"
        if k == 8:
            op = r.choice(["<", ">", "<=", ">=", "==", "!="])
            return f"({a} {op} {b})"
        if k == 9:
            return f"({a} {r.choice(['&&', '||'])} {b})"
        if k == 10:
            return f"({self.expr(scope, depth + 1)} ? {a} : {b})"
        if k == 11:
            return f"(({self.type()})({a}))"
        if k == 12:
            return f"({r.choice(['-', '~', '!'])}{a})"
        consts = [str(r.choice([3, 5, 7, 10, 12, 100, 1000, 37, 255]))]
        op = r.choice(["*", "/", "%"])
        return f"({a} {op} {consts[0]})"

    def stmt(self, scope, depth, loops):
        r = self.r
        k = r.randrange(12 if depth < 3 else 6) if loops == 0 or r.random() < 0.9 else 5
        ind = "    " * (depth + 1)
        if k <= 3:
            op = r.choice(["=", "=", "+=", "-=", "^=", "|=", "&=", "*="])
            return f"{ind}{self.lvalue(scope, 0)} {op} {self.expr(scope)};\n"
        if k == 4:
            return f"{ind}{self.lvalue(scope, 0)}{r.choice(['++', '--'])};\n"
        if k == 5:
            return f"{ind}acc = acc * 31u + (unsigned)({self.expr(scope)});\n"
        if k == 6:
            s = f"{ind}if ({self.expr(scope)}) {{\n{self.block(scope, depth + 1, loops)}{ind}}}"
            if r.random() < 0.5:
                s += f" else {{\n{self.block(scope, depth + 1, loops)}{ind}}}"
            return s + "\n"
        if k == 7:
            v = f"i{depth}"
            n = r.choice([1, 2, 3, 5, 8, 16])
            body = self.block(scope + [("int", v)], depth + 1, loops + 1)
            return f"{ind}for (int {v} = 0; {v} < {n}; {v}++) {{\n{body}{ind}}}\n"
        if k == 8:
            v = f"w{depth}"
            n = r.choice([2, 4, 7])
            body = self.block(scope, depth + 1, loops + 1)
            extra = f"{ind}    if ({self.expr(scope)}) break;\n" if r.random() < 0.3 else ""
            return f"{ind}{{ int {v} = {n}; while ({v}-- > 0) {{\n{extra}{body}{ind}}} }}\n"
        if k == 9:
            cases = ""
            for c in r.sample(range(8), r.randrange(1, 5)):
                brk = "break;" if r.random() < 0.8 else ""
                cases += f"{ind}case {c}: {self.stmt(scope, depth + 1, loops).strip()} {brk}\n"
            if r.random() < 0.5:
                cases += f"{ind}default: {self.stmt(scope, depth + 1, loops).strip()} break;\n"
            return f"{ind}switch (({self.expr(scope)}) & 7) {{\n{cases}{ind}}}\n"
        if k == 10:
            v = f"d{depth}_{r.randrange(1000)}"
            t = self.type()
            return f"{ind}{{ {t} {v} = ({t})({self.expr(scope)});\n{self.block(scope + [(t, v)], depth + 1, loops)}{ind}}}\n"
        if k == 11 and r.random() < 0.45:
            # induction-variable shapes: indexed arrays, strides, pointer walks, do-while counters
            t, arr = r.choice(self.arrays)
            v = f"j{depth}_{r.randrange(1000)}"
            shape = r.randrange(5)
            body = self.block(scope + [("int", v)], depth + 1, loops + 1) if r.random() < 0.3 else ""
            if shape == 0:
                lo, hi = r.choice([(0, 16), (1, 16), (0, 15), (3, 9)])
                op = r.choice(["=", "+=", "^="])
                return (f"{ind}for (int {v} = {lo}; {v} < {hi}; {v}++) {{ {arr}[{v}] {op} ({t})({self.expr(scope, 2)} + {v});"
                        f" acc += (unsigned){arr}[{v}];\n{body}{ind}}}\n")
            if shape == 1:
                return (f"{ind}for (int {v} = 0; {v} + 1 < 16; {v} += {r.choice([1, 2, 3])}) {{ "
                        f"acc = acc * 3u + (unsigned){arr}[{v}] - (unsigned){arr}[{v} + 1];\n{body}{ind}}}\n")
            if shape == 2:
                return (f"{ind}{{ {t} *q = {arr}; for (int {v} = 0; {v} < 16; {v}++) {{ acc += (unsigned)*q; "
                        f"*q++ {r.choice(['=', '+=', '^='])} ({t})({self.expr(scope, 2)}); }} }}\n")
            if shape == 3:
                n = r.choice(["1", "4", "(int)((unsigned)(" + self.expr(scope, 2) + ") & 15u) + 1"])
                return (f"{ind}{{ int {v} = {n}; do {{ acc ^= (unsigned){arr}[{v} & 15] + {v};\n{body}{ind}}} "
                        f"while (--{v} > 0); }}\n")
            hi = r.choice(["16", "(int)((unsigned)(" + self.expr(scope, 2) + ") & 15u)"])
            return (f"{ind}{{ int {v} = 0; while ({v} < {hi}) {{ acc += (unsigned){arr}[{v}] * {r.choice([1, 3, 7])}u; "
                    f"{v}++; }} acc ^= (unsigned){v}; }}\n")
        if k == 11 and loops:
            return f"{ind}if ({self.expr(scope)}) {r.choice(['continue', 'break'])};\n"
        if k == 11 and self.funcs and depth <= 1:
            # calls only at statement level, so evaluation order is never ambiguous
            name, params, ret = r.choice(self.funcs)
            args = ", ".join("ga" if t == "int *" else self.expr(scope, 2) for t, _ in params)
            v = f"c{depth}_{r.randrange(1000)}"
            return f"{ind}{{ {ret} {v} = {name}({args}); {self.lvalue(scope, 0)} {r.choice(['=', '+=', '^='])} {v}; }}\n"
        return f"{ind}acc ^= (unsigned)({self.expr(scope)});\n"

    def block(self, scope, depth, loops):
        return "".join(self.stmt(scope, depth, loops) for _ in range(self.r.randrange(1, 4)))

    def program(self):
        r = self.r
        out = ["struct S { int a; unsigned short b; signed char c; unsigned d; };\n",
               "struct S sa[8];\nint ga[16];\nunsigned acc;\n"]
        for i in range(r.randrange(2, 5)):
            t = self.type()
            self.globals.append((t, f"g{i}"))
            out.append(f"{t} g{i} = ({t}){self.const()};\n")
        for i in range(r.randrange(1, 3)):
            t = self.type()
            self.arrays.append((t, f"arr{i}"))
            out.append(f"{t} arr{i}[16];\n")
        self.arrays.append(("int", "ga"))
        for f in range(r.randrange(2, 5)):
            params = [(self.type(), f"a{k}") for k in range(r.randrange(0, 6))]
            if r.random() < 0.3:
                params.append(("int *", "p"))
            ret = self.type()
            scope = list(params)
            body = self.block([s for s in scope], 0, 0)
            locs = ""
            for k in range(r.randrange(1, 4)):
                t = self.type()
                locs += f"    {t} l{k} = ({t})({self.expr(scope)});\n"
                scope.append((t, f"l{k}"))
            body = self.block(scope, 0, 0)
            ps = ", ".join(f"{t} {n}" for t, n in params) or "void"
            out.append(f"{ret} f{f}({ps}) {{\n{locs}{body}    return ({ret})({self.expr(scope)});\n}}\n")
            self.funcs.append((f"f{f}", params, ret))
        main = "int main(void) {\n"
        for k in range(16):
            main += f"    ga[{k}] = {r.randrange(-500, 500)}; "
        main += "\n    for (int k = 0; k < 8; k++) { sa[k].a = k * 7 - 20; sa[k].b = (unsigned short)(k * 999); sa[k].c = (signed char)(k * 33); sa[k].d = k * 12345u; }\n"
        for _ in range(r.randrange(2, 6)):
            name, params, ret = r.choice(self.funcs)
            args = ", ".join("ga" if t == "int *" else self.const() for t, _ in params)
            main += f"    {{ unsigned t = (unsigned){name}({args}); acc = acc * 17u + t; }}\n"
        main += "    unsigned h = acc;\n"
        for t, n in self.globals:
            main += f"    h = h * 31u + (unsigned){n};\n"
        for t, n in self.arrays:
            main += f"    for (int k = 0; k < 16; k++) h = h * 7u + (unsigned){n}[k];\n"
        main += "    for (int k = 0; k < 8; k++) h = h * 3u + (unsigned)sa[k].a + sa[k].b + (unsigned)sa[k].c + sa[k].d;\n"
        main += "    return (int)(h & 0x7fffffff);\n}\n"
        out.append(main)
        return "".join(out)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, default=ROOT / "narmcc.exe")
    parser.add_argument("--arm-bin", type=Path, default=bench.DEFAULT_ARM)
    parser.add_argument("--count", type=int, default=200)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--levels", default="0,2,3")
    parser.add_argument("--keep", type=Path, default=ROOT / "fuzz_failures")
    parser.add_argument("--narmcc-flags", default="", help="Extra NARMCC options, e.g. --preemptive")
    args = parser.parse_args()
    bench.NARMCC_FLAGS[:] = args.narmcc_flags.split()
    objdump = bench.tool(args.arm_bin, "objdump")
    levels = [int(x) for x in args.levels.split(",")]
    failures = 0
    with tempfile.TemporaryDirectory(prefix="narmcc-fuzz-") as temp:
        work = Path(temp)
        for n in range(args.count):
            seed = args.seed + n
            source_text = Gen(random.Random(seed), False).program()
            source = work / f"fuzz{seed}.c"
            source.write_text(source_text)
            try:
                expected = bench.run_gcc(args.arm_bin, source, ["-O1", "-fwrapv"], work, objdump, count=False)[0]
            except Exception as error:
                print(f"seed {seed}: gcc/oracle error {str(error).strip().splitlines()[-1][:120]}")
                continue
            bad = []
            for level in levels:
                try:
                    got = bench.run_narmcc(args.compiler.resolve(), source, level, work, objdump, count=False)[0]
                except Exception as error:
                    got = f"error: {str(error).strip().splitlines()[-1][:160]}"
                if got != expected:
                    bad.append((level, got))
            if bad:
                failures += 1
                args.keep.mkdir(exist_ok=True)
                (args.keep / f"fuzz{seed}.c").write_text(source_text)
                print(f"seed {seed}: expected {expected:#x}; " + "; ".join(
                    f"-O{l}: {g:#x}" if isinstance(g, int) else f"-O{l}: {g}" for l, g in bad), flush=True)
            elif n % 25 == 0:
                print(f"seed {seed}: ok ({expected:#x})", flush=True)
    print(f"{args.count} programs, {failures} mismatches")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
