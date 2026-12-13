// NativeWall — нативный движок живых обоев (Direct3D 11 + Direct2D).
// Обои лежат в wallpapers\<id>\ и бывают двух типов:
//   Type=dll    — плагин на C/C++ (см. sdk\nativewall.h)
//   Type=shader — пиксельный шейдер HLSL, компилируется при загрузке
// Окно настроек — отдельная программа на WinUI 3 (settings\NativeWall.Settings.exe):
// она запускается только по требованию и общается с движком через WM_COPYDATA (см. app.h).

#include "app.h"
#include "../sdk/nativewall.h"
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <wtsapi32.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cwchar>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using Microsoft::WRL::ComPtr;

HINSTANCE g_inst;
HWND g_ctl;
General g_gen;
std::vector<WallpaperInfo> g_wallpapers;
bool g_userPaused;
std::wstring g_settingsIni, g_wallDir, g_adapterName = L"—", g_lastError;

static std::wstring g_exeDir, g_dataDir, g_logPath, g_tempDir;

enum : UINT_PTR { TIMER_FRAME = 1, TIMER_REBUILD, TIMER_POLL, TIMER_OCCLUSION, TIMER_HOTRELOAD };

static void NotifyStateChanged();
static void UiSendState(bool wallpapersChanged);
static void ShowSettings();
static void SetUserPaused(bool paused);
static HWND g_ui;             // окно настроек (другой процесс), подписанное на состояние
static HANDLE g_uiProc;        // процесс настроек, запущенный движком
static unsigned g_loadGen;     // счётчик загрузок обоев: по нему окно настроек перечитывает параметры

// ================================================================ utils
void Log(const wchar_t* fmt, ...) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath.c_str(), L"a, ccs=UTF-8") || !f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fwprintf(f, L"[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list a; va_start(a, fmt); vfwprintf(f, fmt, a); va_end(a);
    fwprintf(f, L"\n");
    fclose(f);
}

static std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    return s.substr(a, s.find_last_not_of(L" \t\r\n") - a + 1);
}

static std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> r;
    for (size_t st = 0;;) {
        size_t p = s.find(sep, st);
        r.push_back(Trim(s.substr(st, p == std::wstring::npos ? std::wstring::npos : p - st)));
        if (p == std::wstring::npos) break;
        st = p + 1;
    }
    return r;
}

static bool ReadBytes(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    out.resize((size_t)sz.QuadPart);
    DWORD rd = 0;
    BOOL ok = out.empty() || ReadFile(h, &out[0], (DWORD)out.size(), &rd, nullptr);
    CloseHandle(h);
    out.resize(rd);
    return ok != FALSE;
}

static std::wstring DecodeText(const std::string& b) {
    if (b.size() >= 2 && (unsigned char)b[0] == 0xFF && (unsigned char)b[1] == 0xFE)
        return std::wstring((const wchar_t*)(b.data() + 2), (b.size() - 2) / 2);
    size_t off = (b.size() >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) ? 3 : 0;
    int n = MultiByteToWideChar(CP_UTF8, 0, b.data() + off, (int)(b.size() - off), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, b.data() + off, (int)(b.size() - off), &w[0], n);
    return w;
}

static std::string ToUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

using IniSection = std::vector<std::pair<std::wstring, std::wstring>>;
using Ini = std::vector<std::pair<std::wstring, IniSection>>;

// Свой разбор INI: wallpaper.ini пишут в UTF-8, а GetPrivateProfileString его не понимает.
static Ini ParseIni(const std::wstring& text) {
    Ini ini;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find(L'\n', pos);
        std::wstring line = Trim(text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos));
        pos = e == std::wstring::npos ? text.size() + 1 : e + 1;
        if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
        if (line[0] == L'[' && line.back() == L']') { ini.push_back({Trim(line.substr(1, line.size() - 2)), {}}); continue; }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos || ini.empty()) continue;
        ini.back().second.push_back({Trim(line.substr(0, eq)), Trim(line.substr(eq + 1))});
    }
    return ini;
}

static const IniSection* IniSec(const Ini& ini, const wchar_t* name) {
    for (auto& s : ini) if (!_wcsicmp(s.first.c_str(), name)) return &s.second;
    return nullptr;
}

static std::wstring IniGet(const Ini& ini, const wchar_t* sec, const wchar_t* key, const std::wstring& def) {
    if (auto* s = IniSec(ini, sec))
        for (auto& kv : *s) if (!_wcsicmp(kv.first.c_str(), key)) return kv.second;
    return def;
}

