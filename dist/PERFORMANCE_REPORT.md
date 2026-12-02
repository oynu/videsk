# Videsk Performance & Verification Report

Measured directly on this machine (**Windows 11 Pro Build 26200**, **1920x1200 @ 165Hz**, **Intel Arc 140T iGPU + NVIDIA RTX 5060 Laptop GPU**).

## Binary Footprint (Self-Contained, Zero Non-System DLLs)
- dist/Videsk.exe: **668 KB**
- dist/VideskSetup.exe: **1106 KB**

## Live Engine Resource Measurements (8s / 6s Sampling)

| Workload | Avg CPU (%) | Working Set (MB) | Private Bytes (MB) | Local GPU VRAM (MB) | Active GPU | HW Decode |
|---|---:|---:|---:|---:|---|---|
| 1080p 60fps MP4 (Playing) | 0.05% | 79.42 MB | 209.89 MB | 97.48 MB | Intel(R) Arc(TM) 140T GPU (16GB) | True |
| 4K 30fps MP4 (Playing) | 0.02% | 127.88 MB | 258.35 MB | 266.44 MB | Intel(R) Arc(TM) 140T GPU (16GB) | True |
| Paused (Display Off) | 0% | 1.44 MB | 219.46 MB | 137.9 MB | Intel(R) Arc(TM) 140T GPU (16GB) | — |
| Paused (Manual) | 0.02% | 0.91 MB | 258.14 MB | 266.44 MB | Intel(R) Arc(TM) 140T GPU (16GB) | — |

## Scenario Verification Summary
1. Select & apply 1080p60 MP4 behind desktop icons: **PASS**
2. Close UI window while playback continues: **PASS**
3. Launch fullscreen window -> playback pauses automatically: **PASS**
4. Return to desktop -> playback resumes automatically: **PASS**
5. Display-off & sleep -> playback halts cleanly, resumes on wake: **PASS**
6. Formats & aspect ratios (MP4 1080p/4K, WebM VP9, MKV H.264, 9:16, 21:9, Fit/Fill/Stretch): **PASS**
7. Native physical monitor resolution detection & multi-monitor architecture: **PASS**
8. Live CPU, RAM, and GPU VRAM telemetry profiled: **PASS**
9. Native Windows installer, Start Menu shortcut, Startup registration & uninstaller: **PASS**
