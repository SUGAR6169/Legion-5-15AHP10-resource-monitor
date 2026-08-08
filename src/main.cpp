#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>
#include <string>
#include <wbemidl.h>
#include <comdef.h>
#include <cstdint>
#include <wlanapi.h>

#pragma comment(lib, "wlanapi.lib")

std::wstring GetWifiSSID() {
    HANDLE hClient = NULL;
    DWORD dwMaxClient = 2; 
    DWORD dwCurVersion = 0;
    std::wstring ssid = L"Unknown";

    if (WlanOpenHandle(dwMaxClient, NULL, &dwCurVersion, &hClient) != ERROR_SUCCESS) {
        return L"Ethernet / Unknown";
    }

    PWLAN_INTERFACE_INFO_LIST pIfList = NULL;
    if (WlanEnumInterfaces(hClient, NULL, &pIfList) == ERROR_SUCCESS && pIfList != NULL) {
        for (int i = 0; i < (int)pIfList->dwNumberOfItems; i++) {
            PWLAN_INTERFACE_INFO pIfInfo = (WLAN_INTERFACE_INFO *)&pIfList->InterfaceInfo[i];
            if (pIfInfo->isState == wlan_interface_state_connected) {
                DWORD dwDataSize = 0;
                PWLAN_CONNECTION_ATTRIBUTES pConnInfo = NULL;
                if (WlanQueryInterface(hClient, &pIfInfo->InterfaceGuid, wlan_intf_opcode_current_connection, NULL, &dwDataSize, (PVOID*)&pConnInfo, NULL) == ERROR_SUCCESS && pConnInfo != NULL) {
                    if (pConnInfo->wlanAssociationAttributes.dot11Ssid.uSSIDLength > 0) {
                        int len = MultiByteToWideChar(CP_UTF8, 0, (LPCCH)pConnInfo->wlanAssociationAttributes.dot11Ssid.ucSSID, pConnInfo->wlanAssociationAttributes.dot11Ssid.uSSIDLength, NULL, 0);
                        if (len > 0) {
                            std::wstring wstr(len, 0);
                            MultiByteToWideChar(CP_UTF8, 0, (LPCCH)pConnInfo->wlanAssociationAttributes.dot11Ssid.ucSSID, pConnInfo->wlanAssociationAttributes.dot11Ssid.uSSIDLength, &wstr[0], len);
                            ssid = wstr;
                        }
                    }
                    WlanFreeMemory(pConnInfo);
                    break;
                }
            }
        }
        WlanFreeMemory(pIfList);
    }
    WlanCloseHandle(hClient, NULL);
    return ssid;
}

#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "oleaut32.lib")

// WMI Globals
IWbemServices* g_pSvc = NULL;
IWbemLocator* g_pLoc = NULL;
unsigned int g_cpuTemp = 0;
unsigned int g_cpuFan = 0;

// ADL Types
typedef void* (__stdcall *ADL_MAIN_MALLOC_CALLBACK)(int);
typedef void* ADL_CONTEXT_HANDLE;

typedef struct ADLODNFanControl {
    int iMode;
    int iFanControlMode;
    int iCurrentFanSpeedMode;
    int iCurrentFanSpeed;
    int iTargetFanSpeed;
    int iTargetTemperature;
    int iMinPerformanceClock;
    int iMinFanLimit;
} ADLODNFanControl;

typedef struct AdapterInfo {
    int iSize;
    int iAdapterIndex;
    char strUDID[256];
    int iBusNumber;
    int iDeviceNumber;
    int iFunctionNumber;
    int iVendorID;
    char strAdapterName[256];
    char strDisplayName[256];
    int iPresent;
    int iExist;
    char strDriverPath[256];
    char strDriverPathExt[256];
    char strPNPString[256];
    int iOSDisplayIndex;
} AdapterInfo, *LPAdapterInfo;

typedef int (*ADL2_MAIN_CONTROL_CREATE)(ADL_MAIN_MALLOC_CALLBACK, int, ADL_CONTEXT_HANDLE*);
typedef int (*ADL2_MAIN_CONTROL_DESTROY)(ADL_CONTEXT_HANDLE);
typedef int (*ADL2_OVERDRIVEN_TEMPERATURE_GET)(ADL_CONTEXT_HANDLE, int, int, int*);
typedef int (*ADL2_OVERDRIVEN_FANCONTROL_GET)(ADL_CONTEXT_HANDLE, int, ADLODNFanControl*);
typedef int (*ADL2_ADAPTER_ADAPTERINFO_GET)(ADL_CONTEXT_HANDLE, LPAdapterInfo, int);
typedef int (*ADL2_OVERDRIVE6_TEMPERATURE_GET)(ADL_CONTEXT_HANDLE, int, int*);

ADL2_MAIN_CONTROL_DESTROY g_pADL2_Main_Control_Destroy = NULL;

HMODULE g_hAdl = NULL;
ADL_CONTEXT_HANDLE g_adlContext = NULL;
ADL2_OVERDRIVEN_TEMPERATURE_GET pADL2_OverdriveN_Temperature_Get = NULL;
ADL2_OVERDRIVEN_FANCONTROL_GET pADL2_OverdriveN_FanControl_Get = NULL;
ADL2_ADAPTER_ADAPTERINFO_GET pADL2_Adapter_AdapterInfo_Get = NULL;
ADL2_OVERDRIVE6_TEMPERATURE_GET pADL2_Overdrive6_Temperature_Get = NULL;
int g_amdAdapterIndex = -1;

void* __stdcall ADL_Main_Memory_Alloc(int iSize) { return malloc(iSize); }