// ================================================================ settings
void ScanWallpapers() {
    g_wallpapers.clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_wallDir + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        WallpaperInfo w;
        w.id = fd.cFileName;
        w.folder = g_wallDir + w.id + L"\\";
        std::string raw;
        if (!ReadBytes(w.folder + L"wallpaper.ini", raw)) continue;
        Ini ini = ParseIni(DecodeText(raw));
        w.name   = IniGet(ini, L"Wallpaper", L"Name", w.id);
        w.author = IniGet(ini, L"Wallpaper", L"Author", L"");
        w.desc   = IniGet(ini, L"Wallpaper", L"Description", L"");
        w.type   = IniGet(ini, L"Wallpaper", L"Type", L"shader");
        w.module = IniGet(ini, L"Wallpaper", L"Module", w.id + L".dll");
        w.shader = IniGet(ini, L"Wallpaper", L"Shader", L"main.hlsl");
        if (auto* ps = IniSec(ini, L"Params")) {
            for (auto& kv : *ps) {
                auto parts = Split(kv.second, L'|');
                if (parts.size() < 3) continue;
                Param p;
                p.key = kv.first; p.type = parts[0]; p.label = parts[1]; p.def = parts[2];
                if (p.type == L"choice") { if (parts.size() > 3) p.options = Split(parts[3], L';'); }
                else if (parts.size() > 4) { p.minV = _wtof(parts[3].c_str()); p.maxV = _wtof(parts[4].c_str()); p.ranged = true; }
                w.params.push_back(p);
            }
        }
        g_wallpapers.push_back(w);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_wallpapers.begin(), g_wallpapers.end(),
              [](const WallpaperInfo& a, const WallpaperInfo& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
}

const WallpaperInfo* FindWallpaper(const std::wstring& id) {
    for (auto& w : g_wallpapers) if (!_wcsicmp(w.id.c_str(), id.c_str())) return &w;
    return nullptr;
}

std::wstring GetParamValue(const WallpaperInfo& w, const Param& p) {
    wchar_t b[1024];
    GetPrivateProfileStringW((L"wp." + w.id).c_str(), p.key.c_str(), p.def.c_str(), b, 1024, g_settingsIni.c_str());
    return b;
}

static void EnsureUnicodeIni(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w; const WORD bom = 0xFEFF;
    WriteFile(h, &bom, 2, &w, nullptr);
    CloseHandle(h);
}

static void LoadGeneral() {
    auto rd = [](const wchar_t* k, const wchar_t* d) {
        wchar_t b[260];
        GetPrivateProfileStringW(L"General", k, d, b, 260, g_settingsIni.c_str());
        return std::wstring(b);
    };
    g_gen.wallpaper    = rd(L"Wallpaper", L"matrix");
    g_gen.pauseCovered = rd(L"PauseWhenCovered", L"1") != L"0";
    g_gen.pauseBattery = rd(L"PauseOnBattery", L"0") != L"0";
    g_gen.pauseSaver   = rd(L"PauseOnBatterySaver", L"1") != L"0";
}

void SaveGeneral() {
    auto wr = [](const wchar_t* k, const std::wstring& v) {
        WritePrivateProfileStringW(L"General", k, v.c_str(), g_settingsIni.c_str());
    };
    wr(L"Wallpaper", g_gen.wallpaper);
    wr(L"PauseWhenCovered", g_gen.pauseCovered ? L"1" : L"0");
    wr(L"PauseOnBattery", g_gen.pauseBattery ? L"1" : L"0");
    wr(L"PauseOnBatterySaver", g_gen.pauseSaver ? L"1" : L"0");
}

static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static std::wstring ExePath() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}

bool AutostartEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kAppName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

void SetAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring v = L"\"" + ExePath() + L"\" /background";
        RegSetValueExW(k, kAppName, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kAppName);
    }
    RegCloseKey(k);
}

// Режим эффективности Windows: низкий приоритет + EcoQoS. Пока открыто окно настроек — обычный режим.
void SetEfficiency(bool on) {
    SetPriorityClass(GetCurrentProcess(), on ? IDLE_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE s{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED,
                                     on ? (ULONG)PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0UL};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof s);
}

// ================================================================ state
static HWND g_view;
static HMONITOR g_mon;
static RECT g_monRect;
static int g_W, g_H;
static bool g_exiting, g_locked, g_displayOff, g_onBattery, g_saver, g_covered;
static UINT g_taskbarCreated;
static std::vector<HWINEVENTHOOK> g_hooks;
static HANDLE g_watch = INVALID_HANDLE_VALUE;

static ComPtr<ID3D11Device> g_dev;
static ComPtr<ID3D11DeviceContext> g_ctx;
static ComPtr<IDXGISwapChain1> g_sc;
static ComPtr<ID3D11Texture2D> g_bb;
static ComPtr<ID3D11RenderTargetView> g_rtv;
static ComPtr<ID2D1Factory1> g_d2f;
static ComPtr<ID2D1Device> g_d2dev;
static ComPtr<ID2D1DeviceContext> g_d2c;
static ComPtr<ID2D1Bitmap1> g_bbD2D;
static ComPtr<IDWriteFactory> g_dw;

// активные обои
static WallpaperInfo g_active;
static UINT g_frameMs = 400;
static double g_time;
static uint64_t g_frame;
static LARGE_INTEGER g_lastQpc, g_freq;
// плагин
static NwHost g_host;
static HMODULE g_mod;
static std::wstring g_modCopy;
static void* g_plug;
static NwRenderFn g_plugRender;
static NwDestroyFn g_plugDestroy;
// шейдер
static ComPtr<ID3D11VertexShader> g_vs;
static ComPtr<ID3D11PixelShader> g_ps;
static ComPtr<ID3D11Buffer> g_cb;
static float g_params[64];

struct ShaderConstants {
    float resolution[2]; float time, delta;
    float frame; float pad[3];
    float params[64];
};

// ================================================================ desktop embedding
static BOOL CALLBACK FindDefViewHost(HWND top, LPARAM lp) {
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) { *(HWND*)lp = top; return FALSE; }
    return TRUE;
}

