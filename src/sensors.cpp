#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include "sensors.h"
#include <cfgmgr32.h>
#include <comdef.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <setupapi.h>
#include <shellapi.h>
#include <wbemidl.h>
#include <wlanapi.h>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Shared state
// ---------------------------------------------------------------------------

static SRWLOCK g_lock = SRWLOCK_INIT;
static Snapshot g_snapshot;           // guarded by g_lock
static ULONGLONG g_lenovoUpdatedAt = 0; // guarded by g_lock

static std::atomic<HWND> g_window{NULL};
static UINT g_message = 0;
static std::atomic<bool> g_reconnect{false};
static std::atomic<bool> g_dedicatedAwake{false};
static HANDLE g_running = NULL;  // manual reset, signalled unless the display is off
static HANDLE g_stopEvent = NULL;
static HANDLE g_threads[2] = {};

static const DWORD kFastInterval = 1000;
static const DWORD kLenovoInterval = 2000;
static const DWORD kSlowInterval = 5000;     // both threads, while a full-screen app runs
static const DWORD kWifiInterval = 30000;
static const DWORD kLenovoStaleAfter = 15000; // then temperatures and fans show "--"

template <class T> static void SafeRelease(T** p) {
    if (*p) {
        (*p)->Release();
        *p = NULL;
    }
}

// ---------------------------------------------------------------------------
// Lenovo WMI: fan RPM and temperatures
//
// These calls were hard to get right. Keep the IDs, the VT_I4 argument type and
// __RELPATH exactly as they are. VT_UI4 and __PATH were tried before, and the fan
// RPM only worked again after both were changed back.
// ---------------------------------------------------------------------------

static IWbemServices* g_pSvc = NULL;
static IWbemLocator* g_pLoc = NULL;

static std::wstring g_lenovoWmiPath;
static IWbemClassObject* g_pLenovoInParamsDef = nullptr;

static std::wstring g_lenovoFanMethodPath;
static IWbemClassObject* g_pLenovoFanInParamsDef_Speed = nullptr;
static IWbemClassObject* g_pLenovoFanInParamsDef_Temp = nullptr;

static bool g_lenovoAnswered = false; // set when any Lenovo call returns a value

static void InitWMI() {
    HRESULT hres = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (LPVOID*)&g_pLoc);
    if (SUCCEEDED(hres) && g_pLoc) {
        BSTR resource = SysAllocString(L"ROOT\\WMI");
        hres = g_pLoc->ConnectServer(resource, NULL, NULL, 0, 0, 0, 0, &g_pSvc);
        if (SUCCEEDED(hres)) {
            CoSetProxyBlanket(g_pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
        }
        SysFreeString(resource);
    }
}

// Finds the single instance of a Lenovo class and returns its __RELPATH.
static bool OpenLenovoClass(const wchar_t* className, std::wstring* path, IWbemClassObject** ppClass) {
    IEnumWbemClassObject* pEnum = nullptr;
    if (FAILED(g_pSvc->CreateInstanceEnum(_bstr_t(className), WBEM_FLAG_SHALLOW, nullptr, &pEnum))) return false;

    IWbemClassObject* pInstance = nullptr;
    ULONG uReturned = 0;
    if (FAILED(pEnum->Next(WBEM_INFINITE, 1, &pInstance, &uReturned)) || uReturned == 0) {
        pEnum->Release();
        return false;
    }

    VARIANT vPath;
    VariantInit(&vPath);
    if (SUCCEEDED(pInstance->Get(L"__RELPATH", 0, &vPath, nullptr, nullptr)) && vPath.vt == VT_BSTR && vPath.bstrVal) {
        *path = vPath.bstrVal;
    }
    VariantClear(&vPath);
    pInstance->Release();
    pEnum->Release();

    return SUCCEEDED(g_pSvc->GetObject(_bstr_t(className), 0, nullptr, ppClass, nullptr)) && *ppClass;
}

