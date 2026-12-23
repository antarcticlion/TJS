#!/usr/bin/env python3
"""Build every variant from the VM sources of commit BASE. Usage: build.py OUTDIR

BASE is the last commit whose VM works on BCT integers; the shipped VM has used 20-trit words since then,
so variant T can only be built from the older sources."""
import re, subprocess, sys, pathlib
from concurrent.futures import ThreadPoolExecutor
HERE = pathlib.Path(__file__).resolve().parent
BASE = "5685661"
SRC = None   # set by main(): OUTDIR/base_src
RB = HERE / "src"
VAR = {"T": "-DRB_T", "B1": "-DRB_B1", "T20": "-DRB_T20 -DRB_WORD", "B2": "-DRB_B2 -DRB_WORD", "G": "-DRB_B2 -DRB_G -DRB_WORD",
       "T20p": "-DRB_T20 -DRB_WORD -DRB_OTHERPOW", "B2p": "-DRB_B2 -DRB_WORD -DRB_OTHERPOW"}
CAP = 256   # bytes per component, the same for every variant (shipped: 128)
CC = ["gcc", "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Wno-unused-function"]

def run(cmd):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if p.returncode or p.stderr:
        print(" ".join(map(str, cmd)), "\n", p.stderr, file=sys.stderr)
    if p.returncode:
        sys.exit(1)

def checkout_base(out):
    """Copy tjs_sgx/src as of BASE into out/base_src."""
    d = out / "base_src"; d.mkdir(parents=True, exist_ok=True)
    git = ["git", "-C", str(HERE.parent)]
    names = subprocess.run([*git, "ls-tree", "--full-tree", "--name-only", f"{BASE}:./tjs_sgx/src"], capture_output=True, text=True, check=True).stdout.split()
    for n in names:
        (d / n).write_bytes(subprocess.run([*git, "show", f"{BASE}:./tjs_sgx/src/{n}"], capture_output=True, check=True).stdout)
    return d

def main(out):
    global SRC
    out = pathlib.Path(out).resolve()
    SRC = checkout_base(out)
    hdr = (SRC / "tjs_bct.h").read_text()
    hdr, n = re.subn(r"(#define TJS_BIGNUM_MAX_BYTES) 128u", rf"\1 {CAP}u", hdr); assert n == 1
    word, n = re.subn(r"typedef struct \{\s*uint16_t len;.*?\} TjsInt;",
        "typedef struct {\n    uint16_t len;\n    uint8_t is_nan, neg;\n    union { uint64_t align; uint32_t w[TJS_BIGNUM_MAX_BYTES / 4];"
        " uint8_t bytes[TJS_BIGNUM_MAX_BYTES]; };\n} TjsInt;", hdr, flags=re.S); assert n == 1
    word, n = re.subn(r"\(TJS_BIGNUM_MAX_BYTES \* 3u\)", "(TJS_BIGNUM_MAX_BYTES * 3u + 4u)", word); assert n == 1
    # one compiler and one assembler for every variant; only the literals differ (RB_FORMAT)
    A = out / "tools"; A.mkdir(parents=True, exist_ok=True)
    core = [SRC / "tjs_bct.c", SRC / "tjs_ugr.c", SRC / "tjs_vm.c", SRC / "tjs_hal_host.c"]
    run(["gcc", "-std=gnu99", "-O2", f"-I{SRC}", "-o", A / "sgtcc", *core, SRC / "sgtcc_parse.c", SRC / "sgtcc_codegen.c"])
    run(["gcc", "-std=gnu99", "-O2", f"-I{SRC}", "-Dtjs_ugr_encode_stream=rb_lit_encode", "-c", SRC / "tjsas.c", "-o", A / "tjsas.o"])
    run(["gcc", "-std=gnu99", "-O2", f"-I{SRC}", "-o", A / "tjsas", A / "tjsas.o", *core, SRC / "tjs_isa.c", RB / "rb_lit.c"])
    def variant(job):
            name, fast = job
            defs = VAR[name]
            d = out / (name + fast); d.mkdir(parents=True, exist_ok=True)
            (d / "tjs_bct.h").write_text(word if "RB_WORD" in defs else hdr)
            inc = [*defs.split(), *(["-DRB_FASTLOAD"] if fast else []), "-include", d / "tjs_bct.h", f"-I{d}", f"-I{SRC}", f"-I{RB}"]
            objs = []
            def cc(src, o, extra=()):
                run([*CC, *extra, *inc, "-c", src, "-o", d / o]); objs.append(d / o)
            # instruction stream reader: always the shipped BCT code
            (d / "bct").mkdir(exist_ok=True); (d / "bct" / "tjs_bct.h").write_text(hdr)
            # the decimal printer's buffer has to grow with the capacity
            bct, n = re.subn(r"char rev\[256\]", "char rev[700]", (SRC / "tjs_bct.c").read_text()); assert n == 1
            (d / "bct" / "tjs_bct.c").write_text(bct)
            run([*CC, "-include", d / "bct" / "tjs_bct.h", f"-I{SRC}", "-c", d / "bct" / "tjs_bct.c", "-o", d / "bct.o"])
            objs.append(d / "bct.o")
            if name != "T":
                syms = subprocess.run(["nm", "-g", "--defined-only", d / "bct.o"], capture_output=True, text=True).stdout.split()[2::3]
                run(["objcopy", *[f"--redefine-sym={s}=bct_{s}" for s in syms if re.match(r"tjs_int_(?!to_tribble)", s)], d / "bct.o"])
                cc(RB / "rb_common.c", "common.o")
                cc(RB / ("rb_b1.c" if name == "B1" else "rb_word.c"), "kernel.o")
            cc(RB / "rb_ugr.c", "ugr.o")
            cc(SRC / "tjs_vm.c", "vm.o")
            libs = ["-lgmp"] if name == "G" else []
            for prog in ("rb_ktest", "rb_run", "rb_kbench"):
                if (RB / f"{prog}.c").exists():
                    run([*CC, *inc, RB / f"{prog}.c", *objs, *libs, "-o", d / prog])
            if (RB / "rb_run.c").exists() and not fast:
                w = [f"-Wl,--wrap={s}" for s in ("tjs_int_gcd", "tjs_int_divmod_trunc", "tjs_int_mul", "tjs_int_add", "tjs_int_sub", "tjs_ugr_encode_stream",
                     "tjs_ugr_decode_stream", "tjs_ugr_decode_stored", "tjs_int_tla_binary", "tjs_int_tla_det", "tjs_int_shl_trits", "tjs_int_shr_trits",
                     "tjs_int_pow3_exp" if name == "T" else "rb_powr_exp")]
                run([*CC, *inc, "-DRB_PROF", RB / "rb_run.c", *objs, *libs, *w, "-o", d / "rb_prof"])
            print("built", name + fast)
    with ThreadPoolExecutor(3) as ex:
        list(ex.map(variant, [(n, f) for n in VAR for f in ("", "f") if not (f and n.endswith("p"))]))
if __name__ == "__main__":
    main(sys.argv[1])
