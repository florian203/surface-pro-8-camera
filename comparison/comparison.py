# SPDX-License-Identifier: GPL-3.0-only
"""Compare two independent libcamera sessions without changing the desktop mode."""
import argparse
import functools
import hashlib
import io
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import threading
import time

# Keep translated GTK controls in English for screenshots, in this process only.
os.environ["LANGUAGE"] = "en"
try:
    import cairo
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    gi.require_foreign("cairo")
    from gi.repository import Gdk, GdkPixbuf, GLib, Gtk
except (ImportError, ValueError) as exc:
    sys.exit(f"Install GTK 3, PyGObject and Pycairo for /usr/bin/python3. {exc}")

ROOT = Path.home() / ".local/share"
HERE = Path(__file__).resolve()

CAMERAS = {
    "CAMF": ("Front camera", "ov5693", 1920, 1080, r"\_SB_.PC00.I2C2.CAMF"),
    "CAMR": ("Rear camera", "ov13858", 4216, 3136, r"\_SB_.PC00.I2C3.CAMR"),
}
DIGEST = {
    "ov5693": "4be1481c5869b484d327e0ca727e0a243ac8d2f63cd2eac242d57a111112bb40",
    "ov13858": "49e76d1ff758ef4a6235091c888ceb6983f8ad86dac82f4ac7d0aaeec8c22f31",
}


def environment(cam, final):
    # Avoid inheriting an override even when launched from the developer's shell.
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("SURFACE_", "LIBCAMERA_", "OV5693_"))
           and k not in ("LD_LIBRARY_PATH", "LD_PRELOAD")}
    env["LIBCAMERA_LOG_LEVELS"] = "*:INFO"
    env["LIBCAMERA_LOG_NO_COLOR"] = "1"
    env["LC_ALL"] = "C"
    if not final:
        return env
    root = ROOT / "surface-pro-8-camera"
    receipt = None
    if root.exists():
        manifest = root / "manifest.json"
        receipt = json.loads(manifest.read_text()) if manifest.is_file() else {}
        if (not isinstance(receipt, dict) or receipt.get("version") != "1.0.0"
                or not isinstance(receipt.get("files"), dict)):
            raise RuntimeError("This comparison tool requires Surface Pro 8 Camera v1.0.0. See README.md.")
        conf = root / "preferences.json"
        prefs = json.loads(conf.read_text())
        if not isinstance(prefs, dict) or any(type(prefs.get(k)) is not bool
                                             for k in ("mirror", "rear_mirror", "rear_flip")):
            raise RuntimeError("Invalid orientation settings in preferences.json.")
        for key in ("mirror", "rear_mirror", "rear_flip"):
            if prefs[key]:
                env["SURFACE_" + ("FRONT_MIRROR" if key == "mirror" else key.upper())] = "1"
        env["SURFACE_FRONT_EXPOSURE"] = "1"
        src, profiles = root / "build/src", root / "profiles"
    else:
        # Compatibility with the original development build.
        pw = ROOT / "surface-webcam/pw"
        regular = not (pw / "normal-hd-ohne-flip/aktiv").exists()
        src = pw / ("normal-hd-v1" if regular else "normal-hd-ohne-flip") / "build/src"
        profiles = pw.parent / "profil"
        lib = src / "libcamera/libcamera.so.0.7"
        if not lib.is_file() or not lib.resolve().name.endswith("-camr-dokument-v3"):
            raise RuntimeError("Install Surface Pro 8 Camera v1.0.0 for this user first. See README.md.")
        env["OV5693_TEST_20MS"] = "1"
        for flag, key in (("links-rechts", "MIRROR"), ("oben-unten", "FLIP")):
            if (pw / flag).exists():
                env["SURFACE_REAR_" + key] = "1"
    # Match the package guard in the v1.0.0 selector, including after updates.
    for package in ("libcamera 0.7.2-4.1", "pipewire-libcamera 1:1.6.12-1"):
        result = subprocess.run(["pacman", "-Q", package.split()[0]], capture_output=True,
                                text=True, timeout=10)
        if result.returncode or result.stdout.strip() != package:
            raise RuntimeError(f"Surface Pro 8 Camera v1.0.0 requires {package}. "
                               "Check the main project's compatibility notes.")
    sensor = CAMERAS[cam][1]
    tuning = profiles / "simple" / (sensor + ".yaml")
    if hashlib.sha256(tuning.read_bytes()).hexdigest() != DIGEST[sensor]:
        raise RuntimeError("The installed tuning file differs from the v1.0.0 profile.")
    lib, ipa = src / "libcamera", src / "ipa/simple"
    for path in (lib / "libcamera.so.0.7", lib / "base/libcamera-base.so.0.7",
                 ipa / "ipa_soft_simple.so"):
        if not path.is_file():
            raise RuntimeError(f"Incomplete installation. Missing file {path}")
        if receipt is not None:
            expected = receipt["files"].get(str(path.relative_to(root)))
            if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
                raise RuntimeError(f"{path.name} differs from the installed v1.0.0 manifest.")
    env.update(LD_LIBRARY_PATH=f"{lib}:{lib}/base", LIBCAMERA_IPA_MODULE_PATH=str(ipa),
               LIBCAMERA_IPA_CONFIG_PATH=str(profiles), LIBCAMERA_SOFTISP_MODE="cpu")
    return env