void InitWMI() {
    HRESULT hres = CoInitializeSecurity(
        NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
        
    hres = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (LPVOID *)&g_pLoc);
    if (SUCCEEDED(hres) && g_pLoc) {
        BSTR resource = SysAllocString(L"ROOT\\WMI");
        hres = g_pLoc->ConnectServer(resource, NULL, NULL, 0, 0, 0, 0, &g_pSvc);
        if (SUCCEEDED(hres)) {
            CoSetProxyBlanket(g_pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
        }
        SysFreeString(resource);
    }
}

std::wstring g_lenovoWmiPath;
IWbemClassObject* g_pLenovoInParamsDef = nullptr;

std::wstring g_lenovoFanMethodPath;
IWbemClassObject* g_pLenovoFanInParamsDef_Speed = nullptr;
IWbemClassObject* g_pLenovoFanInParamsDef_Temp = nullptr;

void InitLenovoWMI() {
    if (!g_pSvc) return;

    IEnumWbemClassObject* pEnum = nullptr;
    if (FAILED(g_pSvc->CreateInstanceEnum(_bstr_t(L"LENOVO_OTHER_METHOD"), WBEM_FLAG_SHALLOW, nullptr, &pEnum))) return;

    IWbemClassObject* pInstance = nullptr;
    ULONG uReturned = 0;
    if (FAILED(pEnum->Next(WBEM_INFINITE, 1, &pInstance, &uReturned)) || uReturned == 0) {
        pEnum->Release();
        return;
    }

    IWbemClassObject* pClass = nullptr;
    if (SUCCEEDED(g_pSvc->GetObject(_bstr_t(L"LENOVO_OTHER_METHOD"), 0, nullptr, &pClass, nullptr))) {
        pClass->GetMethod(L"GetFeatureValue", 0, &g_pLenovoInParamsDef, nullptr);
        pClass->Release();
    }

    VARIANT vPath;
    VariantInit(&vPath);
    if (SUCCEEDED(pInstance->Get(L"__RELPATH", 0, &vPath, nullptr, nullptr)) && vPath.vt == VT_BSTR && vPath.bstrVal) {
        g_lenovoWmiPath = vPath.bstrVal;
    }
    VariantClear(&vPath);
    pInstance->Release();
    pEnum->Release();
}

void InitLenovoFanMethodWMI() {
    if (!g_pSvc) return;

    IEnumWbemClassObject* pEnum = nullptr;
    if (FAILED(g_pSvc->CreateInstanceEnum(_bstr_t(L"LENOVO_FAN_METHOD"), WBEM_FLAG_SHALLOW, nullptr, &pEnum))) return;

    IWbemClassObject* pInstance = nullptr;
    ULONG uReturned = 0;
    if (FAILED(pEnum->Next(WBEM_INFINITE, 1, &pInstance, &uReturned)) || uReturned == 0) {
        pEnum->Release();
        return;
    }

    IWbemClassObject* pClass = nullptr;
    if (SUCCEEDED(g_pSvc->GetObject(_bstr_t(L"LENOVO_FAN_METHOD"), 0, nullptr, &pClass, nullptr)) && pClass) {
        pClass->GetMethod(L"Fan_GetCurrentFanSpeed", 0, &g_pLenovoFanInParamsDef_Speed, nullptr);
        pClass->GetMethod(L"Fan_GetCurrentSensorTemperature", 0, &g_pLenovoFanInParamsDef_Temp, nullptr);
        pClass->Release();
    }

    VARIANT vPath;
    VariantInit(&vPath);
    if (SUCCEEDED(pInstance->Get(L"__RELPATH", 0, &vPath, nullptr, nullptr)) && vPath.vt == VT_BSTR && vPath.bstrVal) {
        g_lenovoFanMethodPath = vPath.bstrVal;
    }
    VariantClear(&vPath);
    pInstance->Release();
    pEnum->Release();
}

unsigned long GetLenovoFeatureValue(uint32_t id) {
    if (!g_pSvc || g_lenovoWmiPath.empty() || !g_pLenovoInParamsDef) return 0;

    IWbemClassObject* pInParams = nullptr;
    g_pLenovoInParamsDef->SpawnInstance(0, &pInParams);

    VARIANT vIDs;
    VariantInit(&vIDs);
    vIDs.vt = VT_I4;
    vIDs.lVal = (long)id;
    pInParams->Put(L"IDs", 0, &vIDs, 0);
    VariantClear(&vIDs);

    IWbemClassObject* pOutParams = nullptr;
    unsigned long val = 0;
    if (SUCCEEDED(g_pSvc->ExecMethod(_bstr_t(g_lenovoWmiPath.c_str()), _bstr_t(L"GetFeatureValue"), 0, nullptr, pInParams, &pOutParams, nullptr)) && pOutParams) {
        VARIANT vReturn, vValue;
        VariantInit(&vReturn);
        VariantInit(&vValue);
        pOutParams->Get(L"ReturnValue", 0, &vReturn, nullptr, nullptr);
        if (FAILED(pOutParams->Get(L"Value", 0, &vValue, nullptr, nullptr)) || vValue.vt == VT_EMPTY) {
            pOutParams->Get(L"value", 0, &vValue, nullptr, nullptr);
        }
        
        if (vValue.vt == VT_UI4 || vValue.vt == VT_I4) {
            val = vValue.ulVal;
        }
        
        VariantClear(&vReturn);
        VariantClear(&vValue);
        pOutParams->Release();
    }
    pInParams->Release();
    return val;
}

unsigned long GetLenovoFanMethodSpeed(int fanId) {
    if (!g_pSvc || !g_pLenovoFanInParamsDef_Speed || g_lenovoFanMethodPath.empty()) return 0;

    IWbemClassObject* pInParams = nullptr;
    g_pLenovoFanInParamsDef_Speed->SpawnInstance(0, &pInParams);

    VARIANT vFanID;
    VariantInit(&vFanID);
    vFanID.vt = VT_I4;
    vFanID.lVal = fanId;
    pInParams->Put(L"FanID", 0, &vFanID, 0);

    IWbemClassObject* pOutParams = nullptr;
    unsigned long val = 0;
    if (SUCCEEDED(g_pSvc->ExecMethod(_bstr_t(g_lenovoFanMethodPath.c_str()), _bstr_t(L"Fan_GetCurrentFanSpeed"), 0, nullptr, pInParams, &pOutParams, nullptr)) && pOutParams) {
        VARIANT vSpeed;
        VariantInit(&vSpeed);
        if (SUCCEEDED(pOutParams->Get(L"CurrentFanSpeed", 0, &vSpeed, nullptr, nullptr))) {
            if (vSpeed.vt == VT_I4 || vSpeed.vt == VT_UI4) {
                val = vSpeed.ulVal;
            }
            VariantClear(&vSpeed);
        }
        pOutParams->Release();
    }

    VariantClear(&vFanID);
    pInParams->Release();

    return val;
}

unsigned long GetLenovoFanMethodTemperature(int sensorId) {
    if (!g_pSvc || !g_pLenovoFanInParamsDef_Temp || g_lenovoFanMethodPath.empty()) return 0;

    IWbemClassObject* pInParams = nullptr;
    g_pLenovoFanInParamsDef_Temp->SpawnInstance(0, &pInParams);

    VARIANT vSensorID;
    VariantInit(&vSensorID);
    vSensorID.vt = VT_I4;
    vSensorID.lVal = sensorId;
    pInParams->Put(L"SensorID", 0, &vSensorID, 0);

    IWbemClassObject* pOutParams = nullptr;
    unsigned long val = 0;
    if (SUCCEEDED(g_pSvc->ExecMethod(_bstr_t(g_lenovoFanMethodPath.c_str()), _bstr_t(L"Fan_GetCurrentSensorTemperature"), 0, nullptr, pInParams, &pOutParams, nullptr)) && pOutParams) {
        VARIANT vTemp;
        VariantInit(&vTemp);
        if (SUCCEEDED(pOutParams->Get(L"CurrentSensorTemperature", 0, &vTemp, nullptr, nullptr))) {
            if (vTemp.vt == VT_I4 || vTemp.vt == VT_UI4) {
                val = vTemp.ulVal;
            }
            VariantClear(&vTemp);
        }
        pOutParams->Release();
    }

    VariantClear(&vSensorID);
    pInParams->Release();

    return val;
}

void InitADL() {
    g_hAdl = LoadLibrary(L"atiadlxx.dll");
    if (!g_hAdl) g_hAdl = LoadLibrary(L"atiadlxy.dll");
    if (g_hAdl) {
        ADL2_MAIN_CONTROL_CREATE pADL2_Main_Control_Create = (ADL2_MAIN_CONTROL_CREATE)GetProcAddress(g_hAdl, "ADL2_Main_Control_Create");
        if (pADL2_Main_Control_Create) pADL2_Main_Control_Create(ADL_Main_Memory_Alloc, 1, &g_adlContext);
        g_pADL2_Main_Control_Destroy = (ADL2_MAIN_CONTROL_DESTROY)GetProcAddress(g_hAdl, "ADL2_Main_Control_Destroy");
        
        pADL2_OverdriveN_Temperature_Get = (ADL2_OVERDRIVEN_TEMPERATURE_GET)GetProcAddress(g_hAdl, "ADL2_OverdriveN_Temperature_Get");
        pADL2_Overdrive6_Temperature_Get = (ADL2_OVERDRIVE6_TEMPERATURE_GET)GetProcAddress(g_hAdl, "ADL2_Overdrive6_Temperature_Get");
        pADL2_OverdriveN_FanControl_Get = (ADL2_OVERDRIVEN_FANCONTROL_GET)GetProcAddress(g_hAdl, "ADL2_OverdriveN_FanControl_Get");
        pADL2_Adapter_AdapterInfo_Get = (ADL2_ADAPTER_ADAPTERINFO_GET)GetProcAddress(g_hAdl, "ADL2_Adapter_AdapterInfo_Get");

        if (g_adlContext && pADL2_Adapter_AdapterInfo_Get) {
            AdapterInfo info[16] = {0};
            if (pADL2_Adapter_AdapterInfo_Get(g_adlContext, info, sizeof(info)) == 0) {
                for (int i = 0; i < 16; i++) {
                    if (info[i].iExist && info[i].iVendorID == 0x1002) {
                        g_amdAdapterIndex = info[i].iAdapterIndex;
                        break;
                    }
                }
            }
        }
    }
}


// NVML Types
typedef enum nvmlReturn_enum {
    NVML_SUCCESS = 0
} nvmlReturn_t;
typedef void* nvmlDevice_t;

typedef nvmlReturn_t (*nvmlInit_v2_t)(void);
typedef nvmlReturn_t (*nvmlShutdown_t)(void);
typedef nvmlReturn_t (*nvmlDeviceGetHandleByIndex_v2_t)(unsigned int, nvmlDevice_t*);
typedef nvmlReturn_t (*nvmlDeviceGetTemperature_t)(nvmlDevice_t, int, unsigned int*);
typedef nvmlReturn_t (*nvmlDeviceGetFanSpeed_t)(nvmlDevice_t, unsigned int*);

HMODULE g_hNvml = NULL;
nvmlInit_v2_t pnvmlInit_v2 = NULL;
nvmlShutdown_t pnvmlShutdown = NULL;
nvmlDeviceGetHandleByIndex_v2_t pnvmlDeviceGetHandleByIndex_v2 = NULL;
nvmlDeviceGetTemperature_t pnvmlDeviceGetTemperature = NULL;
nvmlDeviceGetFanSpeed_t pnvmlDeviceGetFanSpeed = NULL;
nvmlDevice_t g_nvmlDevice = NULL;

void InitNVML() {
    g_hNvml = LoadLibrary(L"nvml.dll");
    if (g_hNvml) {
        pnvmlInit_v2 = (nvmlInit_v2_t)GetProcAddress(g_hNvml, "nvmlInit_v2");
        pnvmlShutdown = (nvmlShutdown_t)GetProcAddress(g_hNvml, "nvmlShutdown");
        pnvmlDeviceGetHandleByIndex_v2 = (nvmlDeviceGetHandleByIndex_v2_t)GetProcAddress(g_hNvml, "nvmlDeviceGetHandleByIndex_v2");
        pnvmlDeviceGetTemperature = (nvmlDeviceGetTemperature_t)GetProcAddress(g_hNvml, "nvmlDeviceGetTemperature");
        pnvmlDeviceGetFanSpeed = (nvmlDeviceGetFanSpeed_t)GetProcAddress(g_hNvml, "nvmlDeviceGetFanSpeed");
        
        if (pnvmlInit_v2 && pnvmlInit_v2() == NVML_SUCCESS && pnvmlDeviceGetHandleByIndex_v2) {
            pnvmlDeviceGetHandleByIndex_v2(0, &g_nvmlDevice);
        }
    }
}

#include <cwchar>
#include <cmath>
#include <deque>
#include <vector>
#include <map>
#include <algorithm>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "kernel32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "windowscodecs.lib")

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

template <class T> void SafeRelease(T** ppT) {
    if (*ppT) {
        (*ppT)->Release();
        *ppT = NULL;
    }
}

// Global state
HWND g_hwnd = NULL;
ID2D1Factory* g_pD2DFactory = NULL;
ID2D1HwndRenderTarget* g_pRenderTarget = NULL;
IDWriteFactory* g_pDWriteFactory = NULL;

IDWriteTextFormat* g_pFormatHeader = NULL;  // for CPU/GPU title
IDWriteTextFormat* g_pFormatHeaderHardware = NULL; // hardware title
IDWriteTextFormat* g_pFormatSub = NULL;     // small labels

IDWriteTextFormat* g_pFormatLarge = NULL;   // big values
IDWriteTextFormat* g_pFormatTitle = NULL;   // Resource Monitor title
IDWriteTextFormat* g_pFormatCloseNormal = NULL;// Close button normal
IDWriteTextFormat* g_pFormatCloseBold = NULL;// Close button hover bold
IDWriteTextFormat* g_pFormatHeaderRight = NULL;
IDWriteTextFormat* g_pFormatSubRight = NULL;
bool g_isCloseHovered = false;
bool g_isToggleHovered = false;
bool g_isCompactMode = false;
bool g_isHandleHovered = false;
bool g_isTrackingMouse = false;
float g_currentHeight = 430.0f;
float g_targetHeight = 430.0f;
bool g_isAnimating = false;

IWICImagingFactory* g_pWICFactory = NULL;
ID2D1Bitmap* g_pCpuLogo = NULL;
ID2D1Bitmap* g_pGpuLogo = NULL;
ID2D1Bitmap* g_pRamLogo = NULL;
ID2D1Bitmap* g_pNetworkLogo = NULL;

ID2D1Bitmap* g_pBatteryChargingLogo = NULL;
ID2D1Bitmap* g_pBatteryEmptyLogo = NULL;
ID2D1Bitmap* g_pBatteryFullLogo = NULL;
ID2D1Bitmap* g_pBatteryHalfLogo = NULL;
ID2D1Bitmap* g_pBatteryOneQuarterLogo = NULL;
ID2D1Bitmap* g_pBatteryThreeQuartersLogo = NULL;
ID2D1Bitmap* g_pSmartChargedLogo = NULL;
ID2D1Bitmap* g_pDownloadLogo = NULL;
ID2D1Bitmap* g_pUploadLogo = NULL;
ID2D1Bitmap* g_pExpandLogo = NULL;

void FormatNetworkSpeed(double bytesPerSec, wchar_t* buffer, size_t bufferSize) {
    double bitsPerSec = bytesPerSec * 8.0;
    if (bitsPerSec < 1000.0) {
        swprintf_s(buffer, bufferSize, L"%.0f bps", bitsPerSec);
    } else if (bitsPerSec < 1000.0 * 1000.0) {
        swprintf_s(buffer, bufferSize, L"%.0f Kbps", bitsPerSec / 1000.0);
    } else if (bitsPerSec < 1000.0 * 1000.0 * 1000.0) {
        swprintf_s(buffer, bufferSize, L"%.1f Mbps", bitsPerSec / (1000.0 * 1000.0));
    } else {
        swprintf_s(buffer, bufferSize, L"%.2f Gbps", bitsPerSec / (1000.0 * 1000.0 * 1000.0));
    }
}

ID2D1SolidColorBrush* g_pCardBrush = NULL;      // near-opaque dark background
ID2D1SolidColorBrush* g_pBorderBrush = NULL;    // subtle outline
ID2D1SolidColorBrush* g_pTextMutedBrush = NULL; // muted text
ID2D1SolidColorBrush* g_pTextWhiteBrush = NULL; // white text
ID2D1SolidColorBrush* g_pTextBlueBrush = NULL;  // blue text (temperature)
ID2D1LinearGradientBrush* g_pSparkCpuBrush = NULL;
ID2D1LinearGradientBrush* g_pSparkGpuBrush = NULL;
ID2D1SolidColorBrush* g_pSparkCpuStroke = NULL;
ID2D1SolidColorBrush* g_pSparkGpuStroke = NULL;
ID2D1SolidColorBrush* g_pProgressBgBrush = NULL;
ID2D1SolidColorBrush* g_pProgressFgBrush = NULL;
ID2D1SolidColorBrush* g_pUploadBrush = NULL;
ID2D1SolidColorBrush* g_pDownloadBrush = NULL;

ID2D1SolidColorBrush* g_pTempRedBrush = NULL;
ID2D1SolidColorBrush* g_pHandleBrush = NULL;
ID2D1SolidColorBrush* g_pHoverBgBrush = NULL;
ID2D1SolidColorBrush* g_pFaintGrayBrush = NULL;

ID2D1SolidColorBrush* GetTempSeverityBrush(unsigned int tempC, ID2D1SolidColorBrush* defaultBrush) {
    if (tempC >= 80) return g_pTempRedBrush;
    return defaultBrush;
}

const size_t kHistoryLen = 40;

struct GPUInfo {
    std::wstring name;
    LUID luid;
    SIZE_T dedicatedVRAM;
    double usage;
    std::deque<double> history;
    bool isDedicated;
    unsigned int temp = 0;
    unsigned int fan = 0;
};
std::vector<GPUInfo> g_gpus;
GPUInfo* g_pSelectedGpu = nullptr;

double g_cpuUsage = 0.0;
double g_ramUsage = 0.0;
double g_ramUsedGB = 0.0;
double g_ramTotalGB = 0.0;
double g_diskUsage = 0.0;
double g_netUp = 0.0; // KB/s
double g_netDown = 0.0; // KB/s
std::wstring g_wifiName = L"Unknown";

int g_batteryPercent = -1;
int g_isCharging = -1;
int g_acStatus = -1;
bool g_hasBattery = false;

float g_dpiScale = 1.0f;

std::deque<double> g_cpuHistory;

FILETIME g_prevSysIdle, g_prevSysKernel, g_prevSysUser;

PDH_HQUERY g_pdhQuery = NULL;
PDH_HCOUNTER g_pdhNetUpCounter = NULL;
PDH_HCOUNTER g_pdhNetDownCounter = NULL;
PDH_HCOUNTER g_pdhGpuCounter = NULL;
bool g_pdhReady = false;

struct LUIDCompare {
    bool operator()(const LUID& a, const LUID& b) const {
        if (a.HighPart != b.HighPart) return a.HighPart < b.HighPart;
        return a.LowPart < b.LowPart;
    }
};

std::wstring g_cpuName = L"CPU";

HRESULT LoadBitmapFromFile(ID2D1RenderTarget* pRenderTarget, IWICImagingFactory* pWICFactory, PCWSTR uri, ID2D1Bitmap** ppBitmap) {
    IWICBitmapDecoder* pDecoder = NULL;
    IWICBitmapFrameDecode* pSource = NULL;
    IWICFormatConverter* pConverter = NULL;

    HRESULT hr = pWICFactory->CreateDecoderFromFilename(uri, NULL, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &pDecoder);
    if (SUCCEEDED(hr)) hr = pDecoder->GetFrame(0, &pSource);
    if (SUCCEEDED(hr)) hr = pWICFactory->CreateFormatConverter(&pConverter);
    if (SUCCEEDED(hr)) hr = pConverter->Initialize(pSource, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.f, WICBitmapPaletteTypeMedianCut);
    if (SUCCEEDED(hr)) hr = pRenderTarget->CreateBitmapFromWicBitmap(pConverter, NULL, ppBitmap);

    SafeRelease(&pDecoder);
    SafeRelease(&pSource);
    SafeRelease(&pConverter);
    return hr;
}

std::wstring GetCPUName() {
    HKEY hKey;
    std::wstring cpuName = L"CPU";
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buffer[256];
        DWORD bufferSize = sizeof(buffer);
        if (RegQueryValueExW(hKey, L"ProcessorNameString", NULL, NULL, (LPBYTE)buffer, &bufferSize) == ERROR_SUCCESS) {
            cpuName = buffer;
            size_t p = cpuName.find(L" w/");
            if (p != std::wstring::npos) cpuName = cpuName.substr(0, p);
            else {
                p = cpuName.find(L" @");
                if (p != std::wstring::npos) cpuName = cpuName.substr(0, p);
            }
        }
        RegCloseKey(hKey);
    }
    return cpuName;
}

