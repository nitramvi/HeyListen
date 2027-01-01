# Copyright (C) 2026 Sacrappy

r"""Shared by the ORACLE tests (test_*_oracle.py): a native unit replayed against the REAL lifted text of the game function it replaces.

Nothing of the game is kept in the repo: the lifted function (and its callees, by direct calls) is copied at run time from the lift's work folder
(HL_GEN, default E:\OOT\builder-work\sa\gen; the generated runtime header from HL_RT, default <gen>/../build/rt64) into a temporary header, the image
bytes the function reads (tables) from the user's dump (nx2/kit.py: OOT_EXEFS / OOT_DUMP) into a temporary segments file. No lift or no dump: the
test says SKIP and succeeds. The programs are built with the compiler named by --cc / --cxx (llvm-mingw clang on PATH first) and the game's flags.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "nx2"), str(ROOT / "third_party/a64-kit/lift")]

HEAD = re.compile(r"^void f_([0-9a-f]{8})\(Ctx \*__restrict A64_NOESC c\) \{$", re.M)


def find_gen():
    gen = Path(os.environ.get("HL_GEN", r"E:\OOT\builder-work\sa\gen"))
    if not gen.is_dir():
        gen = Path("/mnt/e/OOT/builder-work/sa/gen")
    return gen if gen.is_dir() else None


def find_rt(gen):
    rt = Path(os.environ.get("HL_RT", str(gen.parent / "build" / "rt64")))
    return rt if (rt / "a64.h").is_file() else None


class Lift:
    def __init__(self, gen):
        self.gen = gen
        self.index = {}
        for p in sorted(gen.glob("code_*.c")):
            s = p.read_text(encoding="utf-8", errors="replace")
            ms = list(HEAD.finditer(s))
            for i, m in enumerate(ms):
                a = m.group(1)
                if a not in self.index:
                    end = ms[i + 1].start() if i + 1 < len(ms) else len(s)
                    self.index[a] = s[m.start():end]

    def closure(self, roots, stop=()):
        """The functions reachable from roots by direct calls (f_xxxxxxxx names), not entering `stop`: {addr: text}."""
        seen, work = {}, list(roots)
        while work:
            a = work.pop()
            if a in seen or a in stop:
                continue
            t = self.index.get(a)
            if t is None:
                raise SystemExit("the lift has no function %s" % a)
            t = re.sub(r"^.*/\* hl gate [0-9a-f]{8} \*/\n", "", t, flags=re.M)   # (the gates' lines are not part of the function)
            seen[a] = t
            work.extend(re.findall(r"\bf_([0-9a-f]{8})\b", t))
        return seen

    def header(self, funcs, extra_decls=""):
        out = [extra_decls]
        out += ["void f_%s(Ctx *A64_NOESC);" % a for a in funcs]
        out += list(funcs.values())
        out.append("static void oracle_register_all(void) {")
        out += ["    oracle_register(0x%sULL, f_%s);" % (a, a) for a in funcs]
        out.append("}")
        return "\n".join(out) + "\n"


def image_segments(ranges=None):
    """The dump's bytes as the segments file the harness loads: the listed [(address, length)], or (None) the whole image (code and data, ~96 MB: the
    lifted code reads constants all over it). None without a dump."""
    import site
    sys.path.append(site.getusersitepackages())   # (lz4, for the image reader: python -I hides the user site)
    import kit
    if not kit.EXEFS:
        return None
    import image as eden_image
    img = eden_image.EdenImage(kit.need_exefs())
    if ranges is None:
        base = 0x80000000
        ranges = [(base, img.end - base)]
    return b"".join(struct.pack("<QQ", a, n) + img.read(a, n) for a, n in ranges)


def game_flags():
    from host_cpu import host_march
    return ["-march=" + (os.environ.get("RX_MARCH") or host_march()), "-ffp-contract=off"]


def build_and_run(name, test_c, gen_header, segments, cxx_sources, extra_args, cc="clang", cxx="clang++", timeout=600, extra_include=()):
    """Compile test_c against the lifted header, the runtime and hl_replay.c, link the native sources, run with the segments file."""
    gen = find_gen()
    rt = find_rt(gen)
    keep = os.environ.get("HL_ORACLE_KEEP")   # (a fixed folder, kept: to debug the built program)
    with (tempfile.TemporaryDirectory(prefix="hl-oracle-") if not keep else __import__("contextlib").nullcontext(keep)) as tmp:
        tmp = Path(tmp)
        tmp.mkdir(parents=True, exist_ok=True)
        for f in ("a64.h",):
            (tmp / f).write_bytes((rt / f).read_bytes())
        for f in ("a64_suyu.h", "a64_fpx.h", "a64_suyu.c"):
            (tmp / f).write_bytes((gen / f).read_bytes())
        (tmp / "hl_oracle_gen.h").write_text(gen_header, encoding="utf-8")
        (tmp / "segments.bin").write_bytes(segments)
        flags = game_flags()
        cdefs = ["-DHL_REPLAY_TEST", "-DA64_STORE_LOG", "-DA64_LIFT_ATOMIC_LOG"] + os.environ.get("HL_ORACLE_CFLAGS", "").split()   # (HL_ORACLE_CFLAGS: a unit's mutants, -DEPA_MUTANT=n)
        incs = ["-I" + str(tmp), "-I" + str(ROOT / "tests"), "-I" + str(ROOT / "host"), "-I" + str(ROOT / "native/include")] + ["-I" + str(p) for p in extra_include]
        common = ["-O1", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Wno-unused-label", *flags]
        objs = []
        for src, lang in ((test_c, "c"), (ROOT / "host/hl_replay.c", "c"), (tmp / "a64_suyu.c", "c")):
            obj = tmp / (Path(src).stem + ".o")
            cmd = [cc, "-std=gnu11", *common, *cdefs, *incs, "-c", str(src), "-o", str(obj)]
            if Path(src).name == "hl_replay.c":
                cmd[1:1] = ["-include", str(tmp / "a64.h")]
            subprocess.run(cmd, check=True, cwd=tmp)
            objs.append(str(obj))
        for src in cxx_sources:
            obj = tmp / (Path(src).stem + "_cxx.o")
            subprocess.run([cxx, "-std=c++20", "-O1", *flags, "-Wall", "-Wextra", "-I", str(ROOT / "native/include"), "-c", str(src), "-o", str(obj)], check=True)
            objs.append(str(obj))
        exe = tmp / (name + ".exe")
        subprocess.run([cxx, *objs, "-o", str(exe), "-pthread"], check=True)
        r = subprocess.run([str(exe), str(tmp / "segments.bin"), *extra_args], timeout=timeout, capture_output=True, text=True)
        sys.stdout.write(r.stdout[-6000:])
        if r.returncode:
            sys.stdout.write(r.stderr[-1500:])
        return r.returncode