static void InitLenovoWMI() {
    IWbemClassObject* pClass = nullptr;
    if (OpenLenovoClass(L"LENOVO_OTHER_METHOD", &g_lenovoWmiPath, &pClass)) {
        pClass->GetMethod(L"GetFeatureValue", 0, &g_pLenovoInParamsDef, nullptr);
        pClass->Release();
    }
}

static void InitLenovoFanMethodWMI() {
    IWbemClassObject* pClass = nullptr;
    if (OpenLenovoClass(L"LENOVO_FAN_METHOD", &g_lenovoFanMethodPath, &pClass)) {
        pClass->GetMethod(L"Fan_GetCurrentFanSpeed", 0, &g_pLenovoFanInParamsDef_Speed, nullptr);
        pClass->GetMethod(L"Fan_GetCurrentSensorTemperature", 0, &g_pLenovoFanInParamsDef_Temp, nullptr);
        pClass->Release();
    }
}

static void CloseWMI() {
    SafeRelease(&g_pLenovoInParamsDef);
    SafeRelease(&g_pLenovoFanInParamsDef_Speed);
    SafeRelease(&g_pLenovoFanInParamsDef_Temp);
    g_lenovoWmiPath.clear();
    g_lenovoFanMethodPath.clear();
    SafeRelease(&g_pSvc);
    SafeRelease(&g_pLoc);
}

// Calls a Lenovo method with one integer argument and returns one integer.
static unsigned long CallLenovo(const std::wstring& path, IWbemClassObject* pInParamsDef, const wchar_t* method,
                                const wchar_t* argName, long arg, const wchar_t* resultName) {
    if (!g_pSvc || path.empty() || !pInParamsDef) return 0;

    IWbemClassObject* pInParams = nullptr;
    if (FAILED(pInParamsDef->SpawnInstance(0, &pInParams)) || !pInParams) return 0;

    VARIANT vArg;
    VariantInit(&vArg);
    vArg.vt = VT_I4;
    vArg.lVal = arg;
    pInParams->Put(argName, 0, &vArg, 0);

    IWbemClassObject* pOutParams = nullptr;
    unsigned long val = 0;
    if (SUCCEEDED(g_pSvc->ExecMethod(_bstr_t(path.c_str()), _bstr_t(method), 0, nullptr, pInParams, &pOutParams, nullptr)) && pOutParams) {
        VARIANT vResult;
        VariantInit(&vResult);
        if (SUCCEEDED(pOutParams->Get(resultName, 0, &vResult, nullptr, nullptr)) && (vResult.vt == VT_I4 || vResult.vt == VT_UI4)) {
            val = vResult.ulVal;
            g_lenovoAnswered = true;
        }
        VariantClear(&vResult);
        pOutParams->Release();
    }
    pInParams->Release();
    return val;
}

static unsigned long GetLenovoFeatureValue(uint32_t id) {
    return CallLenovo(g_lenovoWmiPath, g_pLenovoInParamsDef, L"GetFeatureValue", L"IDs", (long)id, L"Value");
}

static unsigned long GetLenovoFanMethodSpeed(int fanId) {
    return CallLenovo(g_lenovoFanMethodPath, g_pLenovoFanInParamsDef_Speed, L"Fan_GetCurrentFanSpeed", L"FanID", fanId, L"CurrentFanSpeed");
}

static unsigned long GetLenovoFanMethodTemperature(int sensorId) {
    return CallLenovo(g_lenovoFanMethodPath, g_pLenovoFanInParamsDef_Temp, L"Fan_GetCurrentSensorTemperature", L"SensorID", sensorId, L"CurrentSensorTemperature");
}

