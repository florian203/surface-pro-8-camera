# SPDX-License-Identifier: GPL-3.0-only
"""Run the standalone camera tests without opening a device."""
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def run_tests(source, build):
    subprocess.run([sys.executable, "-B", HERE / "modes.py"], check=True)
    isp = source / "src/libcamera/software_isp"
    lib = build / "src/libcamera"
    ipa = build / "src/ipa/simple"
    # Test buffers are memfds without the DMA sync ioctl. Limit this log
    # override to the synthetic processes, with the specific rule last.
    env = dict(os.environ, LD_LIBRARY_PATH=f"{lib}:{lib}/base",
               LIBCAMERA_IPA_MODULE_PATH=str(ipa), LIBCAMERA_LOG_LEVELS="*:ERROR,DmaBufAllocator:FATAL",
               LIBCAMERA_IPA_CONFIG_PATH=str(HERE.parent / "profiles"))
    subprocess.run([build / "src/apps/ipa-verify/ipa_verify", ipa / "ipa_soft_simple.so"],
                   check=True, env=env)
    includes = [build / "include", source / "include", build / "include/libcamera",
                build / "include/libcamera/ipa", build / "include/libcamera/internal",
                source / "src", source / "src/libcamera", isp]
    for name in ("ramp", "paper", "video", "sensor"):
        exe = build / ("test-" + name)
        objects = [lib / "software_isp/surface-kernel.o"] if name in ("ramp", "paper") else []
        subprocess.run(["c++", "-std=c++20", "-O2", "-D_GLIBCXX_ASSERTIONS=1",
                        "-D_FILE_OFFSET_BITS=64", "-DLIBCAMERA_BASE_PRIVATE",
                        "-include", "config.h", "-include", "cstring",
                        *("-I" + str(path) for path in includes), HERE / (name + ".cpp"),
                        *objects, lib / "libcamera.so.0.7", lib / "base/libcamera-base.so.0.7",
                        "-o", exe], cwd=build, check=True)
        for args in ([["front"], ["hd"], ["rear"], ["full"]] if name == "sensor" else [[]]):
            out = subprocess.check_output([exe, *args], env=env, text=True, timeout=60)
            if name == "video":
                groups = {}
                for line in out.splitlines():
                    _, fmt, flip, fp, *_ = line.split()
                    order = fmt in ("XRGB8888", "ARGB8888", "RGB888")
                    groups.setdefault((order, flip), []).append(fp)
                if len(groups) != 8 or any(len(set(g)) != 1 or len(g) != 3 for g in groups.values()):
                    raise RuntimeError("Pixel output differs across equivalent video formats.")
            print("PASS", name, *args, flush=True)


if __name__ == "__main__":
    run_tests(*(Path(p).resolve() for p in sys.argv[1:]))