// Окно за иконками рабочего стола. Поддерживает и классическую схему (отдельный WorkerW),
// и Windows 11 24H2+ (WorkerW внутри Progman).
static bool EmbedInDesktop(HWND w) {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return false;
    DWORD_PTR r;
    SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &r);
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &r);

    HWND parent = nullptr, inner = nullptr, defView = nullptr;
    for (int i = 0; i < 20 && !parent; ++i) {
        inner = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        if (inner) {
            parent = progman;
            defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        } else {
            HWND host = nullptr;
            EnumWindows(FindDefViewHost, (LPARAM)&host);
            if (host) parent = FindWindowExW(nullptr, host, L"WorkerW", nullptr);
        }
        if (!parent) Sleep(100);
    }
    if (!parent) { Log(L"не найден WorkerW рабочего стола"); return false; }

    SetWindowLongPtrW(w, GWL_STYLE, WS_CHILD | WS_CLIPSIBLINGS);
    SetParent(w, parent);
    POINT p{g_monRect.left, g_monRect.top};
    ScreenToClient(parent, &p);
    SetWindowPos(w, defView ? defView : HWND_TOP, p.x, p.y, g_W, g_H, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    if (inner) SetWindowPos(inner, w, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Log(L"встроено: %s, %dx%d", inner ? L"Progman (24H2+)" : L"WorkerW", g_W, g_H);
    return true;
}

static void RepaintDesktop() {
    wchar_t wp[MAX_PATH] = {};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wp, 0);
    if (wp[0]) SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, wp, 0);
    else if (HWND pm = FindWindowW(L"Progman", nullptr))
        RedrawWindow(pm, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// ================================================================ wallpaper loading
static void HostLog(void*, const wchar_t* m) { Log(L"[%s] %s", g_active.id.c_str(), m); }

static const wchar_t* HostGetSetting(void*, const wchar_t* key) {
    static std::wstring buf;
    for (auto& p : g_active.params)
        if (!_wcsicmp(p.key.c_str(), key)) { buf = GetParamValue(g_active, p); return buf.c_str(); }
    return nullptr;
}

static void StopWatch() {
    if (g_watch != INVALID_HANDLE_VALUE) FindCloseChangeNotification(g_watch);
    g_watch = INVALID_HANDLE_VALUE;
}

static void UnloadWallpaper() {
    if (g_plug && g_plugDestroy) g_plugDestroy(g_plug);
    g_plug = nullptr; g_plugRender = nullptr; g_plugDestroy = nullptr;
    if (g_mod) { FreeLibrary(g_mod); g_mod = nullptr; }
    if (!g_modCopy.empty()) { DeleteFileW(g_modCopy.c_str()); g_modCopy.clear(); }
    g_vs.Reset(); g_ps.Reset(); g_cb.Reset();
    if (g_d2c) g_d2c->SetTarget(nullptr);
    if (g_ctx) g_ctx->ClearState();
}

static bool LoadPlugin() {
    std::wstring src = g_active.folder + g_active.module;
    if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_lastError = L"нет файла " + g_active.module + L" (соберите: build-wallpaper.bat)";
        return false;
    }
    // Грузим копию: исходную DLL можно пересобирать, пока обои работают.
    wchar_t name[128];
    swprintf_s(name, L"%s-%llu.dll", g_active.id.c_str(), GetTickCount64());
    g_modCopy = g_tempDir + name;
    if (!CopyFileW(src.c_str(), g_modCopy.c_str(), FALSE)) { g_lastError = L"не удалось скопировать " + g_active.module; g_modCopy.clear(); return false; }
    g_mod = LoadLibraryExW(g_modCopy.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!g_mod) { g_lastError = L"не удалось загрузить " + g_active.module; return false; }
    auto create = (NwCreateFn)GetProcAddress(g_mod, "NwCreate");
    g_plugRender = (NwRenderFn)GetProcAddress(g_mod, "NwRender");
    g_plugDestroy = (NwDestroyFn)GetProcAddress(g_mod, "NwDestroy");
    if (!create || !g_plugRender || !g_plugDestroy) { g_lastError = g_active.module + L": нет функций NwCreate/NwRender/NwDestroy"; return false; }

    g_host = {};
    g_host.apiVersion = NW_API_VERSION;
    g_host.width = (uint32_t)g_W; g_host.height = (uint32_t)g_H;
    g_host.device = g_dev.Get(); g_host.context = g_ctx.Get();
    g_host.d2d = g_d2c.Get(); g_host.dwrite = g_dw.Get();
    g_host.folder = g_active.folder.c_str();
    g_host.getSetting = HostGetSetting;
    g_host.log = HostLog;
    g_plug = create(&g_host);
    if (!g_plug) { g_lastError = g_active.module + L": NwCreate вернул ошибку"; return false; }
    return true;
}