// Backup CPU temperature, used only when Lenovo returns nothing.
static unsigned long GetAcpiTemperature() {
    if (!g_pSvc) return 0;
    unsigned long temp = 0;
    IEnumWbemClassObject* pEnumerator = NULL;
    if (SUCCEEDED(g_pSvc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature"),
                                    WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnumerator)) && pEnumerator) {
        IWbemClassObject* pObj = NULL;
        ULONG uReturn = 0;
        if (SUCCEEDED(pEnumerator->Next(5000, 1, &pObj, &uReturn)) && uReturn > 0) {
            VARIANT vtProp;
            VariantInit(&vtProp);
            if (SUCCEEDED(pObj->Get(L"CurrentTemperature", 0, &vtProp, 0, 0)) && vtProp.vt == VT_I4 && vtProp.lVal > 2732) {
                temp = (vtProp.lVal - 2732) / 10;
            }
            VariantClear(&vtProp);
            pObj->Release();
        }
        pEnumerator->Release();
    }
    return temp;
}

// ---------------------------------------------------------------------------
// NVML: backup NVIDIA temperature. Loaded only if Lenovo returns nothing while
// the GPU is already awake, because talking to the driver can keep it awake.
// ---------------------------------------------------------------------------

static unsigned long GetNvmlTemperature() {
    typedef int (*Init)(void);
    typedef int (*GetHandle)(unsigned int, void**);
    typedef int (*GetTemp)(void*, int, unsigned int*);
    static bool tried = false;
    static void* device = NULL;
    static GetTemp getTemp = NULL;
    if (!tried) {
        tried = true;
        HMODULE nvml = LoadLibraryEx(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (nvml) {
            Init init = (Init)GetProcAddress(nvml, "nvmlInit_v2");
            GetHandle getHandle = (GetHandle)GetProcAddress(nvml, "nvmlDeviceGetHandleByIndex_v2");
            getTemp = (GetTemp)GetProcAddress(nvml, "nvmlDeviceGetTemperature");
            if (!init || !getHandle || init() != 0 || getHandle(0, &device) != 0) device = NULL;
        }
    }
    unsigned int temp = 0;
    return device && getTemp && getTemp(device, 0, &temp) == 0 ? temp : 0;
}

// ---------------------------------------------------------------------------
// GPUs
// ---------------------------------------------------------------------------

struct Gpu {
    bool present = false;
    LUID luid = {};
    wchar_t name[64] = L"";
    double usage = 0.0;
    float history[kHistoryLen] = {};
};
static Gpu g_dedicated;
static Gpu g_integrated;

static void RemoveAll(std::wstring& s, const wchar_t* what) {
    for (size_t p; (p = s.find(what)) != std::wstring::npos;) s.erase(p, wcslen(what));
}

static void CopyName(wchar_t (&dst)[64], const std::wstring& src) {
    wcsncpy(dst, src.c_str(), 63);
    dst[63] = 0;
}

static void EnumerateGPUs() {
    g_dedicated.present = g_integrated.present = false;
    IDXGIFactory* pFactory = nullptr;
    if (FAILED(CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&pFactory))) return;
    IDXGIAdapter* pAdapter = nullptr;
    for (UINT i = 0; pFactory->EnumAdapters(i, &pAdapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC desc;
        if (SUCCEEDED(pAdapter->GetDesc(&desc)) && !wcsstr(desc.Description, L"Basic Render")) {
            bool nvidia = desc.VendorId == 0x10DE;
            Gpu& gpu = nvidia ? g_dedicated : g_integrated;
            if (!gpu.present) {
                std::wstring name = desc.Description;
                if (nvidia) {
                    RemoveAll(name, L"NVIDIA ");
                    RemoveAll(name, L"GeForce ");
                    RemoveAll(name, L" Laptop GPU");
                } else if (name.find(L"Radeon") != std::wstring::npos) {
                    name = L"Radeon 780M"; // Windows often reports only "AMD Radeon Graphics"
                }
                gpu.present = true;
                gpu.luid = desc.AdapterLuid;
                CopyName(gpu.name, name);
            }
        }
        pAdapter->Release();
    }
    pFactory->Release();
}

// The integrated GPU's own temperature, as Windows reports it to Task Manager. The Windows SDK
// has these in d3dkmthk.h, which MinGW does not include. The functions are looked up by name because
// MinGW's import libraries expect some of them in dxgi.dll, and the program would then not start.
struct D3DKMT_OPENADAPTERFROMLUID { LUID AdapterLuid; UINT hAdapter; };
struct D3DKMT_CLOSEADAPTER { UINT hAdapter; };
struct D3DKMT_QUERYADAPTERINFO { UINT hAdapter; UINT Type; void* pPrivateDriverData; UINT PrivateDriverDataSize; };
struct D3DKMT_ADAPTER_PERFDATA {
    UINT32 PhysicalAdapterIndex;
    ULONGLONG MemoryFrequency, MaxMemoryFrequency, MaxMemoryFrequencyOC, MemoryBandwidth, PCIEBandwidth;
    ULONG FanRPM, Power, Temperature; // Temperature is in tenths of a degree
    UCHAR PowerStateOverride;
};
static const UINT kAdapterPerfData = 62; // KMTQAITYPE_ADAPTERPERFDATA

static int GetIntegratedTemperature() {
    static const HMODULE gdi = GetModuleHandle(L"gdi32.dll");
    static const auto open = (LONG(WINAPI*)(D3DKMT_OPENADAPTERFROMLUID*))GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid");
    static const auto ask = (LONG(WINAPI*)(const D3DKMT_QUERYADAPTERINFO*))GetProcAddress(gdi, "D3DKMTQueryAdapterInfo");
    static const auto close = (LONG(WINAPI*)(const D3DKMT_CLOSEADAPTER*))GetProcAddress(gdi, "D3DKMTCloseAdapter");
    if (!open || !ask || !close || !g_integrated.present) return kNoReading;

    D3DKMT_OPENADAPTERFROMLUID adapter = {g_integrated.luid, 0};
    if (open(&adapter) != 0) return kNoReading;
    D3DKMT_ADAPTER_PERFDATA perf = {};
    D3DKMT_QUERYADAPTERINFO query = {adapter.hAdapter, kAdapterPerfData, &perf, sizeof(perf)};
    bool ok = ask(&query) == 0;
    D3DKMT_CLOSEADAPTER done = {adapter.hAdapter};
    close(&done);
    int temp = (int)((perf.Temperature + 5) / 10);
    return ok && temp > 0 && temp < 120 ? temp : kNoReading;
}

static const DEVPROPKEY kDevicePowerData = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 32};

