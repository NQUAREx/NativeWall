// NativeWall — API для обоев-плагинов (DLL на C/C++).
//
// Плагин — это DLL в папке обоев (wallpapers\<имя>\), которая экспортирует три функции:
//
//   extern "C" __declspec(dllexport) void* NwCreate(const NwHost* host);
//       Создать обои. Вернуть указатель на своё состояние или NULL при ошибке.
//       host живёт до NwDestroy, его можно сохранить.
//
//   extern "C" __declspec(dllexport) int NwRender(void* self, const NwFrame* frame);
//       Нарисовать кадр в frame->target. Вернуть 0, или не 0, если потеряно
//       устройство (D2DERR_RECREATE_TARGET и т.п.): программа пересоздаст GPU и обои.
//
//   extern "C" __declspec(dllexport) void NwDestroy(void* self);
//
// После изменения настроек обои пересоздаются (NwDestroy -> NwCreate).
// Частоту кадров задаёт параметр FrameMs в wallpaper.ini, программа сама
// ставит рендер на паузу, когда рабочий стол не виден.
// Сборка: build-wallpaper.bat <папка обоев>

#pragma once
#include <stdint.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <dwrite.h>

#define NW_API_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NwHost {
    uint32_t             apiVersion;   // NW_API_VERSION
    uint32_t             width;        // размер экрана в пикселях
    uint32_t             height;
    ID3D11Device*        device;       // встроенная (самая экономичная) видеокарта
    ID3D11DeviceContext* context;
    ID2D1DeviceContext*  d2d;          // Direct2D на том же устройстве, DPI = 96 (1 DIP = 1 px)
    IDWriteFactory*      dwrite;
    const wchar_t*       folder;       // папка обоев, с завершающим '\'
    void*                hostData;     // передавать первым аргументом в функции ниже

    // Значение параметра из [Params] wallpaper.ini (с учётом настроек пользователя)
    // или NULL, если такого параметра нет. Строка действительна до следующего вызова.
    const wchar_t* (*getSetting)(void* hostData, const wchar_t* key);
    // Запись в журнал (%APPDATA%\NativeWall\nativewall.log).
    void (*log)(void* hostData, const wchar_t* message);
} NwHost;

typedef struct NwFrame {
    ID3D11Texture2D*        target;     // задний буфер, DXGI_FORMAT_B8G8R8A8_UNORM, width x height
    ID2D1Bitmap1*           targetD2D;  // он же для Direct2D (SetTarget)
    ID3D11RenderTargetView* targetRTV;  // он же для Direct3D
    double                  time;       // секунды с запуска обоев (паузы не считаются)
    double                  delta;      // секунды с прошлого кадра
    uint64_t                frame;      // номер кадра
} NwFrame;

typedef void* (*NwCreateFn)(const NwHost* host);
typedef int   (*NwRenderFn)(void* self, const NwFrame* frame);
typedef void  (*NwDestroyFn)(void* self);

#ifdef __cplusplus
}
#endif
