// Matrix Rain — плагин NativeWall.
//
// Как устроено (и почему быстро):
//  * Символы один раз запекаются в атласы: глиф + ореол свечения (сила и радиус — отдельные
//    параметры). Для дальних слоёв — отдельные атласы с размытым глифом (глубина резкости).
//    Gaussian blur делается только при создании, в кадре размытия нет.
//  * Кадр — фон (цвет + медленно плывущее сияние) и по одной команде DrawSpriteBatch на слой:
//    тысячи прямоугольников из атласа с цветом, аддитивное смешивание.
//  * Движение по реальному времени, яркость — непрерывная функция расстояния до головы струи,
//    символы сменяются с плавным перетеканием.
//  * Сетка подгоняется под экран: крайние колонки и строки стоят ровно у краёв.
//  * Часы ничего не рисуют сами: падающий символ, попавший в маску огромных цифр посреди экрана,
//    загорается цветом часов и горит дольше обычного.
//  * Порывы: по экрану прокатываются волны ускорения. Курсор подсвечивает символы рядом с собой.
//  * Пресеты — секции [Preset.*] в wallpaper.ini; хранит и переключает их сам модуль (PresetStore).
// Сборка: build-wallpaper.bat wallpapers\matrix

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "nativewall.h"
#include <d2d1_3.h>
#include <d2d1effects.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cstdint>

#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

// --------------------------------------------------------------------------- наборы символов
static const wchar_t kKatakana[] =
    L"アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレワヲンヰヱヺーヽヿ゠";

static std::wstring CharsetFor(const std::wstring& preset, const std::wstring& custom) {
    auto has = [&](const wchar_t* s) { return preset.find(s) != std::wstring::npos; };
    if (has(L"Свой") && !custom.empty()) return custom;
    if (has(L"Катакана")) return kKatakana;
    if (has(L"Двоич")) return L"01";
    if (has(L"Цифры")) return L"0123456789";
    if (has(L"Hex") || has(L"HEX")) return L"0123456789ABCDEF";
    if (has(L"Латин")) return L"ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    if (has(L"Кирил")) return L"АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ";
    if (has(L"Знаки")) return L"!@#$%&*+=<>?/\\|~^:;{}[]()";
    return std::wstring(kKatakana) + L"0123456789Z:.=*+<>¦|";
}
static bool IsKana(wchar_t c) { return (c >= 0x30A0 && c <= 0x30FF) || (c >= 0xFF66 && c <= 0xFF9F); }

// Шрифт 5x7 для маски часов (биты слева направо: 0x10 .. 0x01)
static const uint8_t kFont[11][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    {0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00},   // ':' — ширина 1
};

// --------------------------------------------------------------------------- helpers
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x9E3779B9u) {}
    uint32_t U() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float F() { return (U() >> 8) * (1.f / 16777216.f); }               // [0,1)
    float R(float a, float b) { return a + (b - a) * F(); }
    uint32_t N(uint32_t n) { return (uint32_t)(((uint64_t)U() * n) >> 32); }
};
static inline uint32_t Hash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
static inline float Clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
static inline float Smooth(float x) { x = Clamp01(x); return x * x * (3 - 2 * x); }
static inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
static inline D2D1_COLOR_F LerpC(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    return {Lerp(a.r, b.r, t), Lerp(a.g, b.g, t), Lerp(a.b, b.b, t), 1};
}

// --------------------------------------------------------------------------- state
struct Cell {
    uint8_t cur = 0, prev = 0;
    uint8_t pinned = 0;          // клетка сейчас внутри цифры часов
    uint8_t listed = 0;          // в списке особых клеток
    float mask = 0, glow = 0;
    double changed = -100;       // время последней смены символа (для перетекания)
};

struct Stream {
    float head = 0;              // позиция головы в строках
    float speed = 10;            // строк в секунду
    float len = 12;              // длина хвоста в строках
    float wobF = 0, wobP = 0;    // покачивание скорости (независимые капли)
    float rate = 1;              // смен символа в секунду (режим сдвига столбца)
    float bright = 1;            // своя яркость капли
    float go = 1;                // 0 — капля стоит, 1 — движется (плавно меняется при остановке/старте)
    float timer = 0;             // сколько ещё длится текущая фаза (движение или остановка), с
    bool moving = true;
    uint32_t seed = 0;
};

struct Layer {
    float scale, bright, speed;
    int cols = 0, rows = 0;
    float pw = 0, ph = 0;        // шаг сетки, подогнанный под экран
    int atlas = 0;               // какой атлас (0 — резкий, 1-2 — размытые для глубины)
    std::vector<Cell> cells;
    std::vector<Stream> streams;
    std::vector<int> special;
    float mutAcc = 0;
    UINT32 first = 0, count = 0; // диапазон спрайтов слоя в кадре
};

static const int kStreamsPerCol = 2;
enum Grad { GRAD_NONE, GRAD_TRAIL, GRAD_X, GRAD_Y };

// --------------------------------------------------------------------------- пресеты (целиком в модуле)
// Пресеты описаны в wallpaper.ini этих обоев секциями [Preset.<имя>]; программа их не знает и не трогает.
// Модуль сам помнит значения каждого пресета в %APPDATA%\NativeWall\<id>-presets.ini и при смене
// пресета подставляет его значения в настройки обоев, чтобы окно настроек показывало именно их.
//  * пресет не менялся       -> текущие значения сохраняются в этот пресет;
//  * выбран другой пресет     -> загружаются его сохранённые значения (или заводские);
//  * «По умолчанию» в окне    -> активный пресет сбрасывается к заводским значениям.
struct PresetStore {
    struct P { std::wstring key, def; };
    std::vector<P> params;                                                  // [Params], кроме Preset
    std::vector<std::pair<std::wstring, std::vector<std::pair<std::wstring, std::wstring>>>> builtin;
    std::wstring presetDef, settingsIni, storeIni, section;
    std::vector<std::pair<std::wstring, std::wstring>> eff;                 // итоговые значения