@functools.lru_cache(maxsize=1)
def helper():
    # Keep the executable in a private temporary directory for this session.
    temp = tempfile.TemporaryDirectory(prefix="sp8-comparison-")
    program = Path(temp.name) / "capture"
    try:
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "libcamera"], text=True, timeout=10)
        subprocess.run(["g++", "-std=c++20", "-O1", "-pthread", str(HERE.with_name("capture.cpp")),
                        "-o", str(program), *shlex.split(flags)], check=True, timeout=60)
    except (OSError, subprocess.SubprocessError) as exc:
        temp.cleanup()
        raise RuntimeError("Could not build the capture helper. Check capture.cpp, "
                           "g++, pkg-config and the libcamera development files.") from exc
    return program, temp


def read_frame(cam, final, check, cancel):
    env = environment(cam, final)
    _, sensor, w, h, device = CAMERAS[cam]
    folder = Path(env["LD_LIBRARY_PATH"].split(":")[0]) if final else Path("/usr/lib")
    expected = (folder / "libcamera.so.0.7").resolve(strict=True)
    program, _ = helper()
    mode = ("red" if final else "blue") if check else "capture"
    if cancel.is_set():
        raise RuntimeError("Capture cancelled.")
    args = [str(program), device, str(w), str(h), str(expected), mode]
    with subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
        deadline = time.monotonic() + 35
        while True:
            try:
                raw, log = proc.communicate(timeout=.25)
                break
            except subprocess.TimeoutExpired:
                if cancel.is_set() or time.monotonic() > deadline:
                    proc.kill()
                    proc.communicate()
                    raise RuntimeError("Capture cancelled or timed out.")
    log = log.decode(errors="replace")
    if proc.returncode or len(raw) != w*h*3:
        print(log, file=sys.stderr)
        for line in reversed(log.splitlines()):
            if line.startswith("CAPTURE: "):
                raise RuntimeError(line.removeprefix("CAPTURE: "))
        if proc.returncode:
            raise RuntimeError(f"Capture helper exited with status {proc.returncode}. "
                               "See the terminal for details.")
        raise RuntimeError(f"Incomplete frame ({len(raw)} of {w*h*3} bytes).")
    if not check and final:
        path = Path(env["LIBCAMERA_IPA_CONFIG_PATH"]) / "simple" / (sensor + ".yaml")
        if f"Using tuning file {path}" not in log:
            print(log, file=sys.stderr)
            raise RuntimeError("Could not confirm that libcamera loaded the Normal colour profile.")
    return raw


def pixels(cam, raw):
    w, h = CAMERAS[cam][2:4]
    return GdkPixbuf.Pixbuf.new_from_bytes(GLib.Bytes.new(raw), GdkPixbuf.Colorspace.RGB,
                                         False, 8, w, h, 3*w)


def poster(cam, images, align=False):
    """Draw the same export and preview. Both pictures have identical scaling."""
    title, sensor, w, h, _ = CAMERAS[cam]
    side = 1410
    high = round(side*h/w)
    height = high + 222
    surface = cairo.ImageSurface(cairo.FORMAT_RGB24, 2880, height)
    ctx = cairo.Context(surface)
    ctx.set_source_rgb(.075, .09, .105)
    ctx.paint()
    white, muted, mint = (.96,.97,.98), (.72,.77,.80), (.53,.90,.80)

    def label(x, y, text, size, color, right=False, bold=False):
        ctx.select_font_face("Adwaita Sans", cairo.FONT_SLANT_NORMAL,
                             cairo.FONT_WEIGHT_BOLD if bold else cairo.FONT_WEIGHT_NORMAL)
        ctx.set_font_size(size)
        ctx.set_source_rgb(*color)
        ctx.move_to(x - (ctx.text_extents(text).x_advance if right else 0), y)
        ctx.show_text(text)

    label(24, 57, f"Surface Pro 8   /   {title}", 41, white, bold=True)
    label(2856, 56, f"{sensor.upper()}   ·   {w} × {h}", 32, muted, right=True)
    left = "Original  ·  System libcamera"
    if align:
        left += "  (mirrored)" if cam == "CAMF" else "  (rotated 180°)"
    label(24, 126, left, 36, white)
    label(1446, 126, "Surface Pro 8 Camera  ·  Normal", 36, mint)
    for i, image in enumerate(images):
        if i == 0 and align:
            image = (image.flip(True) if cam == "CAMF" else
                     image.rotate_simple(GdkPixbuf.PixbufRotation.UPSIDEDOWN))
        scaled = image.scale_simple(side, high, GdkPixbuf.InterpType.BILINEAR)
        Gdk.cairo_set_source_pixbuf(ctx, scaled, 24 + i*1422, 154)
        ctx.paint()
    label(24, height-23, "Captured sequentially   ·   Same camera and output resolution", 28, muted)
    label(2856, height-23, "AI-assisted software development (OpenAI Codex)", 28, muted, right=True)
    return surface


