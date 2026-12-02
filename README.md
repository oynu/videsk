# Videsk

A minimalist, ultra-lightweight native Windows application for setting any video (`MP4`, `MKV`, `WebM`) as an animated desktop wallpaper behind your desktop icons.

Built in pure **C++20** using **Win32**, **Media Foundation (DXVA)**, **Direct3D 11**, **DirectComposition**, and **Direct2D 1.3 / DirectWrite** with **zero non-system DLL dependencies**.

---

## Key Features

- **Extreme Efficiency:**
  - Strict two-process split: the lightweight background wallpaper engine (`Videsk.exe --engine`) runs independently in the system tray, while the Liquid Glass UI runs on demand and exits cleanly when closed.
  - Zero-copy hardware video decoding via `IMFMediaEngine` + `IMFDXGIDeviceManager` onto per-monitor DirectComposition swapchains.
  - Defaults to the integrated low-power GPU (`DXGI_GPU_PREFERENCE_MINIMUM_POWER`) on hybrid laptops, leaving dedicated GPUs idle for games.
  - Event-driven frame presentation using `OnVideoStreamTick` + high-resolution waitable timers — sleeps with ~0% CPU when paused or idle.
  - Audio is muted by default to avoid audio decoding and WASAPI mixer overhead (toggleable in Settings).
- **Intelligent Playback Management:**
  - Automatically pauses when a fullscreen application or game is active, when the display turns off, on sleep/session lock, or after a configurable inactivity timeout.
  - Resumes automatically when returning to the desktop.
  - Configurable battery behavior (`Optimize` 30 FPS cap on DC + pause on OS Energy Saver, `Pause`, or `Normal`).
- **Display & Quality:**
  - Native monitor pixel resolution & refresh rate support (Per-Monitor DPI v2 aware).
  - Aspect-ratio-preserving scaling modes: **Fill**, **Fit**, and **Stretch**.
  - Supports **Windows 11 24H2/25H2** `Progman` child Z-order layering as well as legacy `WorkerW` desktop hierarchies, plus multi-monitor selection.
- **Minimalist Liquid Glass UI:**
  - Monochrome black/white/neutral-grey Windows 11 Acrylic (`DWMSBT_TRANSIENTWINDOW`) interface with live hardware-decoded video preview, drag-and-drop support, and clean settings (`Playback`, `Performance`, `Display`, `General`).
- **Self-Contained Distribution:**
  - Single ~668 KB executable (`Videsk.exe`) plus a native Windows installer/uninstaller (`VideskSetup.exe`) with Start Menu shortcut, Apps & Features entry, and optional Start with Windows.

---

## Measured Performance

Measured on **Windows 11 Pro (Build 26200)**, **1920×1200 @ 165Hz**, **Intel Arc 140T iGPU + NVIDIA GeForce RTX 5060 Laptop GPU** (see [dist/PERFORMANCE_REPORT.md](dist/PERFORMANCE_REPORT.md)):

| Workload | Avg CPU | Working Set | Local VRAM | Active GPU | HW Decode |
|---|---:|---:|---:|---|---|
| 1080p 60fps MP4 (Playing) | 0.05% | 79.42 MB | 97.48 MB | Intel Arc 140T GPU | Yes |
| 4K 30fps MP4 (Playing) | 0.02% | 127.88 MB | 266.44 MB | Intel Arc 140T GPU | Yes |
| Paused (Display Off) | 0.00% | 1.44 MB | 137.90 MB | Intel Arc 140T GPU | — |
| Paused (Manual) | 0.02% | 0.91 MB | 266.44 MB | Intel Arc 140T GPU | — |

---

## Building from Source

Requires a Windows C++20 toolchain (tested with **MinGW-w64 UCRT GCC 14.2**, **CMake**, **Ninja**, and **`windres`**):

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_RC_COMPILER=windres
cmake --build build -j
```

Outputs are generated in `dist/`:
- `dist/Videsk.exe` — main application + `--engine` background daemon
- `dist/VideskSetup.exe` — self-contained native Windows installer & uninstaller
- `build/videsk_tests.exe` — automated unit & Media Foundation hardware-decode test suite

---

## CLI Usage

```text
Videsk.exe                  Launch the Liquid Glass UI
Videsk.exe --engine         Start the background wallpaper daemon
Videsk.exe --apply <path>   Apply a video wallpaper via IPC
Videsk.exe --pause          Pause playback
Videsk.exe --resume         Resume playback
Videsk.exe --stop           Stop wallpaper and restore static desktop
Videsk.exe --status         Print live engine telemetry as JSON
Videsk.exe --quit           Shut down the background engine
```
