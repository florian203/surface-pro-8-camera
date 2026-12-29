# Surface Pro 8 Camera

Adjust the front and rear cameras on a Microsoft Surface Pro 8 running Linux. Choose **Normal**, **Eco** or **Original** from the desktop and use the cameras in apps such as GNOME Camera through PipeWire.

The rear profile adapts to a bright sheet of paper, a dim room and changes in lighting during video. It reduces blue and yellow casts near the edges and softens visible transitions as the camera moves. The front profile adjusts exposure and supports a mirrored Full HD view.

**Both cameras must already work through libcamera and PipeWire.** This project builds a private copy of libcamera for your WirePlumber session. It leaves the system libraries, kernel and drivers in place. Check the [supported configuration](#supported-configuration) before installing.

**My Comparison between original and my color profile**

<img width="2878" height="1358" alt="Bildschirmfoto vom 2026-12-29 21-37-29" src="https://github.com/user-attachments/assets/cea0f0e8-c653-4d48-a0ce-4c9d67570275" />
<img width="2878" height="1365" alt="Bildschirmfoto vom 2026-12-29 21-35-19" src="https://github.com/user-attachments/assets/321f6ce5-e294-4303-a6f6-a741ffecf66b" />
<img width="2878" height="1335" alt="Bildschirmfoto vom 2026-12-29 21-54-45" src="https://github.com/user-attachments/assets/9cb25561-5c6c-4b62-a0de-06c9983cea17" />
<img width="2878" height="1042" alt="Bildschirmfoto vom 2026-12-29 21-32-14" src="https://github.com/user-attachments/assets/b8339700-0828-4b67-9006-9a7e0de886c8" />
<img width="2878" height="1116" alt="Bildschirmfoto vom 2026-12-29 21-33-56" src="https://github.com/user-attachments/assets/1f9aacc8-07df-45e2-8bb2-5fc6bb205790" />



## Camera modes

| Mode | Front camera · OV5693 | Rear camera · OV13858 |
| --- | --- | --- |
| **Normal** | Uses a 2560 × 1440 crop for compatible 1920 × 1080 streams. Includes automatic exposure and optional mirroring. | Adaptive photo and video profile with highlight protection, edge colour correction and document detection. |
| **Eco** | Limits the sensor to 1296 × 972 to reduce processing work. Mirroring can be set independently. | Same rear profile as Normal. |
| **Original** | Uses your existing system camera setup. | Uses your existing system camera setup. |

You can flip the rear image vertically and horizontally. Both flips are enabled by default to rotate the image 180°. The front image is mirrored by default. Some apps also mirror their preview, so check the saved image before changing these options.

For bright pages with text, the rear profile preserves contrast while reducing the blue tint on the paper. In low light, it favours shadow detail. The tuning uses 90% edge correction, 80% highlight protection and 85% paper colour correction. These are internal strengths. Their effect depends on the scene. The detector uses image statistics and performs no text recognition.

## Compare Original and Normal

The optional [camera comparison tool](comparison/) takes two photos of the same scene and displays them side by side. **Original** on the left uses system libcamera. **Normal** on the right uses the installed profile. You can save the result as a labelled PNG without changing your desktop camera mode.

After installing v1.0.0, run either command from the root of the current `main` branch. The comparison tool was added after the v1.0.0 release.

```sh
/usr/bin/python3 comparison/front_camera.py
/usr/bin/python3 comparison/rear_camera.py
```

Keep the scene still while each mode adjusts its exposure. See the [comparison guide](comparison/README.md) for dependencies, checks and keyboard shortcuts.

## Supported configuration

The profiles were developed on this setup. Version 1.0.0 checks the Surface model, CPU features and **both exact package versions** below. Other hardware and software combinations have not been verified.

| Component | Reference setup |
| --- | --- |
| Device | Microsoft Surface Pro 8, Intel Core i5-1135G7 (Tiger Lake with AVX-512) |
| OS and desktop | CachyOS Linux, GNOME Shell 51.2 on Wayland |
| Camera app | GNOME Camera (Snapshot) 51.0 |
| Kernel and front driver | linux-surface `7.3.10-arch1-1-surface`, additional OV5693 DKMS module `1.1.6fe8974` |
| Required pacman packages | `libcamera 0.7.2-4.1` and `pipewire-libcamera 1:1.6.12-1` |
| Media session | PipeWire 1.6.12, WirePlumber 0.5.21, systemd user services |
| Build tools used | GCC 16.2.1, Clang 23.1.7, Meson 1.12.1, Python 3.14 |

First try both cameras in GNOME Camera with your normal system configuration. Check that the following commands show the expected packages and two `libcamera_input` nodes ending in `CAMF` and `CAMR`.

```sh
pacman -Q libcamera pipewire-libcamera
pw-dump | grep -E '"node.name".*libcamera_input.*(CAMF|CAMR)'
```

If a camera is missing, see the [linux-surface hardware notes](https://github.com/linux-surface/linux-surface/wiki/Surface-Pro-8#notes) and the [Surface Pro 8 camera driver project](https://github.com/fildunsky/linux-surface-pro8-cameras). This package includes no kernel modules, device firmware or V4L2 rules. Apps that open a V4L2 device or libcamera directly can bypass the profile.

## Install

1. Download `surface-pro-8-camera-v1.0.0.zip` from [Releases](https://github.com/florian203/surface-pro-8-camera/releases) and extract it. Open a terminal in the folder containing `install.py`. Keep this folder for removal.
2. Check your build dependencies. You need Git, a C++20 compiler, Clang, Ninja, Meson, pkg-config, libyuv, libudev, libyaml, GnuTLS and OpenSSL. Python needs Jinja2, PLY and PyYAML. The system Python at `/usr/bin/python3` needs PyGObject and GTK 3.
3. Run the checks and build as your regular desktop user, without `sudo`.

```sh
python3 install.py check
python3 install.py install
```

If you need the Python build tools, the following commands set them up in a virtual environment. Run them in the project folder before the checks. The GTK selector still uses the system Python.

```sh
python3 -m venv .venv
. .venv/bin/activate
python3 -m pip install meson==1.12.1 Jinja2==3.1.6 ply==3.11 PyYAML==6.0.4
```

The installer downloads [libcamera v0.7.2](https://gitlab.freedesktop.org/camera/libcamera/-/tree/v0.7.2), verifies commit `191e202178f02430b5942397c70d215cdd2056fa` and patches a temporary checkout. It builds the simple pipeline, runs synthetic image tests, checks the camera module signature and verifies that the PipeWire plugin links against the private library. Allow several minutes. Use `-j 1` to limit compilation to one job.

An existing installation or conflicting Surface webcam override stops the installer. To use a local Git repository containing the upstream tag, add `--source /path/to/libcamera` to `install` or `test`. The supplied repository stays unchanged.

## Select a profile

Installation leaves **Original** selected. Close camera apps and stop playback or recording. Open **Surface Camera Mode** from the app grid, check the orientation settings and select **Normal** or **Eco**. The settings persist across logins.

**Changing the mode immediately restarts WirePlumber and may interrupt audio.** The selector refuses an immediate switch when it detects active streams. If it cannot confirm both camera nodes and the private library after activation, it attempts to restore the previous selection.

To defer the change, run the following command in the extracted folder, then log out of the desktop and log back in.

```sh
python3 camera_mode.py normal --next-login
```

The command also accepts `eco` and `original`. Omit `--next-login` to apply the change immediately. Use `python3 camera_mode.py status` to see the configured mode and whether the session environment has been prepared. A deferred selection can differ from the running session until WirePlumber restarts.

### Check the result

- Open GNOME Camera and switch between the two cameras. Check the orientation of a saved photo.
- Point the rear camera at printed text in bright and dim light. Move the page towards an edge while recording a short video.
- Compare with **Original** under the same lighting. Resolution and frame rate depend on the app, exposure and CPU load. Even with correction, very dark scenes can show noise or a residual tint.

## Restore or uninstall

To keep the selector and return to the system profile, select **Original** or run `python3 camera_mode.py original --next-login` and log back in.

To remove the release, close camera and audio apps, run the following command from the matching project folder, then log out and back in.

```sh
python3 install.py uninstall --next-login
```

This removes the installed profile, saved preferences, launcher and WirePlumber override. The uninstaller checks the manifest and stops if a managed program, profile, launcher or override was edited. Back up your changes and restore the matching release files first. The downloaded source folder and optional Python environment remain yours to remove.

### Updates and troubleshooting

After a package version change, the next WirePlumber start skips the private environment if the compatibility checks fail. Your selection remains saved. Use **Original** until the new versions have been verified. Avoid downgrading individual packages to satisfy these checks.

To inspect a failed start, run `journalctl --user -u wireplumber.service -b -n 40`. For [bug reports](https://github.com/florian203/surface-pro-8-camera/issues), include your device, CPU, package versions, selected mode and which camera is affected. Remove personal data from logs and omit private photos or recordings.

### Files and tests

| Location | Purpose |
| --- | --- |
| `~/.local/share/surface-pro-8-camera/` | Private libraries, profiles, preferences, manifest and mode selector |
| `~/.local/share/applications/surface-pro-8-camera.desktop` | Desktop launcher |
| `~/.config/systemd/user/wireplumber.service.d/90-surface-pro-8-camera.conf` | User override for Normal and Eco |
| `$XDG_RUNTIME_DIR/surface-pro-8-camera.env` | Temporary environment for WirePlumber |

Run `python3 install.py test` to build and test without installing. The tests use generated frames, including 1920 × 1080 video and 4216 × 3136 rear output. They check colour transitions, paper detection, pixel formats and orientation. Run `python3 tests/modes.py` separately to test the selector with a simulated session. These checks do not open the cameras or restart services.

## Credits and licensing

- The Python installer, selector, comparison scripts, Python tests and READMEs use the [GNU GPL v3.0 only](LICENSE).
- The C++ code, C++ tests and C++ changes to [libcamera](https://libcamera.org/) use the [GNU LGPL v2.1 or later](LICENSES/LGPL-2.1-or-later.txt). The Meson changes follow the upstream [CC0 dedication](LICENSES/CC0-1.0.txt). The build uses libcamera's `colours.cpp` by Ideas on Board Oy under [BSD-2-Clause](LICENSES/BSD-2-Clause.txt).
- The two sensor tuning files and associated calibration values in `src/camera.inc` come from [fildunsky/linux-surface-pro8-cameras](https://github.com/fildunsky/linux-surface-pro8-cameras/tree/master/tuning). The [upstream MIT notice](LICENSES/surface-tuning.txt) is included. Thanks to the camera and linux-surface contributors.

## Disclaimer

OpenAI Codex assisted with the camera software, comparison tool, testing and documentation. The profiles were tried on one Surface Pro 8. The packaged installer and image processing were tested in an isolated environment with synthetic frames. This independent project is provided without warranty. Review the changes before use.