// Asks Windows for the NVIDIA GPU's power state. This reads what Windows already
// knows and does not wake the GPU. A missing or powered-down GPU counts as asleep.
static bool IsNvidiaAwake() {
    static DEVINST device = 0;
    CM_POWER_DATA power = {};
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (device) {
            ULONG size = sizeof(power), status = 0, problem = 0;
            DEVPROPTYPE type = 0;
            if (CM_Get_DevNode_Status(&status, &problem, device, 0) == CR_SUCCESS && (status & DN_STARTED) &&
                CM_Get_DevNode_PropertyW(device, &kDevicePowerData, &type, (PBYTE)&power, &size, 0) == CR_SUCCESS) {
                return power.PD_MostRecentPowerState == PowerDeviceD0;
            }
            device = 0;
        }
        HDEVINFO set = SetupDiGetClassDevsW(NULL, L"PCI", NULL, DIGCF_PRESENT | DIGCF_ALLCLASSES);
        if (set == INVALID_HANDLE_VALUE) return false;
        SP_DEVINFO_DATA info = {sizeof(info)};
        for (DWORD i = 0; !device && SetupDiEnumDeviceInfo(set, i, &info); ++i) {
            wchar_t id[256] = L"", cls[64] = L"";
            SetupDiGetDeviceInstanceIdW(set, &info, id, 256, NULL);
            SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_CLASS, NULL, (PBYTE)cls, sizeof(cls) - sizeof(wchar_t), NULL);
            if (wcsstr(id, L"VEN_10DE") && _wcsicmp(cls, L"Display") == 0) device = info.DevInst;
        }
        SetupDiDestroyDeviceInfoList(set);
        if (!device) return false;
    }
    return false;
}