    static std::wstring Trim(const std::wstring& s) {
        size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
        return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
    }
    static std::wstring ReadUtf8(const std::wstring& path) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return L"";
        std::string raw(GetFileSize(h, nullptr), '\0');
        DWORD n = 0;
        ReadFile(h, raw.data(), (DWORD)raw.size(), &n, nullptr);
        CloseHandle(h);
        raw.resize(n);
        if (raw.size() >= 3 && (uint8_t)raw[0] == 0xEF && (uint8_t)raw[1] == 0xBB && (uint8_t)raw[2] == 0xBF) raw.erase(0, 3);
        std::wstring w(MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), w.data(), (int)w.size());
        return w;
    }
    static void EnsureUnicode(const std::wstring& path) {   // чтобы *PrivateProfile* писал кириллицу как есть
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD w; const WORD bom = 0xFEFF;
        WriteFile(h, &bom, 2, &w, nullptr);
        CloseHandle(h);
    }
    static std::wstring Read(const std::wstring& file, const std::wstring& sec, const std::wstring& key, const wchar_t* def = L"\x1") {
        wchar_t b[1024];
        GetPrivateProfileStringW(sec.c_str(), key.c_str(), def, b, 1024, file.c_str());
        return b;
    }
    static bool Has(const std::wstring& v) { return !(v.size() == 1 && v[0] == L'\x1'); }

    const std::vector<std::pair<std::wstring, std::wstring>>* Builtin(const std::wstring& name) const {
        for (auto& b : builtin) if (b.first == name) return &b.second;
        return nullptr;
    }
    // сохранённое пользователем, иначе значение пресета, иначе общее по умолчанию
    std::wstring PresetValue(const std::wstring& preset, const P& p) const {
        std::wstring v = Read(storeIni, preset, p.key);
        if (Has(v)) return v;
        if (auto* b = Builtin(preset))
            for (auto& kv : *b) if (!_wcsicmp(kv.first.c_str(), p.key.c_str())) return kv.second;
        return p.def;
    }

    bool Load(const NwHost* host) {
        std::wstring folder = host->folder ? host->folder : L"";
        std::wstring id = folder;
        while (!id.empty() && (id.back() == L'\\' || id.back() == L'/')) id.pop_back();
        id = id.substr(id.find_last_of(L"\\/") + 1);
        wchar_t ad[MAX_PATH];
        if (id.empty() || !GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH)) return false;
        settingsIni = std::wstring(ad) + L"\\NativeWall\\settings.ini";
        storeIni = std::wstring(ad) + L"\\NativeWall\\" + id + L"-presets.ini";
        section = L"wp." + id;

        std::wstring text = ReadUtf8(folder + L"wallpaper.ini"), cur;
        for (size_t pos = 0; pos <= text.size();) {
            size_t e = text.find(L'\n', pos);
            std::wstring line = Trim(text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos));
            pos = e == std::wstring::npos ? text.size() + 1 : e + 1;
            if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
            if (line[0] == L'[' && line.back() == L']') {
                cur = Trim(line.substr(1, line.size() - 2));
                if (cur.size() > 7 && !_wcsnicmp(cur.c_str(), L"Preset.", 7)) builtin.push_back({cur.substr(7), {}});
                continue;
            }
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
            if (!_wcsicmp(cur.c_str(), L"Params")) {
                size_t a = v.find(L'|'), b = a == std::wstring::npos ? a : v.find(L'|', a + 1);
                if (b == std::wstring::npos) continue;
                size_t c = v.find(L'|', b + 1);
                std::wstring def = v.substr(b + 1, c == std::wstring::npos ? std::wstring::npos : c - b - 1);
                if (!_wcsicmp(k.c_str(), L"Preset")) presetDef = def;
                // FrameMs программа читает до создания обоев — он общий, не в пресете
                else if (_wcsicmp(k.c_str(), L"FrameMs")) params.push_back({k, def});
            } else if (!builtin.empty() && cur.size() > 7 && !_wcsnicmp(cur.c_str(), L"Preset.", 7)) {
                builtin.back().second.push_back({k, v});
            }
        }
        return !builtin.empty();
    }

    void Resolve(const NwHost* host) {
        EnsureUnicode(storeIni);
        std::wstring chosen = Read(settingsIni, section, L"Preset");
        std::wstring last = Read(storeIni, L"_state", L"Last");
        // окно настроек применило свой пресет пользователя: значения заданы целым набором, их не заменять
        bool explicitSet = Has(Read(settingsIni, section, L"_Explicit"));
        if (explicitSet) WritePrivateProfileStringW(section.c_str(), L"_Explicit", nullptr, settingsIni.c_str());
        auto valid = [&](const std::wstring& n) { return Has(n) && Builtin(n) != nullptr; };
        auto current = [&](const P& p) { const wchar_t* v = host->getSetting(host->hostData, p.key.c_str()); return v ? std::wstring(v) : p.def; };

        std::wstring preset;
        enum { KEEP, LOAD } mode;
        if (!Has(chosen)) {
            if (valid(last)) {                      // «По умолчанию»: сбросить активный пресет
                preset = last;
                WritePrivateProfileStringW(preset.c_str(), nullptr, nullptr, storeIni.c_str());
                mode = LOAD;
            } else {                                // первый запуск: прежние настройки -> пресет «Мой»
                bool hadOwn = false;
                for (auto& p : params) if (Has(Read(settingsIni, section, p.key))) hadOwn = true;
                preset = hadOwn && Builtin(L"Мой") ? L"Мой" : (valid(presetDef) ? presetDef : builtin[0].first);
                mode = hadOwn ? KEEP : LOAD;
            }
        } else {
            preset = valid(chosen) ? chosen : builtin[0].first;
            mode = ((preset == last || !valid(last)) && preset == chosen) || explicitSet ? KEEP : LOAD;
        }

        eff.clear();
        for (auto& p : params) eff.push_back({p.key, mode == KEEP ? current(p) : PresetValue(preset, p)});
        // в хранилище пресета и в настройки обоев (их показывает окно настроек)
        for (auto& kv : eff) {
            WritePrivateProfileStringW(preset.c_str(), kv.first.c_str(), kv.second.c_str(), storeIni.c_str());
            if (mode == LOAD) WritePrivateProfileStringW(section.c_str(), kv.first.c_str(), kv.second.c_str(), settingsIni.c_str());
        }
        WritePrivateProfileStringW(section.c_str(), L"Preset", preset.c_str(), settingsIni.c_str());
        WritePrivateProfileStringW(L"_state", L"Last", preset.c_str(), storeIni.c_str());
    }

    const wchar_t* Get(const wchar_t* key) const {
        for (auto& kv : eff) if (!_wcsicmp(kv.first.c_str(), key)) return kv.second.c_str();
        return nullptr;
    }
};