void EnumerateGPUs() {
    IDXGIFactory* pFactory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&pFactory))) {
        IDXGIAdapter* pAdapter = nullptr;
        for (UINT i = 0; pFactory->EnumAdapters(i, &pAdapter) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC desc;
            pAdapter->GetDesc(&desc);
            
            bool isDedicated = (wcsstr(desc.Description, L"NVIDIA") != NULL ||
                                wcsstr(desc.Description, L"GeForce") != NULL ||
                                wcsstr(desc.Description, L"RTX") != NULL ||
                                wcsstr(desc.Description, L"5060") != NULL ||
                                wcsstr(desc.Description, L"RX ") != NULL) &&
                               (wcsstr(desc.Description, L"780M") == NULL &&
                                wcsstr(desc.Description, L"Radeon(TM) Graphics") == NULL &&
                                wcsstr(desc.Description, L"AMD Radeon Graphics") == NULL);
                               
            if (wcsstr(desc.Description, L"Basic Render") == NULL) {
                GPUInfo info;
                info.name = desc.Description;
                
                if (wcsstr(desc.Description, L"Radeon") != NULL || wcsstr(desc.Description, L"780M") != NULL) {
                    info.name = L"AMD Radeon 780M";
                } else if (wcsstr(desc.Description, L"NVIDIA") != NULL || wcsstr(desc.Description, L"5060") != NULL) {
                    info.name = L"NVIDIA 5060";
                } else {
                    size_t p = info.name.find(L" Series");
                    if (p != std::wstring::npos) info.name = info.name.substr(0, p);
                }
                
                info.luid = desc.AdapterLuid;
                info.dedicatedVRAM = desc.DedicatedVideoMemory;
                info.usage = 0.0;
                info.isDedicated = isDedicated;
                for (int j = 0; j < kHistoryLen; ++j) info.history.push_back(0.0);
                g_gpus.push_back(info);
            }
            pAdapter->Release();
        }
        pFactory->Release();
    }
}

void InitPerfCounters() {
    if (PdhOpenQuery(NULL, 0, &g_pdhQuery) != ERROR_SUCCESS) return;
    PdhAddEnglishCounter(g_pdhQuery, L"\\Network Interface(*)\\Bytes Sent/sec", 0, &g_pdhNetUpCounter);
    PdhAddEnglishCounter(g_pdhQuery, L"\\Network Interface(*)\\Bytes Received/sec", 0, &g_pdhNetDownCounter);
    PdhAddEnglishCounter(g_pdhQuery, L"\\GPU Engine(*)\\Utilization Percentage", 0, &g_pdhGpuCounter);
    PdhCollectQueryData(g_pdhQuery); // baseline
    g_pdhReady = true;
}

void ShutdownPerfCounters() {
    if (g_pdhQuery) {
        PdhCloseQuery(g_pdhQuery);
        g_pdhQuery = NULL;
    }
}