// ---------------------------------------------------------------------------
// CPU, memory, network, battery
// ---------------------------------------------------------------------------

static PDH_HQUERY g_pdhQuery = NULL;
static PDH_HCOUNTER g_pdhNetUp = NULL;
static PDH_HCOUNTER g_pdhNetDown = NULL;
static PDH_HCOUNTER g_pdhGpu = NULL;

static void InitPerfCounters() {
    if (PdhOpenQuery(NULL, 0, &g_pdhQuery) != ERROR_SUCCESS) {
        g_pdhQuery = NULL;
        return;
    }
    PdhAddEnglishCounter(g_pdhQuery, L"\\Network Interface(*)\\Bytes Sent/sec", 0, &g_pdhNetUp);
    PdhAddEnglishCounter(g_pdhQuery, L"\\Network Interface(*)\\Bytes Received/sec", 0, &g_pdhNetDown);
    PdhAddEnglishCounter(g_pdhQuery, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_pdhGpu);
    PdhCollectQueryData(g_pdhQuery); // baseline
}

// Calls fn(name, value) for each instance. The buffer is reused between calls.
template <class F> static void ForEachInstance(PDH_HCOUNTER counter, F fn) {
    static std::vector<BYTE> buffer;
    if (!counter) return;
    DWORD size = (DWORD)buffer.size(), count = 0;
    PDH_STATUS status = PdhGetFormattedCounterArray(counter, PDH_FMT_DOUBLE, &size, &count, size ? (PDH_FMT_COUNTERVALUE_ITEM*)buffer.data() : NULL);
    if (status == (PDH_STATUS)PDH_MORE_DATA) {
        buffer.resize(size + 4096);
        size = (DWORD)buffer.size();
        status = PdhGetFormattedCounterArray(counter, PDH_FMT_DOUBLE, &size, &count, (PDH_FMT_COUNTERVALUE_ITEM*)buffer.data());
    }
    if (status != ERROR_SUCCESS || buffer.empty()) return;
    const PDH_FMT_COUNTERVALUE_ITEM* items = (const PDH_FMT_COUNTERVALUE_ITEM*)buffer.data();
    for (DWORD i = 0; i < count; ++i) {
        DWORD s = items[i].FmtValue.CStatus;
        if (s == PDH_CSTATUS_VALID_DATA || s == PDH_CSTATUS_NEW_DATA) fn(items[i].szName, items[i].FmtValue.doubleValue);
    }
}

static double SumMbps(PDH_HCOUNTER counter) {
    double bytes = 0.0;
    ForEachInstance(counter, [&](const wchar_t*, double v) { bytes += v; });
    return bytes * 8.0 / 1e6;
}

static void UpdateGpuUsage() {
    double dedicated = 0.0, integrated = 0.0;
    ForEachInstance(g_pdhGpu, [&](const wchar_t* name, double v) {
        // Instance names look like pid_4_luid_0x00000000_0x0000E5F2_phys_0_eng_0_engtype_3D
        if (v <= 0.0 || !wcsstr(name, L"engtype_3D")) return;
        const wchar_t* luid = wcsstr(name, L"luid_0x");
        if (!luid) return;
        wchar_t* end = NULL;
        unsigned long high = wcstoul(luid + 7, &end, 16);
        if (wcsncmp(end, L"_0x", 3) != 0) return;
        unsigned long low = wcstoul(end + 3, NULL, 16);
        auto matches = [&](const Gpu& g) { return g.present && (unsigned long)g.luid.HighPart == high && g.luid.LowPart == low; };
        if (matches(g_dedicated)) dedicated += v;
        else if (matches(g_integrated)) integrated += v;
    });
    g_dedicated.usage = dedicated > 100.0 ? 100.0 : dedicated;
    g_integrated.usage = integrated > 100.0 ? 100.0 : integrated;
}