struct Matrix {
    const NwHost* host = nullptr;
    PresetStore presets;
    float W = 0, H = 0, fs = 25;

    // параметры
    D2D1_COLOR_F color{}, color2{}, bg{}, clockColor{};
    int grad = GRAD_TRAIL;
    float speedMul = 1, spread = 0.6f, density = 0.7f, trailMul = 1, mutation = 0.35f, headWhite = 0.9f,
          headSize = 1, gusts = 0, smooth = 0.18f, glow = 1, glowRadius = 0.16f, depthBlur = 0.3f, bgGlow = 0,
          cursorLight = 0, wobble = 0, brightSpread = 0;
    float stillness = 0, stillTime = 6, moveEase = 0.4f;   // остановки капель
    bool mirror = true, independent = false, headFlicker = true;

    // часы
    bool clockOn = false, clockSeconds = false;
    float hold = 3, clockSize = 0.7f;
    std::wstring clockShown;
    std::vector<uint8_t> bits;
    int bw = 0, bh = 9;
    float dot = 0, ox = 0, oy = 0;
    D2D1_RECT_F box{};

    // курсор
    bool cursorOn = false;
    float curX = -1e9f, curY = -1e9f, curR = 1, curPower = 0;

    ComPtr<ID2D1DeviceContext3> dc;
    ComPtr<ID2D1Bitmap1> atlases[3];
    ComPtr<ID2D1SpriteBatch> batch;
    ComPtr<ID2D1RadialGradientBrush> blobs[3];
    int glyphCount = 0, randomCount = 0, atlasCols = 16;
    UINT cellPx = 0;
    float pad = 0;

    std::vector<Layer> layers;
    std::vector<D2D1_RECT_F> dst;
    std::vector<D2D1_RECT_U> src;
    std::vector<D2D1_COLOR_F> col;
    std::vector<float> bright, white, trailT;

    Rng rng{GetTickCount() ^ (uint32_t)(uintptr_t)this};
    double now = 0;
    float dt = 0;