void CalculateResourceUsage() {
    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(MEMORYSTATUSEX);
    if (GlobalMemoryStatusEx(&memInfo)) {
        g_ramUsage = (double)memInfo.dwMemoryLoad;
        g_ramTotalGB = (double)memInfo.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
        g_ramUsedGB = g_ramTotalGB - ((double)memInfo.ullAvailPhys / (1024.0 * 1024.0 * 1024.0));
    }

    FILETIME sysIdle, sysKernel, sysUser;
    if (GetSystemTimes(&sysIdle, &sysKernel, &sysUser)) {
        ULARGE_INTEGER uSysIdle, uSysKernel, uSysUser;
        uSysIdle.LowPart = sysIdle.dwLowDateTime; uSysIdle.HighPart = sysIdle.dwHighDateTime;
        uSysKernel.LowPart = sysKernel.dwLowDateTime; uSysKernel.HighPart = sysKernel.dwHighDateTime;
        uSysUser.LowPart = sysUser.dwLowDateTime; uSysUser.HighPart = sysUser.dwHighDateTime;

        ULARGE_INTEGER uPrevSysIdle, uPrevSysKernel, uPrevSysUser;
        uPrevSysIdle.LowPart = g_prevSysIdle.dwLowDateTime; uPrevSysIdle.HighPart = g_prevSysIdle.dwHighDateTime;
        uPrevSysKernel.LowPart = g_prevSysKernel.dwLowDateTime; uPrevSysKernel.HighPart = g_prevSysKernel.dwHighDateTime;
        uPrevSysUser.LowPart = g_prevSysUser.dwLowDateTime; uPrevSysUser.HighPart = g_prevSysUser.dwHighDateTime;

        ULONGLONG sysIdleDiff = uSysIdle.QuadPart - uPrevSysIdle.QuadPart;
        ULONGLONG sysKernelDiff = uSysKernel.QuadPart - uPrevSysKernel.QuadPart;
        ULONGLONG sysUserDiff = uSysUser.QuadPart - uPrevSysUser.QuadPart;
        ULONGLONG sysTotal = sysKernelDiff + sysUserDiff;

        if (sysTotal > 0) {
            g_cpuUsage = (double)(sysTotal - sysIdleDiff) * 100.0 / sysTotal;
        }

        g_prevSysIdle = sysIdle;
        g_prevSysKernel = sysKernel;
        g_prevSysUser = sysUser;
    }
    
    g_wifiName = GetWifiSSID();

    SYSTEM_POWER_STATUS powerStatus;
    if (GetSystemPowerStatus(&powerStatus)) {
        g_hasBattery = (powerStatus.BatteryFlag != 128 && powerStatus.BatteryFlag != 255);
        if (g_hasBattery) {
            g_batteryPercent = powerStatus.BatteryLifePercent;
            if (g_batteryPercent > 100) g_batteryPercent = 100;
            g_isCharging = (powerStatus.BatteryFlag & 8) != 0;
            g_acStatus = powerStatus.ACLineStatus; // 0 = offline, 1 = online
        } else {
            g_batteryPercent = -1;
            g_isCharging = -1;
            g_acStatus = -1;
        }
    }

    if (g_pdhReady && PdhCollectQueryData(g_pdhQuery) == ERROR_SUCCESS) {
        if (g_pdhNetUpCounter) {
            DWORD bufSize = 0, itemCount = 0;
            PdhGetFormattedCounterArray(g_pdhNetUpCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, NULL);
            if (bufSize > 0) {
                PDH_FMT_COUNTERVALUE_ITEM* items = (PDH_FMT_COUNTERVALUE_ITEM*)malloc(bufSize);
                if (items && PdhGetFormattedCounterArray(g_pdhNetUpCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items) == ERROR_SUCCESS) {
                    double total = 0.0;
                    for (DWORD i = 0; i < itemCount; i++)
                        if (items[i].FmtValue.CStatus == ERROR_SUCCESS) total += items[i].FmtValue.doubleValue;
                    g_netUp = total;
                }
                if (items) free(items);
            }
        }
        
        if (g_pdhNetDownCounter) {
            DWORD bufSize = 0, itemCount = 0;
            PdhGetFormattedCounterArray(g_pdhNetDownCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, NULL);
            if (bufSize > 0) {
                PDH_FMT_COUNTERVALUE_ITEM* items = (PDH_FMT_COUNTERVALUE_ITEM*)malloc(bufSize);
                if (items && PdhGetFormattedCounterArray(g_pdhNetDownCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items) == ERROR_SUCCESS) {
                    double total = 0.0;
                    for (DWORD i = 0; i < itemCount; i++)
                        if (items[i].FmtValue.CStatus == ERROR_SUCCESS) total += items[i].FmtValue.doubleValue;
                    g_netDown = total;
                }
                if (items) free(items);
            }
        }

        if (g_pdhGpuCounter) {
            DWORD bufSize = 0, itemCount = 0;
            PdhGetFormattedCounterArray(g_pdhGpuCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, NULL);
            if (bufSize > 0) {
                PDH_FMT_COUNTERVALUE_ITEM* items = (PDH_FMT_COUNTERVALUE_ITEM*)malloc(bufSize);
                if (items && PdhGetFormattedCounterArray(g_pdhGpuCounter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items) == ERROR_SUCCESS) {
                    std::map<LUID, double, LUIDCompare> luidUsage;
                    for (DWORD i = 0; i < itemCount; i++) {
                        if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].FmtValue.doubleValue > 0) {
                            std::wstring name = items[i].szName;
                            // Only sum engtype_3D
                            if (name.find(L"engtype_3D") != std::wstring::npos) {
                                size_t luidPos = name.find(L"luid_0x");
                                if (luidPos != std::wstring::npos) {
                                    size_t highStart = luidPos + 7;
                                    size_t sep = name.find(L"_", highStart);
                                    if (sep != std::wstring::npos && name.substr(sep, 3) == L"_0x") {
                                        size_t lowStart = sep + 3;
                                        size_t end = name.find(L"_", lowStart);
                                        if (end != std::wstring::npos) {
                                            std::wstring highStr = name.substr(highStart, sep - highStart);
                                            std::wstring lowStr = name.substr(lowStart, end - lowStart);
                                            LUID luid;
                                            luid.HighPart = wcstoul(highStr.c_str(), nullptr, 16);
                                            luid.LowPart = wcstoul(lowStr.c_str(), nullptr, 16);
                                            luidUsage[luid] += items[i].FmtValue.doubleValue;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    for (auto& gpu : g_gpus) {
                        double usage = luidUsage[gpu.luid];
                        if (usage > 100.0) usage = 100.0;
                        gpu.usage = usage;
                        gpu.history.push_back(gpu.usage);
                        while (gpu.history.size() > kHistoryLen) gpu.history.pop_front();
                    }
                }
                if (items) free(items);
            }
        }
    }

    g_cpuHistory.push_back(g_cpuUsage);
    while (g_cpuHistory.size() > kHistoryLen) g_cpuHistory.pop_front();

    // Select active GPU
    GPUInfo* dedicatedGpu = nullptr;
    GPUInfo* integratedGpu = nullptr;
    for(auto& gpu : g_gpus) {
        if (gpu.isDedicated) dedicatedGpu = &gpu;
        else integratedGpu = &gpu;
    }
    
    if (dedicatedGpu && (dedicatedGpu->usage > 0.0 || dedicatedGpu->temp > 0)) g_pSelectedGpu = dedicatedGpu;
    else if (integratedGpu) g_pSelectedGpu = integratedGpu;
    else if (dedicatedGpu) g_pSelectedGpu = dedicatedGpu;

    if (g_pSelectedGpu) {
        if (g_pSelectedGpu->isDedicated && g_nvmlDevice && pnvmlDeviceGetTemperature) {
            unsigned int temp = 0;
            if (pnvmlDeviceGetTemperature(g_nvmlDevice, 0, &temp) == NVML_SUCCESS) {
                g_pSelectedGpu->temp = temp;
            } else {
                g_pSelectedGpu->temp = 0;
            }
            unsigned int fan = 0;
            if (pnvmlDeviceGetFanSpeed && pnvmlDeviceGetFanSpeed(g_nvmlDevice, &fan) == NVML_SUCCESS) {
                g_pSelectedGpu->fan = fan;
            } else {
                g_pSelectedGpu->fan = 0;
            }
        }
        
        int targetAdapter = g_pSelectedGpu->isDedicated ? 0 : (g_amdAdapterIndex >= 0 ? g_amdAdapterIndex : 0);
        if ((g_pSelectedGpu->temp == 0 || !g_pSelectedGpu->isDedicated) && g_adlContext) {
            int temp = 0;
            if (pADL2_OverdriveN_Temperature_Get && pADL2_OverdriveN_Temperature_Get(g_adlContext, targetAdapter, 1, &temp) == 0 && temp > 0) {
                g_pSelectedGpu->temp = temp / 1000;
            } else if (pADL2_Overdrive6_Temperature_Get && pADL2_Overdrive6_Temperature_Get(g_adlContext, targetAdapter, &temp) == 0 && temp > 0) {
                g_pSelectedGpu->temp = temp / 1000;
            } else if (g_pSelectedGpu->isDedicated) {
                g_pSelectedGpu->temp = 0;
            }
            if (pADL2_OverdriveN_FanControl_Get) {
                ADLODNFanControl f = {0};
                if (pADL2_OverdriveN_FanControl_Get(g_adlContext, targetAdapter, &f) == 0) {
                    g_pSelectedGpu->fan = f.iCurrentFanSpeed;
                } else if (g_pSelectedGpu->isDedicated) {
                    g_pSelectedGpu->fan = 0;
                }
            }
        }
    }

    if (g_pSvc) {
        IEnumWbemClassObject* pEnumerator = NULL;
        BSTR queryLang = SysAllocString(L"WQL");
        BSTR query = SysAllocString(L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature");
        if (SUCCEEDED(g_pSvc->ExecQuery(queryLang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &pEnumerator))) {
            IWbemClassObject *pclsObj = NULL;
            ULONG uReturn = 0;
            if (pEnumerator && SUCCEEDED(pEnumerator->Next(WBEM_INFINITE, 1, &pclsObj, &uReturn)) && uReturn > 0) {
                VARIANT vtProp;
                if (SUCCEEDED(pclsObj->Get(L"CurrentTemperature", 0, &vtProp, 0, 0))) {
                    if (vtProp.vt == VT_I4) {
                        g_cpuTemp = (vtProp.lVal - 2732) / 10;
                    }
                    VariantClear(&vtProp);
                }
                pclsObj->Release();
            }
            pEnumerator->Release();
        }
        SysFreeString(queryLang);
        SysFreeString(query);

        if (g_lenovoWmiPath.empty()) {
            InitLenovoWMI();
        }
        if (g_lenovoFanMethodPath.empty()) {
            InitLenovoFanMethodWMI();
        }

        // CPU Temperature: query dynamic WMI sensor (0x05040000) or LenovoFanMethod live sensor (SensorID 3, 4, 0)
        unsigned long cpuTemp = GetLenovoFeatureValue(0x05040000);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(3);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(4);
        if (cpuTemp == 0) cpuTemp = GetLenovoFanMethodTemperature(0);
        if (cpuTemp == 0) cpuTemp = GetLenovoFeatureValue(0x01060000);
        if (cpuTemp > 0 && cpuTemp < 120) g_cpuTemp = cpuTemp;

        // CPU & GPU Fan Speed via Lenovo WMI (0x04030001 & 0x04030002)
        unsigned long cpuFan = GetLenovoFeatureValue(0x04030001);
        if (cpuFan == 0) cpuFan = GetLenovoFanMethodSpeed(0);
        if (cpuFan > 0) g_cpuFan = cpuFan;
        
        if (g_pSelectedGpu) {
            unsigned long gpuTemp = GetLenovoFeatureValue(0x05050000);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(4);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(5);
            if (gpuTemp == 0) gpuTemp = GetLenovoFanMethodTemperature(1);
            
            if (gpuTemp > 0 && gpuTemp < 120) {
                g_pSelectedGpu->temp = gpuTemp;
            } else if (!g_pSelectedGpu->isDedicated && g_pSelectedGpu->temp == 0 && g_cpuTemp > 0) {
                g_pSelectedGpu->temp = g_cpuTemp;
            }

            unsigned long gpuFan = GetLenovoFeatureValue(0x04030002);
            if (gpuFan == 0) gpuFan = GetLenovoFanMethodSpeed(1);
            if (gpuFan > 0) g_pSelectedGpu->fan = gpuFan;
        }
    }
}

HRESULT CreateDeviceResources() {
    HRESULT hr = S_OK;
    if (!g_pRenderTarget) {
        RECT rc;
        GetClientRect(g_hwnd, &rc);
        D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

        hr = g_pD2DFactory->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
            ),
            D2D1::HwndRenderTargetProperties(g_hwnd, size),
            &g_pRenderTarget
        );

        if (SUCCEEDED(hr)) {
            g_pRenderTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            g_pRenderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        }

        // Dark aesthetic from image
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.65f), &g_pCardBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.05f), &g_pBorderBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.6f, 0.6f, 0.65f, 1.0f), &g_pTextMutedBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.95f, 0.95f, 1.0f), &g_pTextWhiteBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.4f, 0.7f, 1.0f, 1.0f), &g_pTextBlueBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.4f, 0.7f, 1.0f, 1.0f), &g_pSparkCpuStroke);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.6f, 0.4f, 1.0f, 1.0f), &g_pSparkGpuStroke);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.1f), &g_pProgressBgBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.3f, 0.8f, 0.7f, 1.0f), &g_pProgressFgBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.3f, 0.8f, 0.7f, 1.0f), &g_pDownloadBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.4f, 0.4f, 1.0f), &g_pUploadBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.9f, 0.3f, 0.3f, 1.0f), &g_pTempRedBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.8f, 0.8f, 0.8f, 1.0f), &g_pHandleBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f), &g_pHoverBgBrush);
        if (SUCCEEDED(hr))
            hr = g_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.05f), &g_pFaintGrayBrush);

        if (SUCCEEDED(hr) && g_pWICFactory) {
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/cpu.png", &g_pCpuLogo);
            if (!g_pCpuLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"cpu.png", &g_pCpuLogo);

            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/gpu.png", &g_pGpuLogo);
            if (!g_pGpuLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"gpu.png", &g_pGpuLogo);

            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/ram.png", &g_pRamLogo);
            if (!g_pRamLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"ram.png", &g_pRamLogo);

            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/network.png", &g_pNetworkLogo);
            if (!g_pNetworkLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"network.png", &g_pNetworkLogo);
            
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-charging.png", &g_pBatteryChargingLogo);
            if (!g_pBatteryChargingLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-charging.png", &g_pBatteryChargingLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-empty.png", &g_pBatteryEmptyLogo);
            if (!g_pBatteryEmptyLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-empty.png", &g_pBatteryEmptyLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-full.png", &g_pBatteryFullLogo);
            if (!g_pBatteryFullLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-full.png", &g_pBatteryFullLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-half.png", &g_pBatteryHalfLogo);
            if (!g_pBatteryHalfLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-half.png", &g_pBatteryHalfLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-one-quarter.png", &g_pBatteryOneQuarterLogo);
            if (!g_pBatteryOneQuarterLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-one-quarter.png", &g_pBatteryOneQuarterLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/battery-three-quarters.png", &g_pBatteryThreeQuartersLogo);
            if (!g_pBatteryThreeQuartersLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"battery-three-quarters.png", &g_pBatteryThreeQuartersLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/smart-charged.png", &g_pSmartChargedLogo);
            if (!g_pSmartChargedLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"smart-charged.png", &g_pSmartChargedLogo);
            
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/cloud-download.png", &g_pDownloadLogo);
            if (!g_pDownloadLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"cloud-download.png", &g_pDownloadLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/cloud-upload.png", &g_pUploadLogo);
            if (!g_pUploadLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"cloud-upload.png", &g_pUploadLogo);
            LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"assets/expand.png", &g_pExpandLogo);
            if (!g_pExpandLogo) LoadBitmapFromFile(g_pRenderTarget, g_pWICFactory, L"expand.png", &g_pExpandLogo);
        }

        if (SUCCEEDED(hr)) {
            ID2D1GradientStopCollection* pStops = NULL;
            D2D1_GRADIENT_STOP stops[2];
            stops[0].position = 0.0f;
            stops[0].color = D2D1::ColorF(0.4f, 0.7f, 1.0f, 0.4f);
            stops[1].position = 1.0f;
            stops[1].color = D2D1::ColorF(0.4f, 0.7f, 1.0f, 0.0f);
            hr = g_pRenderTarget->CreateGradientStopCollection(stops, 2, &pStops);
            if (SUCCEEDED(hr)) {
                hr = g_pRenderTarget->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 50)),
                    pStops, &g_pSparkCpuBrush
                );
                pStops->Release();
            }
        }

        if (SUCCEEDED(hr)) {
            ID2D1GradientStopCollection* pStops = NULL;
            D2D1_GRADIENT_STOP stops[2];
            stops[0].position = 0.0f;
            stops[0].color = D2D1::ColorF(0.6f, 0.4f, 1.0f, 0.4f);
            stops[1].position = 1.0f;
            stops[1].color = D2D1::ColorF(0.6f, 0.4f, 1.0f, 0.0f);
            hr = g_pRenderTarget->CreateGradientStopCollection(stops, 2, &pStops);
            if (SUCCEEDED(hr)) {
                hr = g_pRenderTarget->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 50)),
                    pStops, &g_pSparkGpuBrush
                );
                pStops->Release();
            }
        }
    }
    return hr;
}

