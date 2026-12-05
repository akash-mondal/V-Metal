"""Build gtav_game.dylib from ReXGlue codegen output, the way the installer does on a player's Mac.

Developer-side twin of the installer's build step (loader/src/install.cpp Compile, Link): compiles
every generated source with the freestanding prefix header (gtav/fs/gtav_pch.h) and links a dylib
with no C runtime of its own. memcpy & co. and log2f come from libSystem through libSystem.tbd,
kernel imports from librexruntime.dylib, and the hooks and the bridge are -U (dynamic lookup)
symbols that bind to gtav_fast at load time.

usage: build_game_dll.py LLVM_BIN GENERATED_DIR INTERFACE_DIR OUT_DIR --runtime DYLIB [-j N] [--ios]
  GENERATED_DIR  codegen output (gtav_recomp.*.cpp, gtav_init.cpp, gtav_funcs*.h); its gtav_pch.h
                 is replaced by gtav/fs/gtav_pch.h, so pass a copy, not the dev tree
  INTERFACE_DIR  gtav_hooks.h, gtav_game.exports, gtav_game.undefs (gen_interface.py)
"""
import argparse
import concurrent.futures
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FS = os.path.join(ROOT, "gtav", "fs")

# Keep in sync with loader/src/install.cpp (Compile, Link).
CXXFLAGS = ["--target=arm64-apple-macos15", "-nostdinc++", "-nostdlibinc", "-fno-stack-protector",
            "-O2", "-std=gnu++23",
            "-mcpu=apple-m1", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics",
            "-fno-math-errno", "-DREX_FP_SINGLE_MODE", "-w"]
LDFLAGS = ["-arch", "arm64", "-platform_version", "macos", "15.0", "15.0", "-dylib",
           "-install_name", "@rpath/gtav_game.dylib", "-dead_strip_dylibs", "-O1"]


def find_tool(llvm_bin, names):
    for n in names:
        p = os.path.join(llvm_bin, n)
        if os.path.isfile(p):
            return p
    sys.exit(f"none of {names} in {llvm_bin}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("llvm_bin")
    ap.add_argument("generated")
    ap.add_argument("interface")
    ap.add_argument("out")
    ap.add_argument("-j", type=int, default=os.cpu_count())
    ap.add_argument("--runtime", required=True, help="librexruntime.dylib to link the kernel imports against")
    ap.add_argument("--simde", help="folder holding simde/ (default: the SDK's thirdparty)")
    ap.add_argument("--ios", action="store_true",
                    help="build gtav_game.dylib for the iOS app (arm64-apple-ios17, A14+)")
    a = ap.parse_args()
    # GTAV_GAME_DEFINES="NAME ...": extra defines for the generated code (experiments).
    extra_defs = ["-D" + d for d in os.environ.get("GTAV_GAME_DEFINES", "").split()]

    clang = find_tool(a.llvm_bin, ["clang++", "clang"])
    lld = find_tool(a.llvm_bin, ["ld64.lld", "ld"])
    cxxflags = CXXFLAGS
    if a.ios:
        cxxflags = [f for f in cxxflags if not f.startswith(("--target=", "-mcpu="))] + \
            ["--target=arm64-apple-ios17.0", "-mcpu=apple-a14"]
    # (GTAV_EXTRA_CXXFLAGS: flag experiments, e.g. A/B builds)
    cxxflags = cxxflags + os.environ.get("GTAV_EXTRA_CXXFLAGS", "").split()
    obj_dir = os.path.join(a.out, "obj")
    os.makedirs(obj_dir, exist_ok=True)

    shutil.copy(os.path.join(FS, "gtav_pch.h"), os.path.join(a.generated, "gtav_pch.h"))
    shutil.copy(os.path.join(FS, "layout_check.h"), os.path.join(a.generated, "layout_check.h"))
    shutil.copy(os.path.join(a.interface, "gtav_hooks.h"), os.path.join(a.generated, "gtav_hooks.h"))

    sources = sorted(os.path.join(a.generated, f) for f in os.listdir(a.generated)
                     if f.startswith("gtav_recomp.") and f.endswith(".cpp"))
    sources += [os.path.join(a.generated, "gtav_init.cpp"), os.path.join(FS, "game_dll.cpp")]
    # simde: the SSE intrinsics on NEON.
    inc = ["-isystem", os.path.join(FS, "include"),
           "-isystem", a.simde or os.path.join(ROOT, "rexglue-sdk", "thirdparty", "simde"), "-I", a.generated]

    # An object is reused only if it is newer than its source and than the headers every source
    # includes (the shutil.copy above gives the copies a new time, so compare with the originals).
    hdr_time = max(os.path.getmtime(h) for h in (os.path.join(FS, "gtav_pch.h"),
                                                 os.path.join(FS, "layout_check.h"),
                                                 os.path.join(a.interface, "gtav_hooks.h")))

    def compile_one(src):
        obj = os.path.join(obj_dir, os.path.basename(src) + ".o")
        if os.path.exists(obj) and os.path.getmtime(obj) > max(os.path.getmtime(src), hdr_time):
            return obj, 0.0, ""
        t = time.time()
        # clang-19 is the one binary in the bundled LLVM; it acts as clang++ with --driver-mode.
        drv = ["--driver-mode=g++"] if os.path.basename(clang).startswith("clang-") else []
        r = subprocess.run([clang] + drv + cxxflags + extra_defs + inc + ["-c", src, "-o", obj],
                           capture_output=True, text=True)
        return (obj if r.returncode == 0 else None), time.time() - t, r.stderr[-2000:]

    t0 = time.time()
    objs, done = [], 0
    with concurrent.futures.ThreadPoolExecutor(a.j) as ex:
        for obj, secs, err in ex.map(compile_one, sources):
            done += 1
            if obj is None:
                sys.exit(f"compile failed:\n{err}")
            objs.append(obj)
            if done % 25 == 0 or done == len(sources):
                print(f"compiled {done}/{len(sources)} ({time.time() - t0:.0f} s)", flush=True)

    rsp = os.path.join(a.out, "link.rsp")
    with open(rsp, "w") as f:
        f.write("\n".join(f'"{o}"' for o in objs))
    undefs = [l.strip() for l in open(os.path.join(a.interface, "gtav_game.undefs")) if l.strip()]
    urs = os.path.join(a.out, "undefs.rsp")
    with open(urs, "w") as f:
        f.write("\n".join(f"-U {u}" for u in undefs))
    t = time.time()
    ldflags = LDFLAGS
    tbd = os.path.join(ROOT, "tools", "game_dll", "libSystem.tbd")
    if a.ios:
        ldflags = list(LDFLAGS)
        i = ldflags.index("-platform_version")
        ldflags[i + 1:i + 4] = ["ios", "17.0", "17.0"]
        tbd = os.path.join(ROOT, "tools", "game_dll", "libSystem_ios.tbd")
    subprocess.run([lld] + ldflags +
                   ["-exported_symbols_list", os.path.join(a.interface, "gtav_game.exports"),
                    tbd, a.runtime,
                    "-o", os.path.join(a.out, "gtav_game.dylib"), f"@{urs}", f"@{rsp}"],
                   check=True)
    print(f"linked gtav_game.dylib in {time.time() - t:.0f} s, total {time.time() - t0:.0f} s")


if __name__ == "__main__":
    main()