def check_program(cam):
    # No hardware access. Test both independent loaders and the full output geometry.
    environment(cam, True)
    pair = []
    for side in (False, True):
        raw = read_frame(cam, side, True, threading.Event())
        expected = b"\xff\0\0" if side else b"\0\0\xff"
        if raw[:3] != expected or raw[-3:] != expected:
            raise RuntimeError("Unexpected RGB data.")
        pair.append(pixels(cam, raw))
    for align in (False, True):
        page = poster(cam, pair, align)
        data = io.BytesIO()
        page.write_to_png(data)
        data.seek(0)
        decoded = cairo.ImageSurface.create_from_png(data)
        for x, color in [(300, b"\xff\0\0"), (1600, b"\0\0\xff")]:
            p = 300*decoded.get_stride()+4*x
            if bytes(decoded.get_data()[p:p+3]) != color:
                raise RuntimeError("PNG verification failed.")
    print(CAMERAS[cam][0], "– both libraries, synthetic frames and PNG export passed. No camera was opened.")


class Compare(Gtk.Window):
    def __init__(self, cam):
        self.cam = cam
        super().__init__(title=CAMERAS[cam][0] + " · Original vs Normal")
        Gtk.Settings.get_default().set_property("gtk-application-prefer-dark-theme", True)
        self.set_default_size(1200, 665 if cam == "CAMR" else 560)
        self.cancel = threading.Event()
        self.images = None
        self.page = None
        self.busy = False
        self.connect("destroy", self.close_window)
        self.connect("key-press-event", self.key)
        root = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.add(root)
        self.view = Gtk.DrawingArea()
        self.view.set_size_request(600, 240)
        self.view.connect("draw", self.draw)
        self.bar = Gtk.Box(spacing=12, margin=12)
        root.pack_start(self.bar, False, False, 0)
        self.align = Gtk.CheckButton(label="Mirror original" if cam == "CAMF" else "Rotate original 180°")
        self.align.connect("toggled", self.update)
        self.bar.pack_start(self.align, False, False, 0)
        self.note = Gtk.Label(label="Space to capture  ·  H for full screen  ·  Esc to quit")
        self.note.set_line_wrap(True)
        self.bar.pack_start(self.note, True, True, 0)
        self.export = Gtk.Button(label="Save PNG…")
        self.export.set_sensitive(False)
        self.export.connect("clicked", self.save)
        self.bar.pack_start(self.export, False, False, 0)
        self.start = Gtk.Button(label="Capture comparison")
        self.start.get_style_context().add_class("suggested-action")
        self.start.connect("clicked", self.take)
        self.bar.pack_start(self.start, False, False, 0)
        self.status = Gtk.Label(margin=16)
        self.status.set_line_wrap(True)
        self.status.set_max_width_chars(84)
        self.status.set_justify(Gtk.Justification.CENTER)
        self.status.set_text("Close other camera apps.\n"
                             "Keep your Surface and the subject still for both shots.\n"
                             "Original is captured first, then Normal. You choose whether to save the result.")
        # Draw text in an overlay so errors and progress remain readable at high DPI.
        overlay = Gtk.Overlay()
        overlay.add(self.view)
        overlay.add_overlay(self.status)
        root.pack_start(overlay, True, True, 0)
        root.reorder_child(overlay, 0)
        self.set_name("comparison")
        css = Gtk.CssProvider()
        css.load_from_data(b"#comparison {background: #13171b; color: #e8edef;} "
                           b"#comparison overlay label {color: #e8edef; font-size: 18px;} "
                           b"#comparison checkbutton, #comparison box > label {color: #e8edef;} "
                           b"#comparison button {padding: 8px 14px;} "
                           b"#comparison button.suggested-action {background: #94e5cd; color: #142a24; text-shadow: none;}")
        Gtk.StyleContext.add_provider_for_screen(self.get_screen(), css,
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        self.show_all()
        self.maximize()

    def draw(self, widget, cr):
        cr.set_source_rgb(.075,.09,.105)
        cr.paint()
        if self.page:
            width, height = widget.get_allocated_width(), widget.get_allocated_height()
            w, h = self.page.get_width(), self.page.get_height()
            scale = min(width/w, height/h)
            cr.translate((width-scale*w)/2, (height-scale*h)/2)
            cr.scale(scale, scale)
            cr.set_source_surface(self.page, 0, 0)
            cr.get_source().set_filter(cairo.FILTER_BEST)
            cr.paint()
        return True

    def close_window(self, *_):
        self.cancel.set()
        Gtk.main_quit()

    def key(self, widget, event):
        if event.keyval == Gdk.KEY_Escape:
            if not self.bar.get_visible():
                self.bar.show()
                self.unfullscreen()
            else:
                self.destroy()
        elif event.keyval == Gdk.KEY_space:
            if not self.busy and self.bar.get_visible():
                self.take()
        elif event.keyval in (Gdk.KEY_h, Gdk.KEY_H, Gdk.KEY_F11) and self.page:
            if self.bar.get_visible():
                self.bar.hide()
                self.fullscreen()
            else:
                self.bar.show()
                self.unfullscreen()
        else:
            return False
        return True

    def take(self, *_):
        if self.busy:
            return
        self.busy = True
        self.start.set_sensitive(False)
        self.export.set_sensitive(False)
        self.page = self.images = None
        self.view.queue_draw()
        self.status.show()
        self.status.set_text("1 / 2   ·   Original\nHold still…")
        threading.Thread(target=self.sequence).start()

    def sequence(self):
        phase = "Preparing"
        try:
            environment(self.cam, True)
            if not any(Path("/dev").glob("media[0-9]*")):
                raise RuntimeError("No camera devices found. Run this on your Surface in a local desktop session.")
            GLib.idle_add(self.status.set_text, "Preparing the camera helper…")
            helper()
            pair = []
            for side in (False, True):
                if self.cancel.is_set():
                    return
                phase = "2 / 2   ·   Normal" if side else "1 / 2   ·   Original"
                GLib.idle_add(self.status.set_text, phase + "\nHold still…")
                pair.append(pixels(self.cam, read_frame(self.cam, side, False, self.cancel)))
            GLib.idle_add(self.done, pair, None)
        except Exception as exc:
            GLib.idle_add(self.done, None, phase + "\n" + str(exc))

    def done(self, pair, error):
        self.busy = False
        self.start.set_sensitive(True)
        self.start.set_label("Capture again")
        self.images = pair
        if error:
            self.status.set_text(error)
        else:
            self.status.hide()
            self.update()
            self.export.set_sensitive(True)
        return False

    def update(self, *_):
        if self.images:
            self.page = poster(self.cam, self.images, self.align.get_active())
            self.view.queue_draw()

    def save(self, *_):
        dialog = Gtk.FileChooserDialog(title="Save comparison as PNG", transient_for=self,
                                       action=Gtk.FileChooserAction.SAVE)
        dialog.add_buttons("Cancel", Gtk.ResponseType.CANCEL, "Save", Gtk.ResponseType.OK)
        dialog.set_do_overwrite_confirmation(True)
        dialog.set_current_name(f"surface-pro-8-{CAMERAS[self.cam][1]}-{time.strftime('%Y%m%d-%H%M%S')}.png")
        try:
            if dialog.run() == Gtk.ResponseType.OK:
                dest = Path(dialog.get_filename())
                if dest.suffix.lower() != ".png":
                    self.note.set_text("Please use a filename ending in .png.")
                    return
                self.page.write_to_png(str(dest))
                self.note.set_text("PNG saved  ·  H for full screen  ·  Esc to quit")
        except (OSError, cairo.Error) as err:
            self.note.set_text(str(err))
        finally:
            dialog.destroy()


def main(cam):
    parser = argparse.ArgumentParser(description=CAMERAS[cam][0] + " – Compare Original and Normal")
    parser.add_argument("--check", action="store_true", help="test both libraries and PNG export without opening the camera")
    args = parser.parse_args()
    if os.geteuid() == 0:
        sys.exit("Run this program as your desktop user without sudo.")
    if args.check:
        try:
            check_program(cam)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
            sys.exit(f"Check failed. {exc}")
        return
    if not Gtk.init_check()[0]:
        sys.exit("Start this program in your Surface desktop session.")
    window = Compare(cam)
    Gtk.main()