static COLORREF ParseColor(const std::wstring& s) {
    unsigned v = 0;
    swscanf_s(s.c_str() + (!s.empty() && s[0] == L'#' ? 1 : 0), L"%x", &v);
    return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

static bool LoadShader() {
    static pD3DCompile compile = [] {
        HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
        return m ? (pD3DCompile)GetProcAddress(m, "D3DCompile") : nullptr;
    }();
    if (!compile) { g_lastError = L"нет d3dcompiler_47.dll"; return false; }

    std::wstring path = g_active.folder + g_active.shader;
    std::string user;
    if (!ReadBytes(path, user)) { g_lastError = L"нет файла " + g_active.shader; return false; }
    if (user.size() >= 3 && (unsigned char)user[0] == 0xEF) user.erase(0, 3);

    // Параметры из wallpaper.ini становятся константами шейдера с теми же именами.
    std::string src =
        "cbuffer NativeWall : register(b0) {\n"
        "    float2 iResolution; float iTime; float iTimeDelta;\n"
        "    float iFrame; float3 nwPad;\n"
        "    float4 iParams[16];\n"
        "};\n";
    memset(g_params, 0, sizeof g_params);
    int k = 0;
    for (auto& p : g_active.params) {
        if (p.type == L"text" || k >= 16) continue;
        std::wstring v = GetParamValue(g_active, p);
        float* dst = g_params + k * 4;
        const char* swz = ".x";
        if (p.type == L"color") {
            COLORREF c = ParseColor(v);
            dst[0] = GetRValue(c) / 255.f; dst[1] = GetGValue(c) / 255.f; dst[2] = GetBValue(c) / 255.f; dst[3] = 1;
            swz = ".rgb";
        } else if (p.type == L"choice") {
            for (size_t i = 0; i < p.options.size(); ++i) if (p.options[i] == v) dst[0] = (float)i;
        } else if (p.type == L"bool") {
            dst[0] = (v == L"1" || v == L"true") ? 1.f : 0.f;
        } else {
            dst[0] = (float)_wtof(v.c_str());
        }
        src += "#define " + ToUtf8(p.key) + " (iParams[" + std::to_string(k) + "]" + swz + ")\n";
        ++k;
    }
    src += "#line 1\n" + user + "\n"
        "float4 NwPS(float4 nwPos : SV_Position) : SV_Target {\n"
        "    return mainImage(float2(nwPos.x, iResolution.y - nwPos.y));\n"
        "}\n"
        "float4 NwVS(uint id : SV_VertexID) : SV_Position {\n"
        "    float2 p = float2((id << 1) & 2, id & 2);\n"
        "    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);\n"
        "}\n";

    char srcName[MAX_PATH * 2];
    WideCharToMultiByte(CP_ACP, 0, path.c_str(), -1, srcName, sizeof srcName, nullptr, nullptr);
    bool sm5 = g_dev->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
    ComPtr<ID3DBlob> vs, ps, err;
    auto fail = [&](ID3DBlob* e) {
        std::string m = e ? std::string((const char*)e->GetBufferPointer(), e->GetBufferSize()) : "ошибка компиляции";
        int n = MultiByteToWideChar(CP_ACP, 0, m.c_str(), (int)m.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_ACP, 0, m.c_str(), (int)m.size(), &w[0], n);
        g_lastError = L"шейдер: " + Trim(w);
        return false;
    };
    if (FAILED(compile(src.data(), src.size(), srcName, nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, "NwVS",
                       sm5 ? "vs_5_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vs, &err))) return fail(err.Get());
    if (FAILED(compile(src.data(), src.size(), srcName, nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, "NwPS",
                       sm5 ? "ps_5_0" : "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &ps, &err))) return fail(err.Get());
    if (FAILED(g_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs)) ||
        FAILED(g_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps))) {
        g_lastError = L"шейдер: не удалось создать"; return false;
    }
    D3D11_BUFFER_DESC bd{sizeof(ShaderConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
    if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_cb))) { g_lastError = L"шейдер: нет константного буфера"; return false; }
    return true;
}

static void StartWatch() {
    StopWatch();
    if (!g_active.folder.empty())
        g_watch = FindFirstChangeNotificationW(g_active.folder.c_str(), FALSE,
                                               FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
}

static void LoadWallpaper() {
    UnloadWallpaper();
    g_lastError.clear();
    const WallpaperInfo* w = FindWallpaper(g_gen.wallpaper);
    if (!w && !g_wallpapers.empty()) w = &g_wallpapers[0];
    if (!w) { g_active = {}; g_lastError = L"в папке wallpapers нет обоев"; StopWatch(); NotifyStateChanged(); return; }
    g_active = *w;

    g_frameMs = 33;
    for (auto& p : g_active.params)
        if (!_wcsicmp(p.key.c_str(), L"FrameMs")) g_frameMs = (UINT)_wtoi(GetParamValue(g_active, p).c_str());
    g_frameMs = std::min(std::max(g_frameMs, 8u), 10000u);

    if (g_dev) {
        const float black[4] = {0, 0, 0, 1};
        g_ctx->ClearRenderTargetView(g_rtv.Get(), black);
        bool ok = g_active.type == L"dll" ? LoadPlugin() : LoadShader();
        if (!ok) { Log(L"ошибка обоев %s: %s", g_active.id.c_str(), g_lastError.c_str()); UnloadWallpaper(); }
        else Log(L"обои: %s (%s), кадр %u мс", g_active.name.c_str(), g_active.type.c_str(), g_frameMs);
        g_sc->Present(0, 0);
    }
    g_time = 0; g_frame = 0; g_lastQpc.QuadPart = 0;
    ++g_loadGen;
    // Допуск 10%: Windows может совмещать наши пробуждения с чужими таймерами.
    SetCoalescableTimer(g_ctl, TIMER_FRAME, g_frameMs, nullptr, std::max(1u, g_frameMs / 10));
    StartWatch();
    NotifyStateChanged();
}

void ActivateWallpaper(const std::wstring& id) {
    g_gen.wallpaper = id;
    SaveGeneral();
    LoadWallpaper();
}

void ReloadWallpaper() {
    ScanWallpapers();
    LoadWallpaper();
}

// ================================================================ GPU
static void ReleaseGpu() {
    UnloadWallpaper();
    g_bbD2D.Reset();
    g_d2c.Reset(); g_d2dev.Reset();
    g_rtv.Reset(); g_bb.Reset(); g_sc.Reset();
    if (g_ctx) { g_ctx->ClearState(); g_ctx->Flush(); }
    g_ctx.Reset(); g_dev.Reset();
}

static bool InitGpu(HWND w) {
    ComPtr<IDXGIFactory6> fac;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)))) return false;

    // Встроенная видеокарта: дискретная не используется вообще.
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; fac->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_MINIMUM_POWER, IID_PPV_ARGS(&adapter)) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d; adapter->GetDesc1(&d);
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) { g_adapterName = d.Description; break; }
        adapter.Reset();
    }
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D_DRIVER_TYPE type = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP;
    HRESULT hr = D3D11CreateDevice(adapter.Get(), type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    if (hr == E_INVALIDARG)
        hr = D3D11CreateDevice(adapter.Get(), type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels + 1, ARRAYSIZE(levels) - 1,
                               D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr)) { Log(L"D3D11CreateDevice: 0x%08X", hr); return false; }
    if (!adapter) g_adapterName = L"WARP (программный)";
    Log(L"видеокарта: %s", g_adapterName.c_str());

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = g_W; sd.Height = g_H;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    if (FAILED(hr = fac->CreateSwapChainForHwnd(g_dev.Get(), w, &sd, nullptr, nullptr, &g_sc))) { Log(L"swap chain: 0x%08X", hr); return false; }
    fac->MakeWindowAssociation(w, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    if (FAILED(g_sc->GetBuffer(0, IID_PPV_ARGS(&g_bb))) || FAILED(g_dev->CreateRenderTargetView(g_bb.Get(), nullptr, &g_rtv))) return false;

    ComPtr<IDXGIDevice> dxgiDev; g_dev.As(&dxgiDev);
    if (FAILED(g_d2f->CreateDevice(dxgiDev.Get(), &g_d2dev))) return false;
    if (FAILED(g_d2dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &g_d2c))) return false;
    g_d2c->SetDpi(96, 96);
    ComPtr<IDXGISurface> surf; g_bb.As(&surf);
    auto bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    if (FAILED(g_d2c->CreateBitmapFromDxgiSurface(surf.Get(), &bp, &g_bbD2D))) return false;
    return true;
}