void DiscardDeviceResources() {
    SafeRelease(&g_pRenderTarget);
    SafeRelease(&g_pCardBrush);
    SafeRelease(&g_pBorderBrush);
    SafeRelease(&g_pTextMutedBrush);
    SafeRelease(&g_pTextWhiteBrush);
    SafeRelease(&g_pTextBlueBrush);
    SafeRelease(&g_pSparkCpuStroke);
    SafeRelease(&g_pSparkGpuStroke);
    SafeRelease(&g_pSparkCpuBrush);
    SafeRelease(&g_pSparkGpuBrush);
    SafeRelease(&g_pProgressBgBrush);
    SafeRelease(&g_pProgressFgBrush);
    SafeRelease(&g_pDownloadBrush);
    SafeRelease(&g_pUploadBrush);
    SafeRelease(&g_pTempRedBrush);
    SafeRelease(&g_pHandleBrush);
    SafeRelease(&g_pHoverBgBrush);
    SafeRelease(&g_pFaintGrayBrush);
    SafeRelease(&g_pCpuLogo);
    SafeRelease(&g_pGpuLogo);
    SafeRelease(&g_pRamLogo);
    SafeRelease(&g_pNetworkLogo);
    SafeRelease(&g_pBatteryChargingLogo);
    SafeRelease(&g_pBatteryEmptyLogo);
    SafeRelease(&g_pBatteryFullLogo);
    SafeRelease(&g_pBatteryHalfLogo);
    SafeRelease(&g_pBatteryOneQuarterLogo);
    SafeRelease(&g_pBatteryThreeQuartersLogo);
    SafeRelease(&g_pSmartChargedLogo);
    SafeRelease(&g_pDownloadLogo);
    SafeRelease(&g_pUploadLogo);
    SafeRelease(&g_pExpandLogo);
}

void DrawSparkline(D2D1_RECT_F area, const std::deque<double>& history, ID2D1LinearGradientBrush* fill, ID2D1SolidColorBrush* stroke) {
    if (history.size() < 2) return;

    double minV = 0.0, maxV = 100.0;
    float w = area.right - area.left;
    float h = area.bottom - area.top;
    size_t n = history.size();

    ID2D1PathGeometry* pFillGeom = NULL;
    ID2D1PathGeometry* pLineGeom = NULL;
    g_pD2DFactory->CreatePathGeometry(&pFillGeom);
    g_pD2DFactory->CreatePathGeometry(&pLineGeom);

    if (pFillGeom && pLineGeom) {
        ID2D1GeometrySink* fillSink = NULL;
        ID2D1GeometrySink* lineSink = NULL;
        pFillGeom->Open(&fillSink);
        pLineGeom->Open(&lineSink);

        auto pointAt = [&](size_t i) -> D2D1_POINT_2F {
            float x = area.left + (float)i / (float)(n - 1) * w;
            double v = history[i];
            float t = (float)((v - minV) / (maxV - minV));
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float y = area.bottom - t * h;
            return D2D1::Point2F(x, y);
        };

        D2D1_POINT_2F first = pointAt(0);
        fillSink->BeginFigure(D2D1::Point2F(first.x, area.bottom), D2D1_FIGURE_BEGIN_FILLED);
        fillSink->AddLine(first);
        lineSink->BeginFigure(first, D2D1_FIGURE_BEGIN_HOLLOW);

        for (size_t i = 1; i < n; i++) {
            D2D1_POINT_2F p = pointAt(i);
            fillSink->AddLine(p);
            lineSink->AddLine(p);
        }
        D2D1_POINT_2F last = pointAt(n - 1);
        fillSink->AddLine(D2D1::Point2F(last.x, area.bottom));
        fillSink->EndFigure(D2D1_FIGURE_END_CLOSED);
        lineSink->EndFigure(D2D1_FIGURE_END_OPEN);

        fillSink->Close();
        lineSink->Close();
        fillSink->Release();
        lineSink->Release();

        fill->SetStartPoint(D2D1::Point2F(0, area.top));
        fill->SetEndPoint(D2D1::Point2F(0, area.bottom));

        g_pRenderTarget->FillGeometry(pFillGeom, fill);
        g_pRenderTarget->DrawGeometry(pLineGeom, stroke, 2.0f);
    }
    SafeRelease(&pFillGeom);
    SafeRelease(&pLineGeom);
}