    // ----------------------------------------------------------------------- settings
    std::wstring Setting(const wchar_t* key, const wchar_t* def) {
        const wchar_t* v = presets.Get(key);
        if (!v) v = host->getSetting(host->hostData, key);
        return (v && *v) ? v : def;
    }
    float SettingF(const wchar_t* key, float def, float lo, float hi) {
        std::wstring s = Setting(key, L"");
        float v = s.empty() ? def : (float)_wtof(s.c_str());
        return std::min(hi, std::max(lo, v));
    }
    bool SettingB(const wchar_t* key, bool def) { return Setting(key, def ? L"1" : L"0") != L"0"; }
    D2D1_COLOR_F SettingColor(const wchar_t* key, const wchar_t* def) {
        unsigned rgb = 0;
        std::wstring cs = Setting(key, def);
        if (swscanf_s(cs.c_str() + (!cs.empty() && cs[0] == L'#' ? 1 : 0), L"%x", &rgb) != 1) swscanf_s(def + 1, L"%x", &rgb);
        return D2D1::ColorF(((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, 1);
    }

    // ----------------------------------------------------------------------- atlases
    bool BuildAtlases(const std::wstring& font, DWRITE_FONT_WEIGHT weight, const std::wstring& charset, int count) {
        std::wstring glyphs;
        for (wchar_t c : charset)
            if (!iswspace(c) && glyphs.find(c) == std::wstring::npos && glyphs.size() < 250) glyphs += c;
        if (glyphs.empty()) glyphs = kKatakana;
        glyphCount = randomCount = (int)glyphs.size();

        ComPtr<IDWriteTextFormat> fmt;
        if (FAILED(host->dwrite->CreateTextFormat(font.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, fs, L"ja-jp", &fmt)) &&
            FAILED(host->dwrite->CreateTextFormat(L"MS Gothic", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, fs, L"ja-jp", &fmt)))
            return false;
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        // поле вокруг глифа под ореол: ~3 сигмы размытия
        pad = std::ceil(fs * std::min(1.5f, std::max(0.4f, glowRadius * 3.2f + 0.1f)));
        cellPx = (UINT)std::ceil(fs + 2 * pad);
        UINT aw = cellPx * atlasCols, ah = cellPx * ((glyphCount + atlasCols - 1) / atlasCols);

        auto bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
                                          D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        ComPtr<ID2D1Bitmap1> sharp;
        if (FAILED(dc->CreateBitmap(D2D1::SizeU(aw, ah), nullptr, 0, bp, &sharp))) return false;

        ComPtr<ID2D1SolidColorBrush> whiteBrush;
        dc->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &whiteBrush);

        dc->SetTarget(sharp.Get());
        dc->BeginDraw();
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        for (int i = 0; i < glyphCount; ++i) {
            wchar_t c = glyphs[i];
            float x = (float)((i % atlasCols) * cellPx), y = (float)((i / atlasCols) * cellPx);
            D2D1_POINT_2F center = D2D1::Point2F(x + cellPx * 0.5f, y + cellPx * 0.5f);
            dc->SetTransform(mirror && IsKana(c) ? D2D1::Matrix3x2F::Scale(-1, 1, center) : D2D1::Matrix3x2F::Identity());
            dc->DrawText(&c, 1, fmt.Get(), D2D1::RectF(x + pad, y + pad, x + pad + fs, y + pad + fs), whiteBrush.Get(),
                         D2D1_DRAW_TEXT_OPTIONS_NONE);
        }
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        if (FAILED(dc->EndDraw())) return false;

        // атлас i: ядро (резкое или размытое для глубины) + ореол
        for (int i = 0; i < count; ++i) {
            float coreSigma = fs * 0.12f * depthBlur * i;          // 0, ½, 1 от «Размытия дальних слоёв»
            if (FAILED(dc->CreateBitmap(D2D1::SizeU(aw, ah), nullptr, 0, bp, &atlases[i]))) return false;
            ComPtr<ID2D1Effect> halo, haloGain, core;
            dc->CreateEffect(CLSID_D2D1GaussianBlur, &halo);
            dc->CreateEffect(CLSID_D2D1ColorMatrix, &haloGain);
            dc->CreateEffect(CLSID_D2D1GaussianBlur, &core);
            if (!halo || !haloGain || !core) return false;
            halo->SetInput(0, sharp.Get());
            halo->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, std::max(0.5f, fs * glowRadius) + coreSigma);
            halo->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
            halo->SetValue(D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION, D2D1_GAUSSIANBLUR_OPTIMIZATION_QUALITY);
            haloGain->SetInputEffect(0, halo.Get());
            float g = 1.6f * glow * (1.f + glowRadius * 2.f);       // шире ореол — тусклее, компенсируем
            D2D1_MATRIX_5X4_F m = D2D1::Matrix5x4F(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, g, 0, 0, 0, 0);
            haloGain->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
            haloGain->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE);
            core->SetInput(0, sharp.Get());
            core->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, coreSigma);
            core->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);

            dc->SetTarget(atlases[i].Get());
            dc->BeginDraw();
            dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            if (glow > 0.01f) dc->DrawImage(haloGain.Get(), D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_PLUS);
            if (coreSigma > 0.3f) dc->DrawImage(core.Get(), D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_PLUS);
            else dc->DrawImage(sharp.Get(), D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_PLUS);
            HRESULT hr = dc->EndDraw();
            dc->SetTarget(nullptr);
            if (FAILED(hr)) return false;
        }
        return true;
    }

    // фоновое сияние: три мягких пятна цветов дождя, медленно плывут
    void BuildBlobs() {
        if (bgGlow <= 0.001f) return;
        D2D1_COLOR_F cs[3] = {color, color2, LerpC(color, color2, 0.5f)};
        for (int i = 0; i < 3; ++i) {
            float a = bgGlow * (i == 2 ? 0.12f : 0.2f);
            D2D1_GRADIENT_STOP st[3] = {{0, D2D1::ColorF(cs[i].r, cs[i].g, cs[i].b, a)},
                                        {0.45f, D2D1::ColorF(cs[i].r, cs[i].g, cs[i].b, a * 0.35f)},
                                        {1, D2D1::ColorF(cs[i].r, cs[i].g, cs[i].b, 0)}};
            ComPtr<ID2D1GradientStopCollection> coll;
            if (FAILED(dc->CreateGradientStopCollection(st, 3, &coll))) continue;
            float r = std::max(W, H) * (i == 2 ? 0.45f : 0.6f);
            dc->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(W / 2, H / 2), D2D1::Point2F(0, 0), r, r),
                                          coll.Get(), &blobs[i]);
        }
    }

    // ----------------------------------------------------------------------- streams
    // initial — экран заполняется сразу (капли в случайных местах); intro — первый запуск в процессе
    // движка (старт Windows): все капли начинают над экраном и стекают сверху вместо резкого появления.
    void Respawn(Layer& L, Stream& s, bool initial, bool intro = false) {
        float k = 1.f + spread * (rng.R(0.25f, 2.2f) - 1.f);
        s.speed = 12.f * k * L.speed * speedMul;
        s.len = std::max(2.f, rng.R(6.f, std::max(10.f, L.rows * 0.75f)) * trailMul);
        s.wobF = rng.R(0.15f, 0.6f);
        s.wobP = rng.R(0.f, 6.2832f);
        s.rate = mutation * rng.R(0.4f, 2.2f);
        s.bright = 1.f - brightSpread * 0.75f * rng.F();
        s.seed = rng.U();
        float gap = L.rows * (0.15f + 2.2f * (1.f - density));
        if (intro) initial = false;
        // при intro добавочный разброс, чтобы при плотном дожде капли не входили ровной стеной
        s.head = initial ? rng.R(-gap, (float)L.rows + s.len) : -rng.R(0.f, gap + (intro ? L.rows * 0.35f : 0.f)) - 1.f;
        // новая капля входит в экран в движении; при первом кадре — случайная фаза, чтобы не было синхронности
        s.moving = initial ? rng.F() >= stillness : true;
        s.go = s.moving ? 1.f : 0.f;
        s.timer = PhaseTime(s.moving) * (initial ? rng.F() : 1.f);
    }
    // Остановки: капля чередует движение и стоянку. stillness — доля времени, когда капля стоит,
    // stillTime — средняя длина стоянки; длина движения выводится из них.
    float PhaseTime(bool moving) {
        if (stillness <= 0) return 1e9f;
        float mean = moving ? stillTime * (1.f - stillness) / stillness : stillTime;
        return std::max(0.05f, mean * rng.R(0.25f, 1.75f));
    }
    void UpdateStop(const Layer& L, Stream& s) {
        if (stillness <= 0) { s.go = 1; return; }
        // стоят только капли, голова которых на экране: иначе они копились бы у краёв
        bool onScreen = s.head > 0 && s.head < (float)L.rows;
        if (onScreen && (s.timer -= dt) <= 0) {
            s.moving = !s.moving;
            s.timer = PhaseTime(s.moving);
        }
        float target = s.moving || !onScreen ? 1.f : 0.f;
        s.go = moveEase < 0.01f ? target : s.go + (target - s.go) * (1.f - std::exp(-dt * 3.f / moveEase));
    }
    // Порыв: по экрану прокатываются волны ускорения
    float Gust(int c, const Layer& L) const {
        if (gusts <= 0) return 1;
        float x = c * L.pw / W, t = (float)now;
        // медленные широкие волны: мягко, без рывков
        float wv = std::sin(x * 3.1f - t * 0.21f) * 0.6f + std::sin(x * 1.7f + t * 0.13f + 1.7f) * 0.4f;
        return 1.f + gusts * 0.45f * wv;
    }
    float StreamSpeed(const Stream& s, float gust) const {
        return s.speed * s.go * (1.f + wobble * 0.35f * std::sin((float)(now * s.wobF) + s.wobP)) * gust;
    }
    bool StreamDone(const Layer& L, const Stream& s) const {
        if (s.head - s.len <= L.rows + 1) return false;
        if (!independent || !clockOn) return true;
        return (s.head - oy / L.ph) / s.speed > hold;
    }

    void SetGlyph(Cell& c, uint8_t g, bool fade) {
        if (g == c.cur) return;
        c.prev = c.cur; c.cur = g;
        c.changed = fade ? now : -100;
    }
    uint8_t RandomGlyph() { return (uint8_t)rng.N(randomCount); }

    void Profile(float d, float len, float& v, float& w, float& t) const {
        if (d <= 0) { v = w = 0; t = 0; return; }
        if (d < 1) { v = Smooth(d); w = v; t = 0; return; }
        float u = Clamp01(1 - (d - 1) / len);
        v = u * u * (0.55f + 0.45f * u);
        w = std::exp(-(d - 1) * 1.6f) * v;
        t = 1 - u;
    }
    void CellRain(const Layer& L, int c, int r, float& v, float& w, float& t) const {
        v = w = 0; t = 1;
        for (int k = 0; k < kStreamsPerCol; ++k) {
            const Stream& s = L.streams[(size_t)c * kStreamsPerCol + k];
            float a, b, tt;
            Profile(s.head - r, s.len, a, b, tt);
            a *= s.bright; b *= s.bright;
            if (a > v) { v = a; t = tt; }
            w = std::max(w, b);
        }
    }

    // ----------------------------------------------------------------------- init
    bool Init() {
        W = (float)host->width; H = (float)host->height;
        if (FAILED(host->d2d->QueryInterface(IID_PPV_ARGS(&dc)))) {
            host->log(host->hostData, L"matrix: нужен Direct2D 1.3 (Windows 10+)");
            return false;
        }
        if (presets.Load(host)) presets.Resolve(host);

        fs = SettingF(L"FontSize", 22, 8, 96);
        color = SettingColor(L"Color", L"#33FF77");
        color2 = SettingColor(L"Color2", L"#0A8F3C");
        bg = SettingColor(L"Background", L"#000000");
        std::wstring gm = Setting(L"Gradient", L"по хвосту");
        grad = gm.find(L"хвост") != std::wstring::npos ? GRAD_TRAIL : gm.find(L"экран") != std::wstring::npos ? GRAD_X
             : gm.find(L"высот") != std::wstring::npos ? GRAD_Y : GRAD_NONE;
        speedMul = SettingF(L"Speed", 1, 0.02f, 5);
        spread = SettingF(L"SpeedSpread", 0.6f, 0, 1);
        density = SettingF(L"Density", 0.7f, 0.05f, 1);
        trailMul = SettingF(L"TrailLength", 1, 0.2f, 3);
        mutation = SettingF(L"Mutation", 0.35f, 0, 5);
        headFlicker = SettingB(L"HeadFlicker", true);
        headWhite = SettingF(L"HeadWhite", 0.9f, 0, 1);
        headSize = SettingF(L"HeadSize", 1, 1, 1.6f);
        gusts = SettingF(L"Gusts", 0, 0, 1);
        smooth = SettingF(L"Smoothness", 0.18f, 0.02f, 1.5f);
        glow = SettingF(L"Glow", 1, 0, 3);
        glowRadius = SettingF(L"GlowRadius", 0.16f, 0.03f, 0.45f);
        depthBlur = SettingF(L"DepthBlur", 0.3f, 0, 1);
        bgGlow = SettingF(L"BgGlow", 0, 0, 1);
        cursorLight = SettingF(L"CursorLight", 0, 0, 1);
        mirror = SettingB(L"Mirror", true);
        independent = Setting(L"Motion", L"").find(L"Сдвиг") != std::wstring::npos;   // иначе — зажигание новых символов
        wobble = SettingF(L"SpeedWobble", 0, 0, 1);
        brightSpread = SettingF(L"BrightSpread", 0, 0, 1);
        stillness = SettingF(L"Stillness", 0, 0, 0.98f);
        stillTime = SettingF(L"StillTime", 6, 0.3f, 120);
        moveEase = SettingF(L"MoveEase", 0.4f, 0, 5);
        int depth = (int)SettingF(L"Depth", 3, 1, 3);

        std::wstring cm = Setting(L"Clock", L"HH:mm");
        clockOn = !(cm.find(L"выкл") != std::wstring::npos || cm == L"off");
        clockSeconds = cm.find(L"ss") != std::wstring::npos;
        hold = SettingF(L"ClockHold", 4, 0.3f, 30);
        clockSize = SettingF(L"ClockSize", 0.7f, 0.2f, 1);
        clockColor = SettingColor(L"ClockColor", L"#40C8FF");

        std::wstring fw = Setting(L"FontWeight", L"Обычный");
        DWRITE_FONT_WEIGHT weight = fw.find(L"Тонк") != std::wstring::npos ? DWRITE_FONT_WEIGHT_SEMI_LIGHT
                                  : fw.find(L"жирн") != std::wstring::npos ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        int atlasCount = depthBlur > 0.01f ? std::min(depth, 3) : 1;
        if (!BuildAtlases(Setting(L"Font", L"MS Gothic"), weight,
                          CharsetFor(Setting(L"Charset", L"Матрица"), Setting(L"CustomChars", L"")), atlasCount))
            return false;
        if (FAILED(dc->CreateSpriteBatch(&batch))) return false;
        BuildBlobs();

        static const float kScale[3] = {1.f, 0.72f, 0.5f};
        static const float kBright[3] = {1.f, 0.42f, 0.2f};
        static const float kSpeed[3] = {1.f, 0.75f, 0.55f};
        // Первое создание в этом процессе движка? Обои пересоздаются при каждой смене настроек, а DLL
        // выгружается, поэтому метка — переменная окружения процесса: она живёт до выхода движка.
        static const wchar_t kStarted[] = L"NW_MATRIX_STARTED";
        bool intro = GetEnvironmentVariableW(kStarted, nullptr, 0) == 0;
        if (intro) SetEnvironmentVariableW(kStarted, L"1");
        layers.resize(depth);
        for (int li = depth - 1; li >= 0; --li) {          // дальние слои первыми
            Layer& L = layers[depth - 1 - li];
            L.scale = kScale[li]; L.bright = kBright[li]; L.speed = kSpeed[li];
            L.atlas = std::min(li, atlasCount - 1);
            float pitch = fs * L.scale;
            L.cols = std::max(1, (int)std::lround(W / pitch));
            L.rows = std::max(1, (int)std::lround(H / pitch));
            L.pw = W / L.cols;
            L.ph = H / L.rows;
            L.cells.resize((size_t)L.cols * L.rows);
            for (Cell& c : L.cells) c.cur = c.prev = RandomGlyph();
            L.streams.resize((size_t)L.cols * kStreamsPerCol);
            for (Stream& s : L.streams) Respawn(L, s, true, intro);
        }
        int maxRows = 0;
        for (Layer& L : layers) maxRows = std::max(maxRows, L.rows);
        bright.resize(maxRows); white.resize(maxRows); trailT.resize(maxRows);
        curR = fs * 7.f;
        return true;
    }

    // ----------------------------------------------------------------------- clock mask
    float MaskAt(float px, float py) const {
        if (px < box.left || px > box.right || py < box.top || py > box.bottom) return 0;
        float u = (px - ox) / dot - 0.5f, v = (py - oy) / dot - 0.5f;
        int iu = (int)std::floor(u), iv = (int)std::floor(v);
        float fu = u - iu, fv = v - iv;
        auto B = [&](int x, int y) -> float {
            return (x < 0 || y < 0 || x >= bw || y >= bh) ? 0.f : (float)bits[(size_t)y * bw + x];
        };
        float s = Lerp(Lerp(B(iu, iv), B(iu + 1, iv), fu), Lerp(B(iu, iv + 1), B(iu + 1, iv + 1), fu), fv);
        return Smooth((s - 0.3f) / 0.35f);
    }

    void UpdateClock() {
        if (!clockOn) return;
        SYSTEMTIME t; GetLocalTime(&t);
        wchar_t b[16];
        if (clockSeconds) swprintf_s(b, L"%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
        else swprintf_s(b, L"%02d:%02d", t.wHour, t.wMinute);
        if (clockShown == b) return;
        clockShown = b;

        const int n = (int)clockShown.size();
        bw = 1;
        for (int i = 0; i < n; ++i) bw += (clockShown[i] == L':' ? 1 : 5) + 1;
        bits.assign((size_t)bw * bh, 0);
        for (int i = 0, x0 = 1; i < n; ++i) {
            wchar_t ch = clockShown[i];
            int gi = ch == L':' ? 10 : ch - L'0', w = ch == L':' ? 1 : 5;
            for (int y = 0; y < 7; ++y)
                for (int x = 0; x < w; ++x)
                    if (kFont[gi][y] & (1 << (w - 1 - x))) bits[(size_t)(y + 1) * bw + x0 + x] = 1;
            x0 += w + 1;
        }
        dot = std::min(W * clockSize / bw, H * 0.8f / bh);
        ox = (W - bw * dot) * 0.5f;
        oy = (H - bh * dot) * 0.5f;
        box = D2D1::RectF(ox, oy, ox + bw * dot, oy + bh * dot);

        if (independent) return;
        for (Layer& L : layers) {
            for (int idx : L.special) L.cells[idx].pinned = 0;
            int c0 = std::max(0, (int)(box.left / L.pw)), c1 = std::min(L.cols - 1, (int)(box.right / L.pw));
            int r0 = std::max(0, (int)(box.top / L.ph)), r1 = std::min(L.rows - 1, (int)(box.bottom / L.ph));
            for (int c = c0; c <= c1; ++c)
                for (int r = r0; r <= r1; ++r) {
                    float m = MaskAt((c + 0.5f) * L.pw, (r + 0.5f) * L.ph);
                    if (m < 0.02f) continue;
                    int idx = c * L.rows + r;
                    Cell& cell = L.cells[idx];
                    cell.pinned = 1;
                    cell.mask = m;
                    if (!cell.listed) { cell.listed = 1; L.special.push_back(idx); }
                }
        }
    }

    // ----------------------------------------------------------------------- cursor
    void UpdateCursor() {
        cursorOn = false;
        if (cursorLight <= 0) return;
        POINT p;
        if (!GetPhysicalCursorPos(&p) && !GetCursorPos(&p)) return;
        float tx = (float)p.x, ty = (float)p.y;
        bool inside = tx >= 0 && ty >= 0 && tx < W && ty < H;
        // плавное следование и появление/исчезновение света
        float k = 1.f - std::exp(-dt * 14.f);
        if (curX < -1e8f) { curX = tx; curY = ty; }
        curX += (tx - curX) * k; curY += (ty - curY) * k;
        curPower += ((inside ? 1.f : 0.f) - curPower) * (1.f - std::exp(-dt * 4.f));
        cursorOn = curPower > 0.01f;
    }
    // Свет курсора: усиливает горящие символы и проявляет тусклые рядом (в режиме сетки).
    float CursorF(float px, float py) const {
        float dx = px - curX, dy = py - curY;
        float d2 = (dx * dx + dy * dy) / (curR * curR);
        return d2 > 4.f ? 0.f : std::exp(-d2 * 1.5f) * cursorLight * curPower;
    }

    // ----------------------------------------------------------------------- simulate
    void Simulate(Layer& L) {
        for (int c = 0; c < L.cols; ++c) {
            Cell* colCells = &L.cells[(size_t)c * L.rows];
            float gust = Gust(c, L);
            for (int k = 0; k < kStreamsPerCol; ++k) {
                Stream& s = L.streams[(size_t)c * kStreamsPerCol + k];
                int r0 = (int)std::floor(s.head);
                UpdateStop(L, s);
                s.head += StreamSpeed(s, gust) * dt;
                int r1 = (int)std::floor(s.head);
                for (int r = std::max(0, r0 + 1); r <= r1 && r < L.rows; ++r) SetGlyph(colCells[r], RandomGlyph(), false);
                if (headFlicker && !independent && r1 >= 0 && r1 < L.rows && rng.F() < dt * 14.f)
                    SetGlyph(colCells[r1], RandomGlyph(), true);
                if (StreamDone(L, s)) Respawn(L, s, false);
            }
        }
        if (independent || mutation <= 0) return;
        L.mutAcc += (float)L.cells.size() * mutation * dt;
        int n = (int)L.mutAcc;
        L.mutAcc -= n;
        for (int i = 0; i < n; ++i) SetGlyph(L.cells[rng.N((uint32_t)L.cells.size())], RandomGlyph(), true);
    }

    // ----------------------------------------------------------------------- emit sprites
    // v — яркость, w — белизна головы, h — доля цвета часов, t — позиция в хвосте (0 голова .. 1 конец)
    D2D1_COLOR_F Tint(float v, float w, float h, float t, float px, float py) const {
        float gt = grad == GRAD_TRAIL ? t : grad == GRAD_X ? px / W : grad == GRAD_Y ? py / H : 0.f;
        D2D1_COLOR_F b = LerpC(LerpC(color, color2, gt), clockColor, h);
        w *= headWhite;
        return {(b.r + (1 - b.r) * w) * v, (b.g + (1 - b.g) * w) * v, (b.b + (1 - b.b) * w) * v, 1};
    }
    D2D1_RECT_F GlyphRect(const Layer& L, float c, float r, float grow) const {
        float sz = cellPx * L.scale * grow;
        float x = (c + 0.5f) * L.pw - sz * 0.5f, y = (r + 0.5f) * L.ph - sz * 0.5f;
        return {x, y, x + sz, y + sz};
    }
    float Grow(float w) const { return 1.f + (headSize - 1.f) * w; }
    void PushCell(const D2D1_RECT_F& d, const Cell& cell, const D2D1_COLOR_F& k) {
        float t = (float)((now - cell.changed) / smooth);
        if (t < 1) {
            t = Smooth(t);
            Push(d, cell.prev, Scale(k, 1 - t));
            Push(d, cell.cur, Scale(k, t));
        } else {
            Push(d, cell.cur, k);
        }
    }

    void EmitGrid(Layer& L) {
        const bool cur = cursorOn && L.atlas == 0;          // проявление курсором — только ближний слой
        for (int c = 0; c < L.cols; ++c) {
            std::fill(bright.begin(), bright.begin() + L.rows, 0.f);
            std::fill(white.begin(), white.begin() + L.rows, 0.f);
            std::fill(trailT.begin(), trailT.begin() + L.rows, 1.f);
            int lo = L.rows, hi = -1;
            for (int k = 0; k < kStreamsPerCol; ++k) {
                const Stream& s = L.streams[(size_t)c * kStreamsPerCol + k];
                int a = std::max(0, (int)std::floor(s.head - s.len - 1));
                int b = std::min(L.rows - 1, (int)std::floor(s.head));
                for (int r = a; r <= b; ++r) {
                    float v, w, t;
                    Profile(s.head - r, s.len, v, w, t);
                    v *= s.bright; w *= s.bright;
                    if (v > bright[r]) { bright[r] = v; trailT[r] = t; }
                    white[r] = std::max(white[r], w);
                }
                if (a <= b) { lo = std::min(lo, a); hi = std::max(hi, b); }
            }
            const float px = (c + 0.5f) * L.pw;
            if (cur && std::fabs(px - curX) < curR * 2) {
                lo = std::min(lo, std::max(0, (int)((curY - curR * 2) / L.ph)));
                hi = std::max(hi, std::min(L.rows - 1, (int)((curY + curR * 2) / L.ph)));
            }
            const Cell* colCells = &L.cells[(size_t)c * L.rows];
            for (int r = lo; r <= hi; ++r) {
                if (colCells[r].listed) continue;
                const float py = (r + 0.5f) * L.ph;
                float v = bright[r];
                if (cursorOn) {
                    float f = CursorF(px, py);
                    v = v * (1.f + 1.5f * f) + (cur ? 0.22f * f : 0.f);
                }
                v *= L.bright;
                if (v < 0.004f) continue;
                PushCell(GlyphRect(L, (float)c, (float)r, Grow(white[r])), colCells[r], Tint(v, white[r], 0, trailT[r], px, py));
            }
        }
    }

    void EmitSpecial(Layer& L) {
        float fall = dt / hold;
        for (size_t i = 0; i < L.special.size();) {
            int idx = L.special[i];
            Cell& cell = L.cells[idx];
            int c = idx / L.rows, r = idx % L.rows;
            float v, w, t;
            CellRain(L, c, r, v, w, t);
            cell.glow = std::max(0.f, cell.glow - fall);
            if (cell.pinned) cell.glow = std::max(cell.glow, v * cell.mask);
            if (!cell.pinned && cell.glow <= 0 && v < 0.004f) {
                cell.listed = 0; cell.mask = 0;
                L.special[i] = L.special.back(); L.special.pop_back();
                continue;
            }
            const float px = (c + 0.5f) * L.pw, py = (r + 0.5f) * L.ph;
            float h = cell.mask * Clamp01(cell.glow * 3.f);
            float vv = std::max(v, cell.glow) * Lerp(L.bright, 1.f, 0.7f * h);
            if (cursorOn) vv *= 1.f + 1.5f * CursorF(px, py);
            if (vv >= 0.004f) PushCell(GlyphRect(L, (float)c, (float)r, Grow(w)), cell, Tint(vv, w, h, t, px, py));
            ++i;
        }
    }

    void EmitSlide(Layer& L) {
        for (int c = 0; c < L.cols; ++c) {
            const float cx = (c + 0.5f) * L.pw;
            const bool inBox = clockOn && cx >= box.left && cx <= box.right;
            for (int k = 0; k < kStreamsPerCol; ++k) {
                const Stream& s = L.streams[(size_t)c * kStreamsPerCol + k];
                int mMax = (int)std::ceil(s.len);
                if (inBox) mMax = std::max(mMax, (int)std::ceil(s.speed * hold) + 1);
                mMax = std::min(mMax, (int)std::ceil(s.head) + 1);
                for (int m = 0; m <= mMax; ++m) {
                    float y = s.head - 1 - m;
                    if (y < -1 || y > L.rows) continue;
                    const float py = (y + 0.5f) * L.ph;
                    float v = 0, w = 0, h = 0, t = 1;
                    if (m == 0) { v = 1; w = 1; t = 0; }
                    else if (m < s.len) {
                        float u = 1 - m / s.len;
                        v = u * u * (0.55f + 0.45f * u);
                        w = std::exp(-m * 1.6f) * v;
                        t = 1 - u;
                    }
                    v *= s.bright; w *= s.bright;
                    if (inBox) {
                        float mk = MaskAt(cx, py);
                        if (mk > 0) {
                            float g = mk * Clamp01(1 - (m / s.speed) / hold);
                            h = mk * Clamp01(g * 3.f);
                            v = std::max(v, g);
                        }
                    }
                    if (cursorOn) v *= 1.f + 1.5f * CursorF(cx, py);
                    v *= Lerp(L.bright, 1.f, 0.7f * h);
                    if (v < 0.004f) continue;

                    D2D1_RECT_F d = GlyphRect(L, (float)c, y, Grow(w));
                    D2D1_COLOR_F kc = Tint(v, w, h, t, cx, py);
                    double rate = s.rate + (m == 0 && headFlicker ? 10.0 : 0.0);
                    double ph = (Hash(s.seed, m, 7) & 0xFFFF) / 65536.0;
                    if (rate <= 0) { Push(d, Hash(s.seed, m, 0) % (uint32_t)randomCount, kc); continue; }
                    double x = now * rate + ph;
                    double e = std::floor(x);
                    uint8_t g = (uint8_t)(Hash(s.seed, m, (uint32_t)(int64_t)e) % (uint32_t)randomCount);
                    float ft = (float)((x - e) / rate / std::min((double)smooth, 0.9 / rate));
                    if (ft < 1) {
                        uint8_t gp = (uint8_t)(Hash(s.seed, m, (uint32_t)(int64_t)(e - 1)) % (uint32_t)randomCount);
                        ft = Smooth(ft);
                        Push(d, gp, Scale(kc, 1 - ft));
                        Push(d, g, Scale(kc, ft));
                    } else {
                        Push(d, g, kc);
                    }
                }
            }
        }
    }

    static D2D1_COLOR_F Scale(D2D1_COLOR_F k, float s) { return {k.r * s, k.g * s, k.b * s, 1}; }
    void Push(const D2D1_RECT_F& d, int g, const D2D1_COLOR_F& k) {
        UINT x = (g % atlasCols) * cellPx, y = (g / atlasCols) * cellPx;
        dst.push_back(d);
        src.push_back(D2D1::RectU(x, y, x + cellPx, y + cellPx));
        col.push_back(k);
    }

    // ----------------------------------------------------------------------- render
    void DrawBackground() {
        dc->Clear(bg);
        if (!blobs[0]) return;
        float t = (float)now;
        const float sp[3][4] = {{0.031f, 0.023f, 0.f, 1.3f}, {0.027f, 0.035f, 2.1f, 0.4f}, {0.019f, 0.029f, 4.2f, 2.6f}};
        for (int i = 0; i < 3; ++i) {
            if (!blobs[i]) continue;
            float x = W * (0.5f + 0.38f * std::sin(t * sp[i][0] + sp[i][2]));
            float y = H * (0.5f + 0.32f * std::sin(t * sp[i][1] + sp[i][3]));
            blobs[i]->SetCenter(D2D1::Point2F(x, y));
            dc->FillRectangle(D2D1::RectF(0, 0, W, H), blobs[i].Get());
        }
    }

    int Render(const NwFrame* f) {
        dt = (float)std::min(std::max(f->delta, 0.0), 0.1);
        now = f->time;
        UpdateClock();
        UpdateCursor();

        dst.clear(); src.clear(); col.clear();
        for (Layer& L : layers) {
            L.first = (UINT32)dst.size();
            Simulate(L);
            if (independent) EmitSlide(L);
            else { EmitGrid(L); EmitSpecial(L); }
            L.count = (UINT32)dst.size() - L.first;
        }

        batch->Clear();
        if (!dst.empty())
            batch->AddSprites((UINT32)dst.size(), dst.data(), src.data(), col.data(), nullptr,
                              sizeof(D2D1_RECT_F), sizeof(D2D1_RECT_U), sizeof(D2D1_COLOR_F), 0);

        dc->SetTarget(f->targetD2D);
        dc->BeginDraw();
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        DrawBackground();
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);       // обязательно для sprite batch
        dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);          // свечения складываются
        for (Layer& L : layers)
            if (L.count)
                dc->DrawSpriteBatch(batch.Get(), L.first, L.count, atlases[L.atlas].Get(), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                    D2D1_SPRITE_OPTIONS_CLAMP_TO_SOURCE_RECTANGLE);
        dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        HRESULT hr = dc->EndDraw();
        dc->SetTarget(nullptr);
        return FAILED(hr) ? 1 : 0;
    }
};

extern "C" __declspec(dllexport) void* NwCreate(const NwHost* host) {
    if (!host || host->apiVersion != NW_API_VERSION) return nullptr;
    auto* m = new Matrix;
    m->host = host;
    if (!m->Init()) { delete m; return nullptr; }
    return m;
}

extern "C" __declspec(dllexport) int NwRender(void* self, const NwFrame* f) {
    return static_cast<Matrix*>(self)->Render(f);
}

extern "C" __declspec(dllexport) void NwDestroy(void* self) {
    delete static_cast<Matrix*>(self);
}