static void ScheduleRebuild(UINT ms) { if (!g_exiting) SetTimer(g_ctl, TIMER_REBUILD, ms, nullptr); }

static void DeviceLost(HRESULT hr) {
    Log(L"устройство потеряно 0x%08X, пересоздаю", hr);
    ReleaseGpu();
    ScheduleRebuild(1000);
}

static void Rebuild() {
    KillTimer(g_ctl, TIMER_REBUILD);
    ReleaseGpu();
    if (g_view) { HWND w = g_view; g_view = nullptr; DestroyWindow(w); }

    g_mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(g_mon, &mi);
    g_monRect = mi.rcMonitor;
    g_W = g_monRect.right - g_monRect.left;
    g_H = g_monRect.bottom - g_monRect.top;

    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kViewClass, kAppName, WS_POPUP,
                             g_monRect.left, g_monRect.top, g_W, g_H, nullptr, nullptr, g_inst, nullptr);
    if (!w) { ScheduleRebuild(3000); return; }
    if (!EmbedInDesktop(w)) { DestroyWindow(w); ScheduleRebuild(3000); return; }
    g_view = w;
    if (!InitGpu(w)) { ReleaseGpu(); g_lastError = L"не удалось инициализировать Direct3D"; ScheduleRebuild(3000); return; }
    LoadWallpaper();
}

// ================================================================ rendering
static void DrawShader(double dt) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        auto* c = (ShaderConstants*)m.pData;
        c->resolution[0] = (float)g_W; c->resolution[1] = (float)g_H;
        c->time = (float)g_time; c->delta = (float)dt; c->frame = (float)g_frame;
        memcpy(c->params, g_params, sizeof g_params);
        g_ctx->Unmap(g_cb.Get(), 0);
    }
    D3D11_VIEWPORT vp{0, 0, (float)g_W, (float)g_H, 0, 1};
    ID3D11RenderTargetView* rtv = g_rtv.Get();
    ID3D11Buffer* cb = g_cb.Get();
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &cb);
    g_ctx->Draw(3, 0);
}

static const wchar_t* PauseReason() {
    if (g_userPaused) return L"пауза (вручную)";
    if (g_locked) return L"пауза: экран заблокирован";
    if (g_displayOff) return L"пауза: дисплей выключен";
    if (g_gen.pauseCovered && g_covered) return L"пауза: рабочий стол закрыт окнами";
    if (g_gen.pauseBattery && g_onBattery) return L"пауза: работа от батареи";
    if (g_gen.pauseSaver && g_saver) return L"пауза: экономия заряда";
    return nullptr;
}

static void Tick() {
    if (!g_sc || (!g_plug && !g_ps) || PauseReason()) { g_lastQpc.QuadPart = 0; return; }
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    double dt = g_lastQpc.QuadPart ? double(now.QuadPart - g_lastQpc.QuadPart) / g_freq.QuadPart : g_frameMs / 1000.0;
    if (dt > 0.25) dt = g_frameMs / 1000.0;
    g_lastQpc = now;
    g_time += dt;

    if (g_plug) {
        NwFrame f{g_bb.Get(), g_bbD2D.Get(), g_rtv.Get(), g_time, dt, g_frame};
        if (g_plugRender(g_plug, &f)) { DeviceLost(D2DERR_RECREATE_TARGET); return; }
    } else {
        DrawShader(dt);
    }
    ++g_frame;
    HRESULT hr = g_sc->Present(0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) DeviceLost(hr);
}

// ================================================================ occlusion
// Рабочий стол считается закрытым, если его целиком покрывают окна (одно развёрнутое
// или несколько вместе) — тогда кадры не рисуются вообще.
struct CoverCtx { HRGN rgn; bool full; };

