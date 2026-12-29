#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a user-local libcamera for the Surface Pro 8. No root privileges required."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

sys.dont_write_bytecode = True
import camera_mode as mode

HERE = Path(__file__).resolve().parent
UPSTREAM = "https://gitlab.freedesktop.org/camera/libcamera.git"
REVISION = "191e202178f02430b5942397c70d215cdd2056fa"
VERSION = "1.0.0"
RECEIPT = mode.ROOT / "manifest.json"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check(build=True):
    mode.check_platform()
    programs = ["systemctl", "pw-dump", "ldd"]
    if build:
        programs += ["git", "meson", "ninja", "c++", "clang++", "pkg-config", "openssl"]
    missing = [cmd for cmd in programs if not shutil.which(cmd)]
    if missing:
        raise RuntimeError("Missing commands: " + ", ".join(missing))
    sp.run(["/usr/bin/python3", "-I", "-B", "-c",
            "import gi; gi.require_version('Gtk','3.0'); from gi.repository import Gtk"], check=True)
    if build:
        sp.run(["pkg-config", "--exists", "--print-errors", "libudev", "yaml-0.1", "gnutls"], check=True)
        sp.run(["python3", "-c", "import jinja2, ply, yaml"], check=True)
        if not Path("/usr/lib/libyuv.so").is_file():
            raise RuntimeError("The libyuv development library is missing.")
    print("Surface Pro 8 and camera package checks passed.", flush=True)


def check_destination():
    for path in (mode.ROOT, mode.LAUNCHER, mode.CONF, mode.LEGACY):
        if path.exists() or path.is_symlink():
            raise RuntimeError(f"Existing installation or override found at {path}. No files replaced.")


def build_project(folder, source, jobs):
    # Work in a fresh checkout. Never patch the supplied source repository.
    tree, build = folder / "source", folder / "build"
    url = source.resolve(strict=True).as_uri() if source else UPSTREAM
    sp.run(["git", "init", "--quiet", tree], check=True)
    tag = "refs/tags/v0.7.2"
    sp.run(["git", "-C", tree, "fetch", "--depth=1", "--no-tags", url, f"{tag}:{tag}"], check=True)
    if mode.output("git", "-C", tree, "rev-parse", tag + "^{commit}") != REVISION:
        raise RuntimeError("The v0.7.2 commit does not match the reviewed revision.")
    sp.run(["git", "-C", tree, "checkout", "--detach", REVISION], check=True)
    sp.run(["git", "-C", tree, "apply", "--whitespace=error",
            HERE / "patches/libcamera-0.7.2.patch"], check=True)
    for name in ("bayer.inc", "camera.inc", "common.hpp", "fast.inc", "kernel.cpp", "smooth.hpp"):
        shutil.copyfile(HERE / "src" / name, tree / "src/libcamera/software_isp" / name)
    (tree / ".tarball-version").write_text("0.7.2\n")
    sp.run(["meson", "setup", build, tree, "--buildtype=release", "--wrap-mode=nodownload",
            "-Dwerror=false", "-Dauto_features=disabled", "-Dpipelines=simple",
            "-Dipas=simple", "-Dudev=enabled", "-Dqcam=disabled"], check=True)
    sp.run(["ninja", "-C", build, "-j", str(jobs)], check=True)
    sp.run([sys.executable, "-B", HERE / "tests/run.py", tree, build], check=True)
    return tree, build


