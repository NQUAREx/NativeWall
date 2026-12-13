#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <string>
#include <vector>

struct Param {
    std::wstring key, type, label, def;    // type: color | int | float | bool | choice | text
    std::vector<std::wstring> options;     // для choice
    double minV = 0, maxV = 0;
    bool ranged = false;
};

struct WallpaperInfo {
    std::wstring id, folder, name, author, desc, type, module, shader;
    std::vector<Param> params;
};

struct General {
    std::wstring wallpaper = L"matrix";
    bool pauseCovered = true;
    bool pauseBattery = false;
    bool pauseSaver = true;
};

constexpr wchar_t kAppName[]   = L"NativeWall";
constexpr wchar_t kCtlClass[]  = L"NativeWallCtl";
constexpr wchar_t kViewClass[] = L"NativeWallView";
enum : UINT { WM_APP_TRAY = WM_APP + 1, WM_APP_SHOW = WM_APP + 2 };

extern HINSTANCE g_inst;
extern HWND g_ctl;
extern General g_gen;
extern std::vector<WallpaperInfo> g_wallpapers;
extern bool g_userPaused;
extern std::wstring g_settingsIni, g_wallDir, g_adapterName, g_lastError;

// main.cpp
void Log(const wchar_t* fmt, ...);
const WallpaperInfo* FindWallpaper(const std::wstring& id);
std::wstring GetParamValue(const WallpaperInfo& w, const Param& p);
void SaveGeneral();
void ActivateWallpaper(const std::wstring& id);
void ReloadWallpaper();
void SetUserPaused(bool paused);
void NotifyStateChanged();
std::wstring StatusText();
bool StatusIsError();
bool AutostartEnabled();
void SetAutostart(bool on);
void SetEfficiency(bool on);
void ExitApp();

// gui.cpp
void ShowSettings();
HWND GuiWindow();
void GuiRefreshStatus();
void GuiWallpapersChanged();