static BOOL CALLBACK CoverProc(HWND h, LPARAM lp) {
    auto* c = (CoverCtx*)lp;
    if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
    wchar_t cls[64];
    GetClassNameW(h, cls, 64);
    bool taskbar = !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
    if (!taskbar) {
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, kCtlClass) || !wcscmp(cls, kViewClass)) return TRUE;
        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (ex & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) return TRUE;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
        if (IsZoomed(h) && MonitorFromWindow(h, MONITOR_DEFAULTTONULL) == g_mon) { c->full = true; return FALSE; }
    }
    RECT r;
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
    HRGN wr = CreateRectRgnIndirect(&r);
    int res = CombineRgn(c->rgn, c->rgn, wr, RGN_DIFF);
    DeleteObject(wr);
    if (res == NULLREGION) { c->full = true; return FALSE; }
    return TRUE;
}

static void UpdateOcclusion() {
    bool covered = false;
    if (g_view) {
        CoverCtx c{CreateRectRgnIndirect(&g_monRect), false};
        EnumWindows(CoverProc, (LPARAM)&c);
        DeleteObject(c.rgn);
        covered = c.full;
    }
    if (covered != g_covered) { g_covered = covered; NotifyStateChanged(); }
}

static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (h && obj == OBJID_WINDOW && child == CHILDID_SELF)
        SetTimer(g_ctl, TIMER_OCCLUSION, 100, nullptr);   // склеиваем пачку событий в одну проверку
}

// ================================================================ status & tray
bool StatusIsError() { return !g_lastError.empty(); }

std::wstring StatusText() {
    if (!g_lastError.empty()) {
        std::wstring e = g_lastError;
        size_t nl = e.find(L'\n');
        return L"Ошибка: " + (nl == std::wstring::npos ? e : e.substr(0, nl));
    }
    const wchar_t* r = PauseReason();
    return std::wstring(r ? r : L"работает") + L"  ·  " + g_adapterName;
}

static void UpdateTray(DWORD action) {
    static HICON icon = [] {
        HICON i = nullptr;
        LoadIconMetric(g_inst, MAKEINTRESOURCEW(1), LIM_SMALL, &i);
        return i;
    }();
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = g_ctl; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = icon;
    std::wstring tip = std::wstring(kAppName) + L" — " + (g_active.name.empty() ? L"нет обоев" : g_active.name) + L"\n" + StatusText();
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    if (!Shell_NotifyIconW(action, &nid) && action == NIM_MODIFY) Shell_NotifyIconW(NIM_ADD, &nid);
}

static void NotifyStateChanged() {
    if (g_exiting) return;
    UpdateTray(NIM_MODIFY);
    UiSendState(false);
}

// ================================================================ settings window (WinUI 3)
// Состояние для окна настроек: строки ключ=значение; detail — последний ключ, текст до конца (бывает многострочным).
static void UiSendState(bool wallpapersChanged) {
    if (!g_ui) return;
    if (!IsWindow(g_ui)) { g_ui = nullptr; return; }
    const wchar_t* reason = PauseReason();
    std::wstring s = L"state=";
    s += !g_lastError.empty() ? L"error" : reason ? L"paused" : L"running";
    s += L"\nuserPaused=" + std::wstring(g_userPaused ? L"1" : L"0");
    s += L"\nactive=" + g_active.id;
    s += L"\ngeneration=" + std::to_wstring(g_loadGen);
    s += L"\nwallpapersChanged=" + std::wstring(wallpapersChanged ? L"1" : L"0");
    s += L"\nadapter=" + g_adapterName;
    s += L"\ndetail=" + (!g_lastError.empty() ? g_lastError : std::wstring(reason ? reason : L"работает"));
    COPYDATASTRUCT cd{kUiState, (DWORD)((s.size() + 1) * sizeof(wchar_t)), (PVOID)s.c_str()};
    DWORD_PTR r;
    if (!SendMessageTimeoutW(g_ui, WM_COPYDATA, (WPARAM)g_ctl, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, &r) && !IsWindow(g_ui))
        g_ui = nullptr;
}

static void ShowSettings() {
    if (g_ui && IsWindow(g_ui)) {
        if (IsIconic(g_ui)) ShowWindow(g_ui, SW_RESTORE);
        SetForegroundWindow(g_ui);
        return;
    }
    // Окно уже запускается и ещё не подписалось — второй раз не запускаем.
    if (g_uiProc && WaitForSingleObject(g_uiProc, 0) == WAIT_TIMEOUT) return;
    if (g_uiProc) { CloseHandle(g_uiProc); g_uiProc = nullptr; }
    std::wstring exe = g_exeDir + L"settings\\NativeWall.Settings.exe";
    std::wstring cmd = L"\"" + exe + L"\"";
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESHOWWINDOW;   // движок мог быть запущен скрытым/свёрнутым — окну это не передаём
    si.wShowWindow = SW_SHOWNORMAL;
    PROCESS_INFORMATION pi{};
    AllowSetForegroundWindow(ASFW_ANY);
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_exeDir.c_str(), &si, &pi)) {
        Log(L"не удалось запустить окно настроек %s (ошибка %lu)", exe.c_str(), GetLastError());
        TaskDialog(nullptr, g_inst, kAppName, L"Не удалось открыть настройки",
                   L"Рядом с программой нет settings\\NativeWall.Settings.exe. Переустановите NativeWall.",
                   TDCBF_OK_BUTTON, TD_ERROR_ICON, nullptr);
        return;
    }
    CloseHandle(pi.hThread);
    g_uiProc = pi.hProcess;
}

static void HandleCommand(HWND from, ULONG_PTR cmd, const std::wstring& arg) {
    switch (cmd) {
    case kCmdActivate: ScanWallpapers(); ActivateWallpaper(arg); break;
    case kCmdReload: ReloadWallpaper(); break;
    case kCmdPause: SetUserPaused(arg == L"1"); break;
    case kCmdGeneral: LoadGeneral(); NotifyStateChanged(); break;
    case kCmdSubscribe: g_ui = from; UiSendState(false); break;
    case kCmdUnsubscribe: if (g_ui == from) g_ui = nullptr; break;
    case kCmdExit: PostMessageW(g_ctl, WM_CLOSE, 0, 0); break;
    case kCmdShow: ShowSettings(); break;
    }
}