static double ReadCpuUsage() {
    static ULONGLONG prevIdle = 0, prevTotal = 0;
    static double usage = 0.0;
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        auto u64 = [](const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
        ULONGLONG nowIdle = u64(idle), nowTotal = u64(kernel) + u64(user); // kernel time includes idle time
        if (prevTotal && nowTotal > prevTotal) {
            usage = (double)((nowTotal - prevTotal) - (nowIdle - prevIdle)) * 100.0 / (double)(nowTotal - prevTotal);
            if (usage < 0.0) usage = 0.0;
        }
        prevIdle = nowIdle;
        prevTotal = nowTotal;
    }
    return usage;
}

static std::wstring GetWifiName() {
    HANDLE client = NULL;
    DWORD version = 0;
    if (WlanOpenHandle(2, NULL, &version, &client) != ERROR_SUCCESS) return L"Not on Wi-Fi";
    std::wstring name = L"Not on Wi-Fi";
    PWLAN_INTERFACE_INFO_LIST list = NULL;
    if (WlanEnumInterfaces(client, NULL, &list) == ERROR_SUCCESS && list) {
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            if (list->InterfaceInfo[i].isState != wlan_interface_state_connected) continue;
            name = L"Wi-Fi";
            DWORD size = 0;
            PWLAN_CONNECTION_ATTRIBUTES info = NULL;
            if (WlanQueryInterface(client, &list->InterfaceInfo[i].InterfaceGuid, wlan_intf_opcode_current_connection, NULL, &size, (PVOID*)&info, NULL) == ERROR_SUCCESS && info) {
                const DOT11_SSID& ssid = info->wlanAssociationAttributes.dot11Ssid;
                wchar_t text[64];
                int len = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)ssid.ucSSID, (int)ssid.uSSIDLength, text, 63);
                if (len > 0) name.assign(text, len);
                WlanFreeMemory(info);
            }
            break;
        }
        WlanFreeMemory(list);
    }
    WlanCloseHandle(client, NULL);
    return name;
}

static std::wstring GetCpuName() {
    wchar_t buffer[256] = L"";
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, NULL, buffer, &size) != ERROR_SUCCESS) return L"";
    std::wstring name = buffer;
    for (const wchar_t* cut : {L" w/", L" with ", L" @"}) {
        size_t p = name.find(cut);
        if (p != std::wstring::npos) name.resize(p);
    }
    RemoveAll(name, L"AMD ");
    return name;
}

static void ReadBattery(Snapshot& s) {
    SYSTEM_POWER_STATUS ps;
    if (!GetSystemPowerStatus(&ps) || ps.BatteryFlag == 255 || (ps.BatteryFlag & 128) || ps.BatteryLifePercent > 100) {
        s.batteryPercent = kNoReading;
        s.power = Power::NoBattery;
        return;
    }
    s.batteryPercent = ps.BatteryLifePercent;
    if (ps.BatteryFlag & 8) s.power = Power::Charging;
    else if (ps.ACLineStatus != 1) s.power = Power::OnBattery;
    else s.power = s.batteryPercent >= 75 && s.batteryPercent <= 85 ? Power::SmartCharged : Power::PluggedIn;
}

// ---------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------

static bool IsFullScreenAppRunning() {
    QUERY_USER_NOTIFICATION_STATE state;
    return SUCCEEDED(SHQueryUserNotificationState(&state)) && (state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN);
}

// Waits out the interval, and the display being off. Returns false when stopping.
static bool WaitForNextPoll(DWORD interval) {
    if (WaitForSingleObject(g_stopEvent, IsFullScreenAppRunning() ? kSlowInterval : interval) == WAIT_OBJECT_0) return false;
    HANDLE handles[] = {g_stopEvent, g_running};
    return WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0;
}

static void Push(float (&history)[kHistoryLen], double value) {
    memmove(history, history + 1, sizeof(float) * (kHistoryLen - 1));
    history[kHistoryLen - 1] = (float)value;
}

