#pragma once
// Everything that reads hardware lives behind this header. The UI only ever sees
// a Snapshot, so changing the look can never break a sensor call.
#include <windows.h>

const int kHistoryLen = 60;
const int kNoReading = -1; // shown as "--"

enum class Power { NoBattery, OnBattery, Charging, PluggedIn, SmartCharged };

struct Snapshot {
    int cpuUsage = 0;
    int cpuTemp = kNoReading;
    int cpuFan = kNoReading;

    int gpuUsage = 0;
    int gpuTemp = kNoReading;
    int gpuFan = kNoReading;
    bool gpuIsIntegrated = false; // true while the NVIDIA GPU is asleep or absent

    int ramUsage = 0;
    double ramUsedGB = 0.0;
    double ramTotalGB = 0.0;

    double netDownMbps = 0.0;
    double netUpMbps = 0.0;
    wchar_t wifiName[64] = L"";

    int batteryPercent = kNoReading;
    Power power = Power::NoBattery;

    wchar_t cpuName[64] = L"";
    wchar_t gpuName[64] = L"";

    float cpuHistory[kHistoryLen] = {};
    float gpuHistory[kHistoryLen] = {};
};

// Starts the background threads. `message` is posted to `hwnd` after each update.
void StartSensors(HWND hwnd, UINT message);
void SetSensorWindow(HWND hwnd);
Snapshot GetSnapshot();

// Stops all polling while the display is off.
void SetSensorsPaused(bool paused);
// Drops and reopens the Lenovo WMI connection, for example after sleep.
void ReconnectSensors();
void StopSensors();