static void SetUserPaused(bool p) {
    g_userPaused = p;
    NotifyStateChanged();
}

enum : UINT { ID_SETTINGS = 1, ID_PAUSE, ID_EXIT };

static void ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_SETTINGS, L"Настройки…");
    AppendMenuW(m, MF_STRING, ID_PAUSE, g_userPaused ? L"Продолжить" : L"Пауза");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Выход");
    SetMenuDefaultItem(m, ID_SETTINGS, FALSE);
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_ctl);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, g_ctl, nullptr);
    PostMessageW(g_ctl, WM_NULL, 0, 0);
    DestroyMenu(m);
}

void ExitApp() {
    if (g_exiting) return;
    g_exiting = true;
    for (UINT_PTR t : {TIMER_FRAME, TIMER_REBUILD, TIMER_POLL, TIMER_OCCLUSION, TIMER_HOTRELOAD}) KillTimer(g_ctl, t);
    for (auto h : g_hooks) UnhookWinEvent(h);
    g_hooks.clear();
    StopWatch();
    if (g_ui && IsWindow(g_ui)) PostMessageW(g_ui, WM_CLOSE, 0, 0);
    g_ui = nullptr;
    if (g_uiProc) { CloseHandle(g_uiProc); g_uiProc = nullptr; }
    NOTIFYICONDATAW nid{sizeof nid}; nid.hWnd = g_ctl; nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    ReleaseGpu();
    if (g_view) { HWND w = g_view; g_view = nullptr; DestroyWindow(w); }
    RepaintDesktop();
    DestroyWindow(g_ctl);
}

// ================================================================ window procs
static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_DESTROY:
        if (h == g_view) {   // Explorer перезапустился и забрал окно с собой
            g_view = nullptr;
            ReleaseGpu();
            Log(L"окно обоев уничтожено, пересоздаю");
            ScheduleRebuild(2000);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static const GUID kDisplayState = {0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};
static const GUID kAcDcSource   = {0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};
static const GUID kSaverStatus  = {0xe00958c0, 0xc213, 0x4ace, {0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5}};

static LRESULT CALLBACK CtlProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_TIMER:
        switch (wp) {
        case TIMER_FRAME: Tick(); break;
        case TIMER_REBUILD: Rebuild(); break;
        case TIMER_POLL: UpdateOcclusion(); break;
        case TIMER_OCCLUSION: KillTimer(h, TIMER_OCCLUSION); UpdateOcclusion(); break;
        case TIMER_HOTRELOAD:
            KillTimer(h, TIMER_HOTRELOAD);
            Log(L"файлы обоев изменились, перезагружаю");
            ReloadWallpaper();
            UiSendState(true);
            break;
        }
        return 0;
    case WM_APP_TRAY:
        if (lp == WM_LBUTTONUP) ShowSettings();
        else if (lp == WM_RBUTTONUP) ShowTrayMenu();
        return 0;
    case WM_APP_SHOW:
        ShowSettings();
        return 0;
    case WM_COPYDATA: {
        auto* cd = (const COPYDATASTRUCT*)lp;
        std::wstring arg;
        if (cd->lpData && cd->cbData >= sizeof(wchar_t)) arg.assign((const wchar_t*)cd->lpData, cd->cbData / sizeof(wchar_t));
        while (!arg.empty() && arg.back() == L'\0') arg.pop_back();
        HandleCommand((HWND)wp, cd->dwData, arg);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_SETTINGS: ShowSettings(); break;
        case ID_PAUSE: SetUserPaused(!g_userPaused); break;
        case ID_EXIT: ExitApp(); break;
        }
        return 0;
    case WM_DISPLAYCHANGE:
        ScheduleRebuild(1500);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) g_locked = true;
        else if (wp == WTS_SESSION_UNLOCK) g_locked = false;
        NotifyStateChanged();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE) {
            auto* ps = (POWERBROADCAST_SETTING*)lp;
            if (ps->DataLength >= sizeof(DWORD)) {
                DWORD v = *(DWORD*)ps->Data;
                if (ps->PowerSetting == kDisplayState) g_displayOff = v == 0;
                else if (ps->PowerSetting == kAcDcSource) g_onBattery = v != 0;
                else if (ps->PowerSetting == kSaverStatus) g_saver = v != 0;
                NotifyStateChanged();
            }
        }
        return TRUE;
    case WM_CLOSE:
        ExitApp();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    if (m == g_taskbarCreated && g_taskbarCreated) {   // Explorer перезапустился
        UpdateTray(NIM_ADD);
        ScheduleRebuild(2000);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// Тёмное меню в трее, если в Windows включена тёмная тема (uxtheme: SetPreferredAppMode, FlushMenuThemes).
static void AllowDarkMenus() {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    using SetModeFn = int(WINAPI*)(int);
    using FlushFn = void(WINAPI*)();
    if (auto set = (SetModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135))) set(1);   // AllowDark
    if (auto flush = (FlushFn)GetProcAddress(ux, MAKEINTRESOURCEA(136))) flush();
}