// CPU, GPU usage, integrated GPU temperature, memory, network and battery.
static DWORD WINAPI FastThread(LPVOID) {
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    EnumerateGPUs();
    InitPerfCounters();
    std::wstring cpuName = GetCpuName();
    std::wstring wifi;
    ULONGLONG wifiReadAt = 0;
    float cpuHistory[kHistoryLen] = {};
    ReadCpuUsage(); // baseline

    // Two matching reads are needed before switching GPU, so the label doesn't flicker.
    bool awake = IsNvidiaAwake(), lastRead = awake;

    do {
        double cpu = ReadCpuUsage();
        Push(cpuHistory, cpu);

        double up = 0.0, down = 0.0;
        if (g_pdhQuery && PdhCollectQueryData(g_pdhQuery) == ERROR_SUCCESS) {
            up = SumMbps(g_pdhNetUp);
            down = SumMbps(g_pdhNetDown);
            UpdateGpuUsage();
        }
        Push(g_dedicated.history, g_dedicated.usage);
        Push(g_integrated.history, g_integrated.usage);

        bool read = IsNvidiaAwake();
        if (read == lastRead && read != awake) {
            awake = read;
            // The NVIDIA GPU can appear after start-up when leaving iGPU-only mode.
            if (awake && !g_dedicated.present) EnumerateGPUs();
        }
        lastRead = read;
        bool useDedicated = g_dedicated.present && (awake || !g_integrated.present);
        g_dedicatedAwake = g_dedicated.present && awake;
        const Gpu& gpu = useDedicated ? g_dedicated : g_integrated;
        int integratedTemp = useDedicated ? kNoReading : GetIntegratedTemperature();

        ULONGLONG now = GetTickCount64();
        if (wifiReadAt == 0 || now - wifiReadAt >= kWifiInterval) {
            wifi = GetWifiName();
            wifiReadAt = now;
        }

        MEMORYSTATUSEX mem = {sizeof(mem)};
        GlobalMemoryStatusEx(&mem);

        AcquireSRWLockExclusive(&g_lock);
        Snapshot& s = g_snapshot;
        s.cpuUsage = (int)(cpu + 0.5);
        s.gpuUsage = (int)(gpu.usage + 0.5);
        bool wasIntegrated = s.gpuIsIntegrated;
        s.gpuIsIntegrated = !useDedicated;
        s.ramUsage = (int)mem.dwMemoryLoad;
        s.ramTotalGB = (double)mem.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
        s.ramUsedGB = s.ramTotalGB - (double)mem.ullAvailPhys / (1024.0 * 1024.0 * 1024.0);
        s.netUpMbps = up;
        s.netDownMbps = down;
        CopyName(s.wifiName, wifi);
        CopyName(s.cpuName, cpuName);
        CopyName(s.gpuName, gpu.name);
        memcpy(s.cpuHistory, cpuHistory, sizeof(cpuHistory));
        memcpy(s.gpuHistory, gpu.history, sizeof(gpu.history));
        ReadBattery(s);
        if (now - g_lenovoUpdatedAt > kLenovoStaleAfter) {
            s.cpuTemp = s.cpuFan = s.gpuTemp = s.gpuFan = kNoReading;
        }
        // LenovoThread fills in the NVIDIA GPU's temperature.
        if (!useDedicated) s.gpuTemp = integratedTemp;
        else if (wasIntegrated) s.gpuTemp = kNoReading;
        ReleaseSRWLockExclusive(&g_lock);

        PostMessage(g_window, g_message, 0, 0);
    } while (WaitForNextPoll(kFastInterval));

    if (g_pdhQuery) PdhCloseQuery(g_pdhQuery);
    CoUninitialize();
    return 0;
}

// A single 0 can be a missed read, so a fan counts as stopped after three in a row.
struct FanFilter {
    int shown = kNoReading;
    int zeros = 0;
    int Update(unsigned long rpm) {
        if (rpm > 0) {
            zeros = 0;
            shown = (int)rpm;
        } else if (++zeros >= 3) {
            shown = 0;
        }
        return shown;
    }
};

