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

// Обмен с окном настроек (settings\NativeWall.Settings.exe, WinUI 3) через WM_COPYDATA.
// Окно настроек шлёт окну kCtlClass команды (dwData), строка-аргумент в UTF-16,
// wParam — HWND отправителя. Движок отвечает подписанному окну сообщением kUiState.
enum : ULONG_PTR {
    kCmdActivate = 1,     // аргумент: id обоев
    kCmdReload,           // перечитать обои и их параметры из settings.ini
    kCmdPause,            // "1" — пауза, "0" — продолжить
    kCmdGeneral,          // перечитать [General] из settings.ini
    kCmdSubscribe,        // присылать состояние окну wParam
    kCmdUnsubscribe,
    kCmdExit,             // завершить NativeWall
    kCmdShow,             // вывести окно настроек на передний план
    kUiState = 100,       // движок -> окно: строки ключ=значение, последняя — detail=<текст до конца>
};

extern HINSTANCE g_inst;
extern HWND g_ctl;
extern General g_gen;
extern std::vector<WallpaperInfo> g_wallpapers;
extern bool g_userPaused;
extern std::wstring g_settingsIni, g_wallDir, g_adapterName, g_lastError;