// ================================================================ uninstall
static void Uninstall() {
    int button = 0;
    TaskDialog(nullptr, g_inst, L"Удаление NativeWall", L"Удалить NativeWall вместе с настройками?",
               L"Обои из папки программы тоже будут удалены.", TDCBF_YES_BUTTON | TDCBF_NO_BUTTON, TD_WARNING_ICON, &button);
    if (button != IDYES) return;
    if (HWND w = FindWindowW(kCtlClass, nullptr)) {
        DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessageW(w, WM_CLOSE, 0, 0);
        if (p) { WaitForSingleObject(p, 5000); CloseHandle(p); }
    }
    SetAutostart(false);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NativeWall");
    PWSTR progs = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &progs))) {
        DeleteFileW((std::wstring(progs) + L"\\NativeWall.lnk").c_str());
        CoTaskMemFree(progs);
    }
    // Папку программы удаляем, только если это стандартное место установки.
    PWSTR local = nullptr;
    std::wstring installDir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        installDir = std::wstring(local) + L"\\Programs\\NativeWall\\";
        CoTaskMemFree(local);
    }
    std::wstring cmd = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & rmdir /s /q \"" + g_dataDir.substr(0, g_dataDir.size() - 1) + L"\"";
    if (!_wcsicmp(installDir.c_str(), g_exeDir.c_str()))
        cmd += L" & rmdir /s /q \"" + g_exeDir.substr(0, g_exeDir.size() - 1) + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    TaskDialog(nullptr, g_inst, kAppName, L"NativeWall удалён.", nullptr, TDCBF_OK_BUTTON, TD_INFORMATION_ICON, nullptr);
}

// ================================================================ entry
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmd, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_inst = inst;
    bool background = wcsstr(cmd, L"/background") != nullptr;

    std::wstring exe = ExePath();
    g_exeDir = exe.substr(0, exe.find_last_of(L'\\') + 1);
    g_wallDir = g_exeDir + L"wallpapers\\";
    PWSTR appData = nullptr;
    SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData);
    g_dataDir = std::wstring(appData ? appData : L".") + L"\\NativeWall\\";
    CoTaskMemFree(appData);
    CreateDirectoryW(g_dataDir.c_str(), nullptr);
    g_settingsIni = g_dataDir + L"settings.ini";
    g_logPath = g_dataDir + L"nativewall.log";

    if (wcsstr(cmd, L"/exit")) {
        if (HWND w = FindWindowW(kCtlClass, nullptr)) PostMessageW(w, WM_CLOSE, 0, 0);
        return 0;
    }
    if (wcsstr(cmd, L"/uninstall")) { Uninstall(); return 0; }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\NativeWall.Instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!background)
            if (HWND w = FindWindowW(kCtlClass, nullptr)) {
                DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(w, WM_APP_SHOW, 0, 0);
            }
        return 0;
    }

    DeleteFileW(g_logPath.c_str());
    EnsureUnicodeIni(g_settingsIni);
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_tempDir = std::wstring(tmp) + L"NativeWall\\";
    CreateDirectoryW(g_tempDir.c_str(), nullptr);
    {   // копии плагинов, оставшиеся после сбоя
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((g_tempDir + L"*.dll").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do DeleteFileW((g_tempDir + fd.cFileName).c_str()); while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    QueryPerformanceFrequency(&g_freq);
    SetEfficiency(true);
    LoadGeneral();
    ScanWallpapers();

    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    AllowDarkMenus();
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g_d2f.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)g_dw.GetAddressOf()))) {
        MessageBoxW(nullptr, L"Не удалось инициализировать Direct2D/DirectWrite.", kAppName, MB_ICONERROR);
        return 1;
    }

    WNDCLASSW wc{};
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpfnWndProc = CtlProc; wc.lpszClassName = kCtlClass;
    RegisterClassW(&wc);
    wc.lpfnWndProc = ViewProc; wc.lpszClassName = kViewClass;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassW(&wc);

    g_ctl = CreateWindowExW(WS_EX_TOOLWINDOW, kCtlClass, kAppName, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(g_ctl, g_taskbarCreated, MSGFLT_ALLOW, nullptr);
    WTSRegisterSessionNotification(g_ctl, NOTIFY_FOR_THIS_SESSION);
    HPOWERNOTIFY pn[3] = {
        RegisterPowerSettingNotification(g_ctl, &kDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE),
        RegisterPowerSettingNotification(g_ctl, &kAcDcSource, DEVICE_NOTIFY_WINDOW_HANDLE),
        RegisterPowerSettingNotification(g_ctl, &kSaverStatus, DEVICE_NOTIFY_WINDOW_HANDLE),
    };
    const DWORD evFlags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    for (auto r : {std::pair<DWORD, DWORD>{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
                   {EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND},
                   {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
                   {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED}})
        if (HWINEVENTHOOK hk = SetWinEventHook(r.first, r.second, nullptr, WinEventProc, 0, 0, evFlags)) g_hooks.push_back(hk);

    Rebuild();
    UpdateOcclusion();
    UpdateTray(NIM_ADD);
    // Подстраховка для событий без уведомлений (развернуть двойным кликом и т.п.)
    SetCoalescableTimer(g_ctl, TIMER_POLL, 1000, nullptr, 500);
    if (!background) ShowSettings();

    MSG msg;
    for (;;) {
        DWORD n = g_watch != INVALID_HANDLE_VALUE ? 1 : 0;
        DWORD r = MsgWaitForMultipleObjectsEx(n, &g_watch, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (n && r == WAIT_OBJECT_0) {
            FindNextChangeNotification(g_watch);
            SetTimer(g_ctl, TIMER_HOTRELOAD, 400, nullptr);
            continue;
        }
        bool quit = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;
    }

    for (auto p : pn) if (p) UnregisterPowerSettingNotification(p);
    ReleaseMutex(mutex);
    return 0;
}
