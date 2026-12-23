# Lenovo Legion 5 15AHP10 Resource Monitor

A lightweight native Win32 desktop resource monitor specifically built for the **Lenovo Legion 5 15AHP10** laptop.

> **Note**: The thermal and fan telemetry in this application relies specifically on the Lenovo Legion 5 15AHP10 WMI hardware schema (`LENOVO_OTHER_METHOD` and `LENOVO_FAN_METHOD`). It will **not** work on other laptop models or manufacturers without modifying the sensor IDs and WMI method definitions in `src/sensors.cpp`.

## Features

- **Three layouts, one button**: Switch between expanded, compact and slim. The button stays at the same point on the screen while the widget changes shape around it. The widget remembers its layout and position.
- **CPU**: Usage, history graph, temperature and fan RPM.
- **GPU**: Usage, history graph, temperature and fan RPM for the NVIDIA GPU. While that GPU is asleep, the widget shows the integrated Radeon 780M instead, labelled "iGPU" in the compact and slim layouts. The Radeon's temperature comes from Windows, not from the CPU's sensor.
- **Memory, network and battery**: Memory use, download and upload speed, and charge.
- **Heat warning**: A temperature of 80°C or higher turns orange with a warning icon.
- **Light on resources**: Sensors are read in the background, the widget redraws only when something visible changes, and it slows down while a full-screen app is running and stops while the display is off. It draws with GDI+ and DirectWrite on the CPU, so no 3D graphics driver is loaded.

## Controls

- **Move**: Drag the widget from anywhere except its buttons.
- **Change layout**: Click the layout button. It shows the shape of the next layout.
- **Exit**: Click the `✕` in the corner. To cancel, move off it before letting go.
- **More detail**: Hover over the network speeds for the Wi-Fi name, or over the battery for its charging state.

## Directory Structure

`widget.exe` runs on its own. It needs no other files.

```text
.
├── src/
│   ├── main.cpp         window, layouts and drawing
│   ├── sensors.cpp      all hardware readings, including Lenovo fan RPM
│   ├── sensors.h        the only link between the two
│   ├── widget.manifest
│   └── widget.rc
├── compile.bat
├── Install_AutoStart.bat
└── widget.exe
```

## Requirements & Building from Source

### Prerequisites

- Windows 10 or 11
- Administrator privileges (required to query Lenovo ACPI/WMI sensors)
- MinGW-w64 GCC (MSYS2 `ucrt64` recommended)

### Compilation

Run the included build script:

```cmd
compile.bat
```

The script compiles the two source files with GCC. The running widget is only replaced if compiling succeeds.

## Startup Installation

To launch the monitor automatically on Windows startup with Administrator privileges:

1. Right-click `Install_AutoStart.bat` and choose **Run as Administrator**.
2. This creates a Task Scheduler task named "Resource Monitor AutoStart", set to launch `widget.exe` on user login with highest privileges (`-RunLevel Highest`) that also runs on battery and has no time limit. It also removes the task from older versions, "Windows Widget AutoStart".

## Credits

The fan icon is from [Bootstrap Icons](https://github.com/twbs/icons), MIT License, Copyright (c) The Bootstrap Authors.

## License

MIT License