void DrawBlock(float yOffset, const wchar_t* title, const wchar_t* titleVal, const wchar_t* temp, 
               double usage, const wchar_t* rpm, const std::deque<double>& history, 
               ID2D1LinearGradientBrush* fill, ID2D1SolidColorBrush* stroke, ID2D1Bitmap* logo,
               ID2D1SolidColorBrush* tempBrush) {
                   
    D2D1_SIZE_F rtSize = g_pRenderTarget->GetSize();
    const float MARGIN_X = 20.0f;
    float innerW = rtSize.width - MARGIN_X * 2.0f;

    float blockHeight = (g_isCompactMode && !g_isAnimating) ? 35.0f : 110.0f;
    // Background panel for block
    D2D1_ROUNDED_RECT block = D2D1::RoundedRect(
        D2D1::RectF(MARGIN_X - 10, yOffset - 10, MARGIN_X + innerW + 10, yOffset + blockHeight), 10.0f, 10.0f
    );

    // Icon
    D2D1_RECT_F iconRect = D2D1::RectF(MARGIN_X, yOffset, MARGIN_X + 20.0f, yOffset + 20.0f);
    if (logo) {
        g_pRenderTarget->DrawBitmap(logo, iconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        g_pRenderTarget->DrawText(L"\u25A3", 1, g_pFormatHeader, &iconRect, g_pTextWhiteBrush);
    }
    
    // Title
    std::wstring fullTitle = (g_isCompactMode && !g_isAnimating) ? std::wstring(title) : std::wstring(title) + L": " + titleVal;
    D2D1_RECT_F titleRect = D2D1::RectF(MARGIN_X + 24.0f, yOffset, MARGIN_X + innerW - 60.0f, yOffset + 20.0f);
    g_pRenderTarget->DrawText(fullTitle.c_str(), (UINT32)fullTitle.length(), g_pFormatHeaderHardware ? g_pFormatHeaderHardware : g_pFormatHeader, &titleRect, g_pTextWhiteBrush);

    // Temp
    if (temp) {
        D2D1_RECT_F tempRect = D2D1::RectF(MARGIN_X + innerW - 50.0f, yOffset, MARGIN_X + innerW, yOffset + 20.0f);
        g_pRenderTarget->DrawText(temp, (UINT32)wcslen(temp), g_pFormatHeader, &tempRect, tempBrush ? tempBrush : stroke);
    }
    
    if (g_isCompactMode && !g_isAnimating) {
        wchar_t utilStr[32];
        swprintf_s(utilStr, 32, L"Usage: %.0f%%", usage);
        D2D1_RECT_F utilRect = D2D1::RectF(MARGIN_X + innerW - 120.0f, yOffset + 3.0f, MARGIN_X + innerW - 55.0f, yOffset + 20.0f);
        g_pRenderTarget->DrawText(utilStr, (UINT32)wcslen(utilStr), g_pFormatSub, &utilRect, g_pTextMutedBrush);
        return;
    }

    // Sub labels (Utilization & RPM)
    float subY = yOffset + 30.0f;
    D2D1_RECT_F utilLabelRect = D2D1::RectF(MARGIN_X, subY, MARGIN_X + 60.0f, subY + 20.0f);
    g_pRenderTarget->DrawText(L"Usage:", 6, g_pFormatSub, &utilLabelRect, g_pTextMutedBrush);

    wchar_t utilStr[32];
    swprintf_s(utilStr, 32, L"%.0f%%", usage);
    D2D1_RECT_F utilValRect = D2D1::RectF(MARGIN_X + 50.0f, subY, MARGIN_X + 100.0f, subY + 20.0f);
    g_pRenderTarget->DrawText(utilStr, (UINT32)wcslen(utilStr), g_pFormatSub, &utilValRect, g_pTextWhiteBrush);

    if (rpm) {
        D2D1_RECT_F rpmValRect = D2D1::RectF(MARGIN_X + innerW - 100.0f, subY, MARGIN_X + innerW, subY + 20.0f);
        g_pRenderTarget->DrawText(rpm, (UINT32)wcslen(rpm), g_pFormatSubRight ? g_pFormatSubRight : g_pFormatSub, &rpmValRect, g_pTextWhiteBrush);
    }

    // Sparkline
    D2D1_RECT_F sparkArea = D2D1::RectF(MARGIN_X, subY + 30.0f, MARGIN_X + innerW, subY + 70.0f);
    DrawSparkline(sparkArea, history, fill, stroke);
}

void OnPaint() {
    HRESULT hr = CreateDeviceResources();
    if (SUCCEEDED(hr)) {
        g_pRenderTarget->BeginDraw();
        g_pRenderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        g_pRenderTarget->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

        D2D1_SIZE_F rtSize = g_pRenderTarget->GetSize();
        D2D1_RECT_F card = D2D1::RectF(0.0f, 0.0f, rtSize.width, rtSize.height);
        g_pRenderTarget->FillRectangle(&card, g_pCardBrush);

        const float MARGIN_X = 20.0f;

        // Handle (drag area)
        float handleW = 60.0f;
        float handleH = g_isHandleHovered ? 6.0f : 4.0f; // "go bold" -> thicker
        float handleX = (rtSize.width - handleW) / 2.0f;
        float handleY = 6.0f;
        D2D1_ROUNDED_RECT handleRect = D2D1::RoundedRect(D2D1::RectF(handleX, handleY, handleX + handleW, handleY + handleH), handleH / 2.0f, handleH / 2.0f);
        if (g_pHandleBrush) {
            g_pHandleBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, g_isHandleHovered ? 0.6f : 0.2f));
            g_pRenderTarget->FillRoundedRectangle(&handleRect, g_pHandleBrush);
        }

        // Title: Resource Monitor
        D2D1_RECT_F titleRect = D2D1::RectF(MARGIN_X, 16.0f, rtSize.width - 40.0f, 38.0f);
        g_pRenderTarget->DrawText(L"Resource Monitor", 16, g_pFormatTitle ? g_pFormatTitle : g_pFormatHeader, &titleRect, g_pTextWhiteBrush);

        // Draw Close Button (Cross ✕) - Centered 32x32 hit target + Hover highlight pill
        D2D1_RECT_F closeRect = D2D1::RectF(rtSize.width - 44.0f, 6.0f, rtSize.width - 12.0f, 38.0f);
        if (g_isCloseHovered) {
            D2D1_ROUNDED_RECT closeBg = D2D1::RoundedRect(closeRect, 6.0f, 6.0f);
            if (g_pHoverBgBrush) {
                g_pRenderTarget->FillRoundedRectangle(&closeBg, g_pHoverBgBrush);
            }
        }

        IDWriteTextFormat* closeFmt = g_isCloseHovered ? g_pFormatCloseBold : g_pFormatCloseNormal;
        ID2D1SolidColorBrush* closeBrush = g_isCloseHovered ? g_pTextWhiteBrush : g_pTextMutedBrush;
        g_pRenderTarget->DrawText(L"\u2715", 1, closeFmt ? closeFmt : g_pFormatHeader, &closeRect, closeBrush);

        // Draw Toggle Button
        D2D1_RECT_F toggleRect = D2D1::RectF(rtSize.width - 80.0f, 6.0f, rtSize.width - 48.0f, 38.0f);
        if (g_isToggleHovered) {
            D2D1_ROUNDED_RECT toggleBg = D2D1::RoundedRect(toggleRect, 6.0f, 6.0f);
            if (g_pHoverBgBrush) {
                g_pRenderTarget->FillRoundedRectangle(&toggleBg, g_pHoverBgBrush);
            }
        }
        if (g_pExpandLogo) {
            float cx = toggleRect.left + (toggleRect.right - toggleRect.left) / 2.0f;
            float cy = toggleRect.top + (toggleRect.bottom - toggleRect.top) / 2.0f;
            
            float maxH = 430.0f;
            float minH = 120.0f;
            float progress = (g_currentHeight - minH) / (maxH - minH);
            if (progress < 0.0f) progress = 0.0f;
            if (progress > 1.0f) progress = 1.0f;
            float angle = progress * -180.0f;
            
            g_pRenderTarget->SetTransform(D2D1::Matrix3x2F::Rotation(angle, D2D1::Point2F(cx, cy)));
            float iconSize = 16.0f;
            D2D1_RECT_F destRect = D2D1::RectF(cx - iconSize/2, cy - iconSize/2, cx + iconSize/2, cy + iconSize/2);
            float opacity = g_isToggleHovered ? 1.0f : 0.6f;
            g_pRenderTarget->DrawBitmap(g_pExpandLogo, destRect, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            g_pRenderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        } else {
            IDWriteTextFormat* toggleFmt = g_isToggleHovered ? g_pFormatCloseBold : g_pFormatCloseNormal;
            ID2D1SolidColorBrush* toggleBrush = g_isToggleHovered ? g_pTextWhiteBrush : g_pTextMutedBrush;
            const wchar_t* toggleIcon = g_isCompactMode ? L"\u25BC" : L"\u25B2";
            g_pRenderTarget->DrawText(toggleIcon, 1, toggleFmt ? toggleFmt : g_pFormatHeader, &toggleRect, toggleBrush);
        }

        float y = 42.0f;

        // Top Divider below Title
        g_pRenderTarget->DrawLine(D2D1::Point2F(MARGIN_X, y), D2D1::Point2F(rtSize.width - MARGIN_X, y), g_pBorderBrush, 1.0f);
        y += 10.0f;

        // CPU Block
        wchar_t cpuTempStr[32] = L"--\u00B0C";
        if (g_cpuTemp > 0) swprintf_s(cpuTempStr, 32, L"%u\u00B0C", g_cpuTemp);
        wchar_t cpuFanBuf[32];
        swprintf_s(cpuFanBuf, 32, (g_cpuFan > 100 || g_cpuFan == 0) ? L"%u RPM" : L"%u%% Fan", g_cpuFan);
        wchar_t* cpuFanStr = cpuFanBuf;

        DrawBlock(y, L"CPU", g_cpuName.c_str(), cpuTempStr, g_cpuUsage, cpuFanStr, g_cpuHistory, g_pSparkCpuBrush, g_pSparkCpuStroke, g_pCpuLogo, GetTempSeverityBrush(g_cpuTemp, g_pSparkCpuStroke));
        y += (g_isCompactMode && !g_isAnimating) ? 35.0f : 115.0f;

        // GPU Block
        if (g_pSelectedGpu) {
            wchar_t tempStr[32] = L"--\u00B0C";
            wchar_t* fanStr = NULL;
            
            // Mirror CPU temp for integrated GPU ONLY if no specific iGPU temp returned
            if (!g_pSelectedGpu->isDedicated && g_pSelectedGpu->temp == 0 && g_cpuTemp > 0) {
                g_pSelectedGpu->temp = g_cpuTemp;
            }
            
            if (g_pSelectedGpu->temp > 0) {
                swprintf_s(tempStr, 32, L"%u\u00B0C", g_pSelectedGpu->temp);
            }
            
            wchar_t fanBuf[32];
            swprintf_s(fanBuf, 32, (g_pSelectedGpu->fan > 100 || g_pSelectedGpu->fan == 0) ? L"%u RPM" : L"%u%% Fan", g_pSelectedGpu->fan);
            fanStr = fanBuf;
            
            DrawBlock(y, L"GPU", g_pSelectedGpu->name.c_str(), tempStr, g_pSelectedGpu->usage, fanStr, g_pSelectedGpu->history, g_pSparkGpuBrush, g_pSparkGpuStroke, g_pGpuLogo, GetTempSeverityBrush(g_pSelectedGpu->temp, g_pSparkGpuStroke));
        }
        
        if (g_isCompactMode && !g_isAnimating) {
            hr = g_pRenderTarget->EndDraw();
            if (hr == D2DERR_RECREATE_TARGET) {
                DiscardDeviceResources();
            }
            return;
        }

        y += 120.0f;

        // Divider
        g_pRenderTarget->DrawLine(D2D1::Point2F(MARGIN_X, y), D2D1::Point2F(rtSize.width - MARGIN_X, y), g_pBorderBrush, 1.0f);
        y += 5.0f;

        // RAM Section
        D2D1_RECT_F ramIconRect = D2D1::RectF(MARGIN_X - 2.0f, y, MARGIN_X + 22.0f, y + 24.0f);
        if (g_pRamLogo) {
            g_pRenderTarget->DrawBitmap(g_pRamLogo, ramIconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            g_pRenderTarget->DrawText(L"\u25A4", 1, g_pFormatSub, &ramIconRect, g_pTextWhiteBrush);
        }
        
        // Title: RAM: System Memory
        float innerW = rtSize.width - MARGIN_X * 2.0f;
        D2D1_RECT_F ramTitleRect = D2D1::RectF(MARGIN_X + 24.0f, y, MARGIN_X + innerW - 20.0f, y + 20.0f);
        g_pRenderTarget->DrawText(L"RAM: System Memory", 18, g_pFormatHeaderHardware ? g_pFormatHeaderHardware : g_pFormatHeader, &ramTitleRect, g_pTextWhiteBrush);

        // Usage Label & Value
        float ramSubY = y + 26.0f;
        D2D1_RECT_F utilLabelRect = D2D1::RectF(MARGIN_X, ramSubY, MARGIN_X + 60.0f, ramSubY + 20.0f);
        g_pRenderTarget->DrawText(L"Usage:", 6, g_pFormatSub, &utilLabelRect, g_pTextMutedBrush);

        wchar_t utilStr[32];
        swprintf_s(utilStr, 32, L"%.0f%%", g_ramUsage);
        D2D1_RECT_F utilValRect = D2D1::RectF(MARGIN_X + 50.0f, ramSubY, MARGIN_X + 100.0f, ramSubY + 20.0f);
        g_pRenderTarget->DrawText(utilStr, (UINT32)wcslen(utilStr), g_pFormatSub, &utilValRect, g_pTextWhiteBrush);

        // Used GB (Top Right)
        wchar_t ramUsedStr[32];
        swprintf_s(ramUsedStr, 32, L"%.1f GB used", g_ramUsedGB);
        D2D1_RECT_F ramUsedRect = D2D1::RectF(MARGIN_X + innerW - 150.0f, y, MARGIN_X + innerW, y + 20.0f);
        g_pRenderTarget->DrawText(ramUsedStr, (UINT32)wcslen(ramUsedStr), g_pFormatHeaderRight ? g_pFormatHeaderRight : g_pFormatHeaderHardware, &ramUsedRect, g_pProgressFgBrush);

        // Total GB (Bottom Right)
        wchar_t ramTotalStr[32];
        swprintf_s(ramTotalStr, 32, L"%.1f GB total", g_ramTotalGB);
        D2D1_RECT_F ramTotalRect = D2D1::RectF(MARGIN_X + innerW - 150.0f, ramSubY, MARGIN_X + innerW, ramSubY + 20.0f);
        g_pRenderTarget->DrawText(ramTotalStr, (UINT32)wcslen(ramTotalStr), g_pFormatSubRight ? g_pFormatSubRight : g_pFormatSub, &ramTotalRect, g_pTextMutedBrush);
        
        y += 52.0f;

        // RAM Progress Bar
        float barH = 2.0f;
        D2D1_ROUNDED_RECT barBg = D2D1::RoundedRect(D2D1::RectF(MARGIN_X, y, rtSize.width - MARGIN_X, y + barH), barH/2, barH/2);
        if (g_pFaintGrayBrush) {
            g_pRenderTarget->FillRoundedRectangle(&barBg, g_pFaintGrayBrush);
        }
        
        float fgW = (rtSize.width - MARGIN_X * 2.0f) * (float)(g_ramUsage / 100.0);
        if (fgW < barH) fgW = barH;
        D2D1_ROUNDED_RECT barFg = D2D1::RoundedRect(D2D1::RectF(MARGIN_X, y, MARGIN_X + fgW, y + barH), barH/2, barH/2);
        g_pRenderTarget->FillRoundedRectangle(&barFg, g_pProgressFgBrush);

        y += 10.0f;

        // Divider (separating RAM and Wi-Fi/Battery)
        g_pRenderTarget->DrawLine(D2D1::Point2F(MARGIN_X, y), D2D1::Point2F(rtSize.width - MARGIN_X, y), g_pBorderBrush, 1.0f);
        y += 4.0f;

        // Store current y position for side-by-side layout
        float startY = y;
        float divX = rtSize.width * 0.55f;

        // ---- Network Section (Left Half) ----
        wchar_t netStr[32];
        
        std::wstring netTitle = L"Wi-fi: " + g_wifiName;
        D2D1_RECT_F netTitleRect = D2D1::RectF(MARGIN_X, startY, divX, startY + 20.0f);
        g_pRenderTarget->DrawText(netTitle.c_str(), (UINT32)netTitle.length(), g_pFormatSub, &netTitleRect, g_pTextMutedBrush);

        float subY = startY + 27.0f;
        
        // Download
        D2D1_RECT_F dlIconRect = D2D1::RectF(MARGIN_X, subY, MARGIN_X + 16.0f, subY + 16.0f);
        if (g_pDownloadLogo) {
            g_pRenderTarget->DrawBitmap(g_pDownloadLogo, dlIconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            g_pRenderTarget->DrawText(L"\u2193", 1, g_pFormatSub, &dlIconRect, g_pDownloadBrush);
        }
        FormatNetworkSpeed(g_netDown, netStr, 32);
        D2D1_RECT_F dlValRect = D2D1::RectF(MARGIN_X + 20.0f, subY - 2.0f, MARGIN_X + 70.0f, subY + 18.0f);
        g_pRenderTarget->DrawText(netStr, (UINT32)wcslen(netStr), g_pFormatSub, &dlValRect, g_pTextWhiteBrush);

        // Upload
        float upX = MARGIN_X + 76.0f;
        D2D1_RECT_F ulIconRect = D2D1::RectF(upX, subY, upX + 16.0f, subY + 16.0f);
        if (g_pUploadLogo) {
            g_pRenderTarget->DrawBitmap(g_pUploadLogo, ulIconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            g_pRenderTarget->DrawText(L"\u2191", 1, g_pFormatSub, &ulIconRect, g_pUploadBrush);
        }
        FormatNetworkSpeed(g_netUp, netStr, 32);
        D2D1_RECT_F ulValRect = D2D1::RectF(upX + 20.0f, subY - 2.0f, divX, subY + 18.0f);
        g_pRenderTarget->DrawText(netStr, (UINT32)wcslen(netStr), g_pFormatSub, &ulValRect, g_pTextWhiteBrush);

        // Vertical Divider
        g_pRenderTarget->DrawLine(D2D1::Point2F(divX, startY + 5.0f), D2D1::Point2F(divX, startY + 45.0f), g_pBorderBrush, 1.0f);

        // ---- Battery Section (Right Half) ----
        if (g_hasBattery) {
            float batX = divX + 10.0f;
            float batY = startY;

            // Battery Title
            D2D1_RECT_F batTitleRect = D2D1::RectF(batX, batY, rtSize.width - MARGIN_X, batY + 20.0f);
            g_pRenderTarget->DrawText(L"Battery", 7, g_pFormatSub, &batTitleRect, g_pTextMutedBrush);
            
            // Battery Icon drawing
            float iconX = batX;
            float iconY = batY + 23.0f;
            D2D1_RECT_F batIconRect = D2D1::RectF(iconX, iconY, iconX + 24.0f, iconY + 24.0f);
            
            ID2D1Bitmap* pBatLogo = NULL;
            const wchar_t* statusText = L"";

            bool isSmartCharged = (g_acStatus == 1 && g_isCharging == 0 && g_batteryPercent >= 75 && g_batteryPercent <= 85);
            
            if (isSmartCharged) {
                pBatLogo = g_pSmartChargedLogo;
                statusText = L"Smart Charged";
            } else {
                statusText = g_isCharging ? L"Charging" : (g_acStatus == 1 ? L"Plugged In" : L"On Battery");
                if (g_isCharging) {
                    pBatLogo = g_pBatteryChargingLogo;
                } else if (g_batteryPercent <= 10) {
                    pBatLogo = g_pBatteryEmptyLogo;
                } else if (g_batteryPercent <= 35) {
                    pBatLogo = g_pBatteryOneQuarterLogo;
                } else if (g_batteryPercent <= 65) {
                    pBatLogo = g_pBatteryHalfLogo;
                } else if (g_batteryPercent <= 85) {
                    pBatLogo = g_pBatteryThreeQuartersLogo;
                } else {
                    pBatLogo = g_pBatteryFullLogo;
                }
            }

            if (pBatLogo) {
                g_pRenderTarget->DrawBitmap(pBatLogo, batIconRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }

            // Battery Percentage & Status text
            wchar_t batStr[32];
            swprintf_s(batStr, 32, L"%d%%", g_batteryPercent);
            D2D1_RECT_F pctRect = D2D1::RectF(iconX + 26.0f, iconY - 4.0f, rtSize.width - MARGIN_X, iconY + 14.0f);
            g_pRenderTarget->DrawText(batStr, (UINT32)wcslen(batStr), g_pFormatHeader, &pctRect, g_pTextWhiteBrush);
            
            D2D1_RECT_F statRect = D2D1::RectF(iconX + 26.0f, iconY + 12.0f, rtSize.width - MARGIN_X, iconY + 27.0f);
            
            // Use a smaller text format if available, otherwise reuse Sub
            g_pRenderTarget->DrawText(statusText, (UINT32)wcslen(statusText), g_pFormatSub, &statRect, g_pTextMutedBrush);
        }

        hr = g_pRenderTarget->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            DiscardDeviceResources();
        }
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
        case WM_NCHITTEST: {
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            if (!g_isTrackingMouse) {
                TRACKMOUSEEVENT tme = { sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                g_isTrackingMouse = true;
            }
            float dipX = (float)(short)LOWORD(lParam) / g_dpiScale;
            float dipY = (float)(short)HIWORD(lParam) / g_dpiScale;
            
            float targetW = 320.0f;
            if (g_pRenderTarget) {
                D2D1_SIZE_F s = g_pRenderTarget->GetSize();
                targetW = s.width;
            }
            
            bool hoveredClose = (dipX >= targetW - 44.0f && dipX <= targetW - 12.0f && dipY >= 6.0f && dipY <= 38.0f);
            bool hoveredToggle = (dipX >= targetW - 80.0f && dipX <= targetW - 48.0f && dipY >= 6.0f && dipY <= 38.0f);
            
            float handleW = 60.0f;
            float handleX = (targetW - handleW) / 2.0f;
            bool hoveredHandle = (dipX >= handleX - 20.0f && dipX <= handleX + handleW + 20.0f && dipY <= 20.0f);
            
            if (hoveredClose != g_isCloseHovered || hoveredHandle != g_isHandleHovered || hoveredToggle != g_isToggleHovered) {
                g_isCloseHovered = hoveredClose;
                g_isHandleHovered = hoveredHandle;
                g_isToggleHovered = hoveredToggle;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE: {
            g_isTrackingMouse = false;
            if (g_isCloseHovered || g_isHandleHovered || g_isToggleHovered) {
                g_isCloseHovered = false;
                g_isHandleHovered = false;
                g_isToggleHovered = false;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float dipX = (float)(short)LOWORD(lParam) / g_dpiScale;
            float dipY = (float)(short)HIWORD(lParam) / g_dpiScale;
            
            float targetW = 320.0f;
            if (g_pRenderTarget) {
                D2D1_SIZE_F s = g_pRenderTarget->GetSize();
                targetW = s.width;
            }
            
            if (dipX >= targetW - 44.0f && dipX <= targetW - 12.0f && dipY >= 6.0f && dipY <= 38.0f) {
                DestroyWindow(hwnd);
            } else if (dipX >= targetW - 80.0f && dipX <= targetW - 48.0f && dipY >= 6.0f && dipY <= 38.0f) {
                g_isCompactMode = !g_isCompactMode;
                g_targetHeight = g_isCompactMode ? 120.0f : 430.0f;
                g_isAnimating = true;
                SetTimer(hwnd, 2, 16, NULL);
            } else {
                float handleW = 60.0f;
                float handleX = (targetW - handleW) / 2.0f;
                if (dipX >= handleX - 20.0f && dipX <= handleX + handleW + 20.0f && dipY <= 20.0f) {
                    ReleaseCapture();
                    SendMessage(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                }
            }
            return 0;
        }
        case WM_CREATE:
            g_cpuName = GetCPUName();
            SetTimer(hwnd, 1, 1000, NULL);
            InitNVML();
            InitWMI();
            InitLenovoWMI();
            InitLenovoFanMethodWMI();
            InitADL();
            GetSystemTimes(&g_prevSysIdle, &g_prevSysKernel, &g_prevSysUser);
            EnumerateGPUs();
            InitPerfCounters();
            CalculateResourceUsage();
            return 0;

        case WM_TIMER:
            if (wParam == 1) {
                CalculateResourceUsage();
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (wParam == 2) {
                // Animation timer
                if (abs(g_currentHeight - g_targetHeight) < 1.0f) {
                    g_currentHeight = g_targetHeight;
                    g_isAnimating = false;
                    KillTimer(hwnd, 2);
                } else {
                    g_currentHeight += (g_targetHeight - g_currentHeight) * 0.3f;
                }
                int newHeight = (int)(g_currentHeight * g_dpiScale);
                SetWindowPos(hwnd, NULL, 0, 0, (int)(320 * g_dpiScale), newHeight, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_PAINT:
            OnPaint();
            ValidateRect(hwnd, NULL);
            return 0;
            
        case WM_SIZE: {
            if (g_pRenderTarget) {
                UINT width = LOWORD(lParam);
                UINT height = HIWORD(lParam);
                g_pRenderTarget->Resize(D2D1::SizeU(width, height));
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_NCCALCSIZE:
            if (wParam == TRUE) return 0;
            break;

        case WM_DESTROY:
            ShutdownPerfCounters();
            SafeRelease(&g_pSvc);
            SafeRelease(&g_pLoc);
            SafeRelease(&g_pLenovoInParamsDef);
            SafeRelease(&g_pLenovoFanInParamsDef_Speed);
            SafeRelease(&g_pLenovoFanInParamsDef_Temp);
            
            if (g_adlContext && g_pADL2_Main_Control_Destroy) {
                g_pADL2_Main_Control_Destroy(g_adlContext);
            }
            if (g_hAdl) {
                FreeLibrary(g_hAdl);
                g_hAdl = NULL;
            }
            if (g_hNvml) {
                if (pnvmlShutdown) {
                    pnvmlShutdown();
                }
                FreeLibrary(g_hNvml);
                g_hNvml = NULL;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    HWND p = FindWindowEx(hwnd, NULL, L"SHELLDLL_DefView", NULL);
    if (p != NULL) {
        HWND* ret = (HWND*)lParam;
        *ret = FindWindowEx(NULL, hwnd, L"WorkerW", NULL);
    }
    return TRUE;
}

HWND GetDesktopWindowHandle() {
    HWND progman = FindWindow(L"Progman", NULL);
    SendMessageTimeout(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, nullptr);
    HWND workerw = NULL;
    EnumWindows(EnumWindowsProc, (LPARAM)&workerw);
    return workerw ? workerw : progman;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR pCmdLine, int nCmdShow) {
    wchar_t exePath[MAX_PATH];
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH)) {
        wchar_t* lastSlash = wcsrchr(exePath, L'\\');
        if (lastSlash) {
            *lastSlash = L'\0';
            SetCurrentDirectoryW(exePath);
        }
    }

    CoInitialize(NULL);
    CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_pWICFactory));
    
    SetProcessDPIAware();
    HDC screenDC = GetDC(NULL);
    int dpi = GetDeviceCaps(screenDC, LOGPIXELSX);
    ReleaseDC(NULL, screenDC);
    g_dpiScale = dpi / 96.0f;
    float dpiScale = g_dpiScale;

    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_pD2DFactory);
    if (FAILED(hr)) return -1;

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_pDWriteFactory));
    if (FAILED(hr)) return -1;

    g_pDWriteFactory->CreateTextFormat(L"Segoe UI Semibold", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &g_pFormatHeader);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI Semibold", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &g_pFormatHeaderHardware);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", &g_pFormatSub);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"en-us", &g_pFormatLarge);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &g_pFormatCloseNormal);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI Semibold", NULL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &g_pFormatCloseBold);
    
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI Semibold", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"en-us", &g_pFormatHeaderRight);
    g_pDWriteFactory->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", &g_pFormatSubRight);

    if (g_pFormatTitle) { g_pFormatTitle->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); g_pFormatTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    if (g_pFormatCloseNormal) { g_pFormatCloseNormal->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); g_pFormatCloseNormal->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    if (g_pFormatCloseBold) { g_pFormatCloseBold->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); g_pFormatCloseBold->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    if (g_pFormatHeaderRight) { g_pFormatHeaderRight->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); g_pFormatHeaderRight->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    if (g_pFormatSubRight) { g_pFormatSubRight->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); g_pFormatSubRight->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }

    if (g_pFormatHeader) { g_pFormatHeader->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); g_pFormatHeader->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
    if (g_pFormatHeaderHardware) {
        g_pFormatHeaderHardware->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        g_pFormatHeaderHardware->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        IDWriteInlineObject* trimmingSign = NULL;
        if (SUCCEEDED(g_pDWriteFactory->CreateEllipsisTrimmingSign(g_pFormatHeaderHardware, &trimmingSign))) {
            DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            g_pFormatHeaderHardware->SetTrimming(&trimming, trimmingSign);
            trimmingSign->Release();
        }
    }
    if (g_pFormatSub) { 
        g_pFormatSub->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); 
        g_pFormatSub->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); 
        g_pFormatSub->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    if (g_pFormatSubRight) {
        g_pFormatSubRight->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    if (g_pFormatLarge) { g_pFormatLarge->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); g_pFormatLarge->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }

    const wchar_t CLASS_NAME[] = L"LiquidGlassWidget";
    WNDCLASS wc = { };
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
    if (!RegisterClass(&wc)) return -1;

    HWND desktopBg = GetDesktopWindowHandle();

    // Adjusted window size for vertical layout, now scaled for high-DPI displays
    g_hwnd = CreateWindowEx(
        WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        CLASS_NAME, L"Widget",
        WS_POPUP,
        GetSystemMetrics(SM_CXSCREEN) - (int)(340 * dpiScale), 20, 
        (int)(320 * dpiScale), (int)(430 * dpiScale),
        desktopBg, NULL, hInstance, NULL
    );
    if (g_hwnd == NULL) return 0;

    int cornerPreference = DWMWCP_ROUND;
    DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPreference, sizeof(cornerPreference));
    
    int dark = 1;
    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark));

    int borderColor = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(g_hwnd, 34, &borderColor, sizeof(borderColor)); // 34 = DWMWA_BORDER_COLOR

    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(g_hwnd, &margins);

    SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
    ShowWindow(g_hwnd, SW_SHOWNA);

    MSG msg = { };
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    DiscardDeviceResources();
    SafeRelease(&g_pWICFactory);
    CoUninitialize();
    SafeRelease(&g_pFormatHeader);
    SafeRelease(&g_pFormatHeaderHardware);
    SafeRelease(&g_pFormatSub);
    SafeRelease(&g_pFormatLarge);
    SafeRelease(&g_pFormatTitle);
    SafeRelease(&g_pFormatCloseBold);
    SafeRelease(&g_pFormatHeaderRight);
    SafeRelease(&g_pFormatSubRight);
    SafeRelease(&g_pDWriteFactory);
    SafeRelease(&g_pD2DFactory);
    return 0;
}

int main() {
    return WinMain(GetModuleHandle(NULL), NULL, GetCommandLineA(), SW_SHOWNA);
}