def install(tree, build):
    check_destination()
    mode.ROOT.parent.mkdir(parents=True, exist_ok=True)
    mode.LAUNCHER.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".sp8-stage-", dir=mode.ROOT.parent) as tmp:
        stage = Path(tmp) / mode.NAME
        receipt = {"version": VERSION, "files": {}}
        for name in mode.FILES:
            if name.startswith("build/"):
                src = build / name.removeprefix("build/")
            elif name == "profiles/simple/uncalibrated.yaml":
                src = tree / "src/ipa/simple/data/uncalibrated.yaml"
            else:
                src = HERE / name
            dest = stage / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dest)
            receipt["files"][name] = digest(dest)
        (stage / mode.PREFS.name).write_text(json.dumps(mode.DEFAULTS, indent=2) + "\n")
        (stage / RECEIPT.name).write_text(json.dumps(receipt, indent=2) + "\n")
        lib = stage / "build/src/libcamera"
        env = dict(os.environ, LD_LIBRARY_PATH=f"{lib}:{lib}/base")
        ipa = stage / "build/src/ipa/simple/ipa_soft_simple.so"
        sp.run([build / "src/apps/ipa-verify/ipa_verify", ipa], env=env, check=True)
        for obj in [ipa, "/usr/lib/spa-0.2/libcamera/libspa-libcamera.so"]:
            report = sp.check_output(["ldd", "-r", obj], text=True, env=env, stderr=sp.STDOUT)
            if ("not found" in report or "undefined symbol" in report
                    or f"libcamera.so.0.7 => {lib}/libcamera.so.0.7 " not in report):
                raise RuntimeError(f"Link check failed for {obj}\n{report}")
        check_destination()
        stage.rename(mode.ROOT)
        try:
            with mode.LAUNCHER.open("x") as desktop:
                desktop.write(mode.DESKTOP)
        except BaseException:
            mode.ROOT.rename(stage)
            raise
    print("Installed. Open Surface Camera Mode and select Normal or Eco when ready.")


def uninstall(next_login):
    if mode.ROOT.is_symlink() or RECEIPT.is_symlink() or not RECEIPT.is_file():
        raise RuntimeError("No matching installation manifest.")
    receipt = json.loads(RECEIPT.read_text())
    if receipt["version"] != VERSION or set(receipt["files"]) != set(mode.FILES):
        raise RuntimeError("Unexpected installation manifest.")
    for name in mode.FILES:
        path = mode.ROOT / name
        if path.is_symlink() or path.resolve() != mode.ROOT.resolve() / name or (
                path.exists() and digest(path) != receipt["files"][name]):
            raise RuntimeError(f"Preserving modified file: {path}")
    if mode.LAUNCHER.is_symlink() or (mode.LAUNCHER.exists() and mode.LAUNCHER.read_text() != mode.DESKTOP):
        raise RuntimeError("Preserving modified launcher.")
    mode.apply("original", next_login=next_login)
    mode.LAUNCHER.unlink(missing_ok=True)
    for path in [mode.ROOT / name for name in mode.FILES] + [RECEIPT, mode.PREFS]:
        path.unlink(missing_ok=True)
    directories = {mode.ROOT / parent for name in mode.FILES for parent in Path(name).parents}
    for path in sorted(directories, key=lambda p: len(p.parts), reverse=True):
        if path.is_dir() and not any(path.iterdir()):
            path.rmdir()
    print("Removed. Log out and back in." if next_login else "Removed.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["check", "test", "install", "uninstall"])
    parser.add_argument("--source", type=Path, help="Local libcamera Git checkout with the v0.7.2 tag.")
    parser.add_argument("-j", "--jobs", type=int, default=3, help="Concurrent build jobs (default 3).")
    parser.add_argument("--next-login", action="store_true", help="Uninstall without restarting WirePlumber.")
    args = parser.parse_args()
    if os.geteuid() == 0:
        parser.error("Use your normal desktop account without sudo.")
    if args.action == "uninstall":
        uninstall(args.next_login)
        return
    if args.jobs < 1:
        parser.error("Use one or more build jobs.")
    check()
    if args.action == "check":
        return
    if args.action == "install":
        check_destination()
    with tempfile.TemporaryDirectory(prefix="sp8-build-") as tmp:
        tree, build = build_project(Path(tmp), args.source, args.jobs)
        if args.action == "install":
            install(tree, build)


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, ValueError, RuntimeError, sp.SubprocessError) as error:
        sys.exit(str(error))
