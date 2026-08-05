# Lenovo Legion 5 15AHP10 Resource Monitor

A lightweight Win32 & Direct2D desktop resource monitor specifically built for the **Lenovo Legion 5 15AHP10** laptop.

> **Note**: The thermal and fan telemetry in this application relies specifically on the Lenovo Legion 5 15AHP10 WMI hardware schema (`LENOVO_OTHER_METHOD` and `LENOVO_FAN_METHOD`). It will **not** work on other laptop models or manufacturers without modifying the sensor IDs and WMI method definitions in `src/main.cpp`.

## Features

- **Direct2D Rendering**: Hardware-accelerated UI built with Direct2D and DirectWrite for smooth rendering and low system resource overhead.
- **Compact & Expanded Layouts**: Toggle between a minimal header bar and a detailed performance view with animated transitions.
- **Dynamic Temperature Severity**: CPU and GPU temperature text match their respective graph stroke colors (Blue for CPU, Purple for GPU) and turn **Red** when reaching 80°C or higher.
- **Hardware Metrics**:
  - **CPU**: Usage percentage, historical sparkline graph, core temperature, and fan RPM via Lenovo WMI.
  - **GPU**: Multi-GPU support (Dedicated NVIDIA GPU via NVML / ADL, and Integrated AMD Radeon 780M GPU via Lenovo WMI), VRAM utilization, temperature, and fan speeds.
  - **Memory**: RAM usage percentage, consumed vs. total capacity, and progress bar.
  - **Network**: Real-time upload and download throughput.
  - **Battery**: Charge percentage, power state, and smart charging status.
- **Lenovo WMI Integration**: Directly queries `LENOVO_OTHER_METHOD` and `LENOVO_FAN_METHOD` for hardware fan speeds and thermal sensors.

## Controls

- **Move**: Click and drag the handle bar at the top of the widget.
- **Resize**: Click the toggle button in the top right corner.
- **Exit**: Click the close button (`✕`) in the top right corner.

## Assets & Directory Structure

`widget.exe` requires the `assets/` directory (containing the PNG icons) to be present in its working directory. Ensure the following structure exists:

```text
.
├── assets/
│   ├── cpu.png
│   ├── gpu.png
│   ├── ram.png
│   ├── network.png
│   ├── battery-*.png
│   ├── cloud-*.png
│   └── expand.png
├── src/
│   ├── main.cpp
│   ├── widget.manifest
│   └── widget.rc
├── compile.bat
├── Install_AutoStart.bat
└── widget.exe
```

## Requirements & Building from Source

### Prerequisites

- Windows 10 or 11
- Administrator privileges (required to query Lenovo ACPI/WMI sensors and NVML/ADL APIs)
- MinGW-w64 GCC (MSYS2 `ucrt64` recommended)

### Compilation

Run the included build script:

```cmd
compile.bat
```

The script compiles `src/main.cpp` using GCC along with the Windows manifest and resource file, linking against `d2d1`, `dwrite`, `windowscodecs`, `ole32`, `oleaut32`, `wbemuuid`, `pdh`, `dxgi`, and `wlanapi`.

## Startup Installation

To launch the monitor automatically on Windows startup with Administrator privileges:

1. Right-click `Install_AutoStart.bat` and choose **Run as Administrator**.
2. This creates a Task Scheduler task set to launch `widget.exe` on user login with highest privileges (`-RunLevel Highest`) and the correct working directory.

## License

MIT License