// Fan RPM, CPU and NVIDIA temperatures. Separate from FastThread because WMI can be slow or hang.
static DWORD WINAPI LenovoThread(LPVOID) {
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);

    FanFilter cpuFan, gpuFan;
    int failures = 0;

    do {
        if (g_reconnect.exchange(false) || failures >= 5) {
            CloseWMI();
            failures = 0;
        }
        if (!g_pSvc) {
            SafeRelease(&g_pLoc);
            InitWMI();
        }
        if (g_pSvc && g_lenovoWmiPath.empty()) InitLenovoWMI();
        if (g_pSvc && g_lenovoFanMethodPath.empty()) InitLenovoFanMethodWMI();

        g_lenovoAnswered = false;

        unsigned long cpuTemp = GetLenovoFeatureValue(0x05040000);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(3);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(4);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(0);
        if (cpuTemp == 0) cpuTemp = GetLenovoFeatureValue(0x01060000);
        if (cpuTemp == 0) cpuTemp = GetAcpiTemperature();

        unsigned long cpuRpm = GetLenovoFeatureValue(0x04030001);
        if (cpuRpm == 0) cpuRpm = GetLenovoFanMethodSpeed(0);
        unsigned long gpuRpm = GetLenovoFeatureValue(0x04030002);
        if (gpuRpm == 0) gpuRpm = GetLenovoFanMethodSpeed(1);

        // The Lenovo GPU sensor belongs to the NVIDIA GPU. FastThread reads the integrated one.
        unsigned long gpuTemp = 0;
        if (g_dedicatedAwake) {
            gpuTemp = GetLenovoFeatureValue(0x05050000);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(4);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(5);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(1);
            if (gpuTemp == 0) gpuTemp = GetNvmlTemperature();
        }

        bool answered = g_lenovoAnswered;
        failures = answered ? 0 : failures + 1;
        if (answered || cpuTemp > 0) {
            auto valid = [](unsigned long t) { return t > 0 && t < 120 ? (int)t : kNoReading; };
            AcquireSRWLockExclusive(&g_lock);
            g_snapshot.cpuTemp = valid(cpuTemp);
            if (!g_snapshot.gpuIsIntegrated) g_snapshot.gpuTemp = valid(gpuTemp);
            g_snapshot.cpuFan = answered ? cpuFan.Update(cpuRpm) : kNoReading;
            g_snapshot.gpuFan = answered ? gpuFan.Update(gpuRpm) : kNoReading;
            g_lenovoUpdatedAt = GetTickCount64();
            ReleaseSRWLockExclusive(&g_lock);
        }
    } while (WaitForNextPoll(kLenovoInterval));

    CloseWMI();
    CoUninitialize();
    return 0;
}

// ---------------------------------------------------------------------------
// Public functions
// ---------------------------------------------------------------------------

void StartSensors(HWND hwnd, UINT message) {
    g_window = hwnd;
    g_message = message;
    g_running = CreateEvent(NULL, TRUE, TRUE, NULL);
    g_stopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    g_threads[0] = CreateThread(NULL, 0, FastThread, NULL, 0, NULL);
    g_threads[1] = CreateThread(NULL, 0, LenovoThread, NULL, 0, NULL);
}

void SetSensorWindow(HWND hwnd) { g_window = hwnd; }

Snapshot GetSnapshot() {
    AcquireSRWLockShared(&g_lock);
    Snapshot copy = g_snapshot;
    ReleaseSRWLockShared(&g_lock);
    return copy;
}

void SetSensorsPaused(bool paused) {
    if (paused) ResetEvent(g_running);
    else SetEvent(g_running);
}

void ReconnectSensors() { g_reconnect = true; }

void StopSensors() {
    SetEvent(g_stopEvent);
    // If a Lenovo call is stuck, don't let it hold up closing the widget.
    WaitForMultipleObjects(2, g_threads, TRUE, 1500);
}
