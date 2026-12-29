# Surface Pro 8 Camera Comparison

Compare the same scene using **Original** on the left and **Normal** on the right. Choose the front or rear camera, capture two stills and export the comparison as a labelled PNG.

| Camera | Start command | Capture resolution per image |
| --- | --- | --- |
| Front · OV5693 | `/usr/bin/python3 front_camera.py` | 1920 × 1080 |
| Rear · OV13858 | `/usr/bin/python3 rear_camera.py` | 4216 × 3136 |

## Before you start

This optional tool requires [Surface Pro 8 Camera v1.0.0](https://github.com/florian203/surface-pro-8-camera/releases/tag/v1.0.0) installed for your user account. Follow the [main installation guide](../README.md#install) first. You can leave your desktop camera mode set to Original.

The same [hardware and package requirements](../README.md#supported-configuration) apply, including the Surface Pro 8, the required AVX-512 features, `libcamera 0.7.2-4.1` and `pipewire-libcamera 1:1.6.12-1`. Both cameras must already work. For this tool you also need GTK 3, PyGObject, Pycairo, g++ with C++20 support, pkg-config and the libcamera development headers.

## Run a comparison

Use the `comparison/` folder from the current `main` branch. The original v1.0.0 release archive predates this tool. If you already have the current source, open a terminal in the repository root. Otherwise, [download the main branch](https://github.com/florian203/surface-pro-8-camera/archive/refs/heads/main.zip), extract it and open the extracted project folder.

Run these commands as your desktop user. Both checks use synthetic frames to verify library loading, RGB conversion and PNG export without opening either camera.

```sh
cd comparison
/usr/bin/python3 front_camera.py --check
/usr/bin/python3 rear_camera.py --check
```

Close other camera apps. From this same folder, run one of the start commands in the table above.

Set the Surface on a stable support and choose a stationary subject. Click **Capture comparison** or press **Space**. Keep the lighting and framing steady until both pictures appear. The first capture in each session compiles a small C++ helper in a temporary directory.

**Original** uses system libcamera. **Normal** uses the project's private libcamera with the saved Normal orientation settings. The two captures happen one after the other so that each profile can adjust exposure independently. The tool waits for at least 24 valid frames and 3.5 seconds per side. Motion and changing light can affect the comparison. The front profile can also change the field of view at the same output resolution.

- Use **Mirror original** for the front camera or **Rotate original 180°** for the rear camera if needed. The label records the change.
- Press **H** or **F11** to toggle full screen. **Esc** leaves full screen or closes the window.
- Choose **Save PNG…** to export a 2880-pixel-wide comparison. Both images are scaled equally. **Capture again** replaces the unsaved pair.

The comparison uses libcamera directly. It leaves WirePlumber, your desktop mode and your installed profiles unchanged. Images stay in memory until you save them. The program uploads nothing. Check for faces, reflections and private documents before sharing a PNG.

## Troubleshooting and feedback

If a check fails, verify the installed version and dependencies. If a capture fails, note whether the message says **Original** or **Normal**. Close any other app using the sensor and try again. A successful synthetic check cannot confirm hardware access.

When [reporting an issue](https://github.com/florian203/surface-pro-8-camera/issues), include your Surface model, CPU, distribution, kernel, camera, package versions and the exact error. Review terminal output for personal information before posting it. No photos are required.

The tool runs from the source folder. It needs no separate installation or uninstall step.

## AI use and licensing

OpenAI Codex assisted with the camera software, this comparison tool, testing and documentation. The tool captures images from your camera. It uses no generative AI to create or retouch photos.

The Python files and this README use [GPL-3.0-only](../LICENSE). The C++ helper uses [LGPL-2.1-or-later](../LICENSES/LGPL-2.1-or-later.txt).
