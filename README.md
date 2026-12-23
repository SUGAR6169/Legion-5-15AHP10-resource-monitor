# Lenovo Legion 5 15AHP10 Resource Monitor

A lightweight native Win32 desktop resource monitor specifically built for the **Lenovo Legion 5 15AHP10** laptop.

<img src="docs/expanded.png" width="336" alt="Expanded layout: CPU and GPU usage with graphs, temperatures, fan speeds, memory, network and battery">

<img src="docs/compact.png" width="331" alt="Compact layout: one row each for the CPU and GPU, with memory and battery">

<img src="docs/slim.png" width="701" alt="Slim layout: every reading in a single row">

> **Note**: The thermal and fan telemetry in this application relies specifically on the Lenovo Legion 5 15AHP10 WMI hardware schema (`LENOVO_OTHER_METHOD` and `LENOVO_FAN_METHOD`). It will **not** work on other laptop models or manufacturers without modifying the sensor IDs and WMI method definitions in `src/sensors.cpp`.

## Features

- **Three layouts, one button**: Switch between expanded, compact and slim. The button stays at the same point on the screen while the widget changes shape around it. The widget remembers its layout and position.
- **CPU**: Usage, history graph, temperature and fan RPM.
- **GPU**: Usage, history graph, temperature and fan RPM for the NVIDIA GPU. While that GPU is asleep, the widget shows the integrated Radeon 780M instead, labelled "iGPU" in the compact and slim layouts. The Radeon's temperature comes from Windows, not from the CPU's sensor.
- **Memory, network and battery**: Memory use, download and upload speed, and charge.
- **Heat warning**: A temperature of 80°C or higher turns orange, with a warning icon in the expanded and compact layouts.
- **Light on resources**: Sensors are read in the background, the widget redraws only when something visible changes, and it slows down while a full-screen app is running and stops while the display is off. It draws on the CPU with GDI+ and DirectWrite, not with the GPU.

## Controls

- **Move**: Drag the widget from anywhere except its buttons.
- **Change layout**: Click the layout button. It shows the shape of the next layout.
- **Exit**: Click the `✕` in the corner. To cancel, move off it before letting go.
- **More detail**: Hover over the network speeds for the Wi-Fi name, or over the battery for its charging state.

## Directory Structure

`compile.bat` creates `Resource Monitor.exe`, which is not part of this repository. It runs on its own and needs no other files.

```text
.
├── docs/                screenshots
├── src/
│   ├── main.cpp         window, layouts and drawing
│   ├── sensors.cpp      all hardware readings, including Lenovo fan RPM
│   ├── sensors.h        the only link between the two
│   ├── widget.manifest
│   └── widget.rc
├── compile.bat
├── Install_AutoStart.bat
└── LICENSE
```

## Requirements & Building from Source

### Prerequisites

- Windows 10 or 11
- Administrator privileges (required to query Lenovo ACPI/WMI sensors)
- [MSYS2](https://www.msys2.org) in its default folder, `C:\msys64`, with GCC installed: `pacman -S mingw-w64-ucrt-x86_64-gcc`. If yours is elsewhere, change the `PATH` line in `compile.bat`.

### Compilation

Right-click `compile.bat` and choose **Run as administrator**. It builds `Resource Monitor.exe` and starts it. If the widget is already running, it is only replaced if compiling succeeds.

## Startup Installation

To launch the monitor automatically on Windows startup with Administrator privileges, build it first, then:

1. Right-click `Install_AutoStart.bat` and choose **Run as Administrator**.
2. This creates a Task Scheduler task named "Resource Monitor AutoStart", set to launch `Resource Monitor.exe` on user login with highest privileges (`-RunLevel Highest`) that also runs on battery and has no time limit. It also removes the task from older versions, "Windows Widget AutoStart".

## Credits

The fan icon is from [Bootstrap Icons](https://github.com/twbs/icons), MIT License, Copyright (c) The Bootstrap Authors.

## License

[MIT](LICENSE)
