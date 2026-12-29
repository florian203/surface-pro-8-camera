#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Select a Surface Pro 8 camera profile for the user's WirePlumber session."""

import argparse
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

NAME = "surface-pro-8-camera"
HOME = Path.home()
ROOT = HOME / ".local/share" / NAME
LAUNCHER = ROOT.parent / "applications" / (NAME + ".desktop")
PREFS = ROOT / "preferences.json"
CONF = HOME / ".config/systemd/user/wireplumber.service.d" / ("90-" + NAME + ".conf")
LEGACY = CONF.with_name("90-surface-webcam.conf")
ENV = Path(os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")) / (NAME + ".env")
SERVICE = "wireplumber.service"
DROPIN = f"""[Service]
ExecStartPre=-/usr/bin/python3 -I -B "%h/.local/share/{NAME}/camera_mode.py" prepare
EnvironmentFile=-%t/{NAME}.env
"""
DESKTOP = f"""[Desktop Entry]
Type=Application
Name=Surface Camera Mode
Comment=Choose the PipeWire camera profile and orientation
Icon=camera-web
Exec=/usr/bin/python3 -I -B "{ROOT}/camera_mode.py" gui
Terminal=false
Categories=AudioVideo;Video;
"""
DEFAULTS = {"mode": "normal", "mirror": True, "eco_mirror": True,
            "rear_flip": True, "rear_mirror": True}
REQUIRED = {"libcamera": "0.7.2-4.1", "pipewire-libcamera": "1:1.6.12-1"}
LIB = ROOT / "build/src/libcamera"
IPA = ROOT / "build/src/ipa/simple"
FILES = ("build/src/libcamera/libcamera.so.0.7", "build/src/libcamera/base/libcamera-base.so.0.7",
         "build/src/ipa/simple/ipa_soft_simple.so", "build/src/ipa/simple/ipa_soft_simple.so.sign",
         "build/src/libcamera/proxy/worker/soft_ipa_proxy",
         "profiles/simple/ov5693.yaml", "profiles/simple/ov13858.yaml",
         "profiles/simple/uncalibrated.yaml", "camera_mode.py")


def output(*args):
    return sp.check_output(args, text=True, timeout=20).strip()


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w", dir=path.parent, delete=False) as f:
        f.write(text)
    try:
        os.replace(f.name, path)
    finally:
        Path(f.name).unlink(missing_ok=True)


def check_platform():
    if os.geteuid() == 0:
        raise RuntimeError("Run as your desktop user.")
    if Path("/sys/class/dmi/id/product_name").read_text().strip() != "Surface Pro 8":
        raise RuntimeError("This build targets the Surface Pro 8.")
    flags = set(Path("/proc/cpuinfo").read_text().split())
    missing = {"avx512f", "avx512bw", "avx512dq", "avx512vbmi", "avx512_vbmi2"} - flags
    if missing:
        raise RuntimeError("Missing CPU features: " + ", ".join(sorted(missing)))
    for package, version in REQUIRED.items():
        if output("pacman", "-Q", package) != f"{package} {version}":
            raise RuntimeError(f"Expected {package} {version}. Use Original until compatibility is verified.")
    if any(c not in "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789./_-" for c in str(HOME)):
        raise RuntimeError("This release requires a simple home path without spaces or special characters.")


def owned_config():
    if CONF.is_symlink() or (CONF.exists() and CONF.read_text() != DROPIN):
        raise RuntimeError(f"Refusing to overwrite an unrelated file at {CONF}.")
    return CONF.is_file()


def preferences():
    values = json.loads(PREFS.read_text())
    if (set(values) != set(DEFAULTS) or values["mode"] not in ("normal", "eco")
            or any(type(values[k]) is not bool for k in DEFAULTS if k != "mode")):
        raise RuntimeError(f"Invalid settings in {PREFS}.")
    return values


def preflight():
    check_platform()
    if LEGACY.exists():
        raise RuntimeError("An older Surface webcam override is active. Select Original in that tool first.")
    for name in FILES:
        if not (ROOT / name).is_file():
            raise RuntimeError(f"Missing component: {name}")


def prepare():
    # systemd runs this before every WirePlumber start. On any failure leave
    # the optional environment file absent so the system library takes over.
    ENV.unlink(missing_ok=True)
    if not owned_config():
        return
    preflight()
    prefs = preferences()
    settings = {"LD_LIBRARY_PATH": f"{LIB}:{LIB}/base",
                "LIBCAMERA_IPA_MODULE_PATH": str(IPA),
                "LIBCAMERA_IPA_CONFIG_PATH": str(ROOT / "profiles"),
                "LIBCAMERA_SOFTISP_MODE": "cpu", "SURFACE_FRONT_EXPOSURE": "1"}
    if prefs["mode"] == "eco":
        settings["SURFACE_ECO"] = "1"
        if prefs["eco_mirror"]:
            settings["SURFACE_MIRROR"] = "1"
    elif prefs["mirror"]:
        settings["SURFACE_FRONT_MIRROR"] = "1"
    for key in ("rear_flip", "rear_mirror"):
        if prefs[key]:
            settings["SURFACE_" + key.upper()] = "1"
    write(ENV, "".join(f"{key}={value}\n" for key, value in settings.items()))


def nodes():
    for obj in json.loads(output("pw-dump")):
        if obj["type"] == "PipeWire:Interface:Node":
            info = obj.get("info") or {}
            props = info.get("props") or {}
            yield props.get("node.name", ""), props.get("media.class", ""), info.get("state")


def restart():
    output("systemctl", "--user", "daemon-reload")
    output("systemctl", "--user", "restart", SERVICE)


def apply(mode, updates=None, next_login=False):
    previous = owned_config()
    original = mode == "original"
    if not original:
        preflight()
    if original and not previous:
        ENV.unlink(missing_ok=True)
        return
    if not next_login:
        if any(state == "running" and kind.startswith(("Stream/", "Video/", "Audio/"))
               for _, kind, state in nodes()):
            raise RuntimeError("Stop audio and video streams first, or use --next-login.")
    saved = PREFS.read_text() if PREFS.exists() else None
    try:
        if original:
            CONF.unlink()
            ENV.unlink(missing_ok=True)
        else:
            values = preferences()
            values.update(updates or {})
            values["mode"] = mode
            write(PREFS, json.dumps(values, indent=2) + "\n")
            write(CONF, DROPIN)
        if next_login:
            return
        restart()
        if original:
            return
        for _ in range(30):
            time.sleep(.35)
            names = {name.split(".")[-1] for name, _, _ in nodes() if name.startswith("libcamera_input.")}
            if {"CAMR", "CAMF"} <= names and ENV.is_file():
                pid = output("systemctl", "--user", "show", SERVICE, "-p", "MainPID", "--value")
                if str(LIB / "libcamera.so") in Path(f"/proc/{pid}/maps").read_text():
                    return
        raise RuntimeError("Both cameras and the private library could not be verified.")
    except BaseException:
        if saved is not None:
            write(PREFS, saved)
        if previous:
            write(CONF, DROPIN)
        else:
            CONF.unlink(missing_ok=True)
            ENV.unlink(missing_ok=True)
        if not next_login:
            restart()
        raise


def gui():
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gtk
    dialog = Gtk.Dialog(title="Surface Camera Mode")
    prefs = preferences()
    active = prefs["mode"] if owned_config() else "original"
    box = dialog.get_content_area()
    box.set_border_width(18)
    box.set_spacing(10)
    box.add(Gtk.Label(label=f"Selected mode: {active.title()}\nClose camera apps and stop playback first.\n"
                           "Changing mode restarts WirePlumber and may interrupt sound."))
    checks = {}
    for key, text in (("mirror", "Mirror front camera in Normal"),
                      ("eco_mirror", "Mirror front camera in Eco"),
                      ("rear_flip", "Flip rear camera vertically"),
                      ("rear_mirror", "Mirror rear camera horizontally")):
        button = Gtk.CheckButton(label=text)
        button.set_active(prefs[key])
        checks[key] = button
        box.add(button)
    modes = ("normal", "eco", "original")
    for number, name in enumerate(modes, 1):
        dialog.add_button(name.title(), number)
    dialog.show_all()
    choice = dialog.run()
    if 1 <= choice <= len(modes):
        try:
            apply(modes[choice-1], {k: v.get_active() for k, v in checks.items()})
        except (OSError, RuntimeError, ValueError, sp.SubprocessError) as exc:
            msg = Gtk.MessageDialog(transient_for=dialog, message_type=Gtk.MessageType.ERROR,
                                    buttons=Gtk.ButtonsType.CLOSE, text=str(exc))
            msg.run()
            msg.destroy()
    dialog.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("normal", "eco", "original", "status", "gui", "prepare"))
    parser.add_argument("--next-login", action="store_true", help="Defer the service restart.")
    args = parser.parse_args()
    if args.action == "prepare":
        prepare()
    elif args.action == "gui":
        gui()
    elif args.action == "status":
        print("Configured:", preferences()["mode"] if owned_config() else "original")
        print("Session environment:", "prepared" if ENV.exists() else "absent")
    else:
        apply(args.action, next_login=args.next_login)
        print("Selected", args.action, "for next login." if args.next_login else "for this session.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, sp.SubprocessError) as error:
        sys.exit(str(error))
