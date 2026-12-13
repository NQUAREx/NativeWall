// Окно настроек NativeWall: список обоев, их параметры и общие настройки.
// Окно создаётся только когда открыто: в фоне интерфейс не тратит ресурсы.
//
// Параметры обоев лежат в отдельной дочерней панели с вертикальной прокруткой:
// строк может быть сколько угодно, колёсико, полоса прокрутки и Tab работают как обычно.

#include "app.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <cwchar>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const wchar_t kGuiClass[] = L"NativeWallSettings";
static const wchar_t kPanelClass[] = L"NativeWallParams";
enum {
    IDC_LIST = 100, IDC_OPENDIR, IDC_APPLY, IDC_RESET, IDC_AUTO, IDC_COVER, IDC_BATT, IDC_SAVER,
    IDC_PAUSE, IDC_CLOSE, IDC_PARAM = 1000
};

struct Row { Param p; HWND label = nullptr, ctrl = nullptr, hint = nullptr; std::wstring value; };

static HWND g_gui, g_list, g_title, g_info, g_status, g_btnPause, g_btnApply, g_btnReset, g_noParams;
static HWND g_group, g_panel;
static HFONT g_font, g_fontTitle;
static int g_dpi = 96;
static std::vector<Row> g_rows;
static int g_scrollY = 0, g_contentH = 0, g_wheelAcc = 0;   // прокрутка панели параметров, пиксели

static int S(int v) { return MulDiv(v, g_dpi, 96); }

HWND GuiWindow() { return g_gui; }

// Координаты в пикселях (уже с учётом DPI).
static HWND MakePx(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h,
                   int id = 0, DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
                             (HMENU)(INT_PTR)id, g_inst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}
// Координаты в логических единицах (96 DPI), окно — главное.
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id = 0, DWORD ex = 0) {
    return MakePx(g_gui, cls, text, style, S(x), S(y), S(w), S(h), id, ex);
}

// Высота текста с переносом по словам в заданную ширину, пиксели.
static int TextHeight(const std::wstring& t, int width) {
    HDC dc = GetDC(g_gui);
    HGDIOBJ old = SelectObject(dc, g_font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, t.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(g_gui, dc);
    return r.bottom;
}

static std::wstring Num(double v) {
    wchar_t b[32];
    swprintf_s(b, L"%g", v);
    return b;
}

static COLORREF ParseHex(const std::wstring& s) {
    unsigned v = 0;
    swscanf_s(s.c_str() + (!s.empty() && s[0] == L'#' ? 1 : 0), L"%x", &v);
    return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

static std::wstring ToHex(COLORREF c) {
    wchar_t b[16];
    swprintf_s(b, L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return b;
}

static std::wstring TypeName(const std::wstring& t) {
    return t == L"dll" ? L"плагин (DLL)" : L"шейдер (HLSL)";
}

// ---------------------------------------------------------------- прокрутка панели параметров
static int PanelPage() {
    RECT rc;
    GetClientRect(g_panel, &rc);
    return rc.bottom;
}

static void ScrollTo(int y) {
    y = std::min(std::max(y, 0), std::max(0, g_contentH - PanelPage()));
    if (y != g_scrollY) {
        ScrollWindowEx(g_panel, 0, g_scrollY - y, nullptr, nullptr, nullptr, nullptr,
                       SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
        g_scrollY = y;
    }
    SCROLLINFO si{sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL};
    si.nMax = std::max(0, g_contentH - 1);
    si.nPage = (UINT)PanelPage();
    si.nPos = g_scrollY;
    SetScrollInfo(g_panel, SB_VERT, &si, TRUE);
}

// Прокрутить так, чтобы строка элемента, получившего фокус (например, по Tab), была видна целиком.
static void EnsureVisible(HWND ctrl) {
    for (auto& r : g_rows) {
        if (r.ctrl != ctrl) continue;
        RECT a, b;
        GetWindowRect(r.label, &a);
        GetWindowRect(r.ctrl, &b);
        MapWindowPoints(nullptr, g_panel, (POINT*)&a, 2);
        MapWindowPoints(nullptr, g_panel, (POINT*)&b, 2);
        if (r.p.type == L"choice") b.bottom = b.top + S(26);   // у комбобокса высота с выпадающим списком
        int top = std::min(a.top, b.top) - S(4), bottom = std::max(a.bottom, b.bottom) + S(4);
        if (top < 0) ScrollTo(g_scrollY + top);
        else if (bottom > PanelPage()) ScrollTo(g_scrollY + bottom - PanelPage());
        return;
    }
}

// Колёсико над закрытым выпадающим списком прокручивает панель, а не меняет выбранное значение.
static LRESULT CALLBACK ComboSub(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEWHEEL && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) return SendMessageW(g_panel, m, wp, lp);
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ComboSub, 0);
    return DefSubclassProc(h, m, wp, lp);
}

static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_VSCROLL: {
        SCROLLINFO si{sizeof si, SIF_ALL};
        GetScrollInfo(h, SB_VERT, &si);
        int y = g_scrollY;
        switch (LOWORD(wp)) {
        case SB_LINEUP: y -= S(32); break;
        case SB_LINEDOWN: y += S(32); break;
        case SB_PAGEUP: y -= (int)si.nPage; break;
        case SB_PAGEDOWN: y += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: y = si.nTrackPos; break;
        case SB_TOP: y = 0; break;
        case SB_BOTTOM: y = g_contentH; break;
        }
        ScrollTo(y);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        g_wheelAcc += GET_WHEEL_DELTA_WPARAM(wp);
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (lines == WHEEL_PAGESCROLL || lines > 20) lines = 8;
        int steps = g_wheelAcc / WHEEL_DELTA;
        g_wheelAcc -= steps * WHEEL_DELTA;
        if (steps) ScrollTo(g_scrollY - steps * (int)lines * S(16));
        return 0;
    }
    case WM_COMMAND: {
        int code = HIWORD(wp);
        if (code == EN_SETFOCUS || code == CBN_SETFOCUS || code == BN_SETFOCUS) EnsureVisible((HWND)lp);
        return SendMessageW(g_gui, m, wp, lp);   // логика кнопок — в окне настроек
    }
    case WM_DRAWITEM:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        return SendMessageW(g_gui, m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------- content
static void FillList() {
    SendMessageW(g_list, LB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < g_wallpapers.size(); ++i) {
        SendMessageW(g_list, LB_ADDSTRING, 0, (LPARAM)g_wallpapers[i].name.c_str());
        if (!_wcsicmp(g_wallpapers[i].id.c_str(), g_gen.wallpaper.c_str())) sel = (int)i;
    }
    if (sel < 0 && !g_wallpapers.empty()) sel = 0;
    SendMessageW(g_list, LB_SETCURSEL, sel, 0);
}

// Верхняя часть справа: описание по высоте текста, под ним рамка параметров до блока «Общие».
static void LayoutTop(const std::wstring& info) {
    const UINT f = SWP_NOZORDER | SWP_NOACTIVATE;
    int infoH = std::min(std::max(TextHeight(info, S(506)), S(20)), S(112));
    int groupTop = S(46) + infoH + S(8), groupBottom = S(466), btnY = groupBottom - S(40);
    int panelTop = groupTop + S(24);
    SetWindowPos(g_info, nullptr, S(262), S(46), S(506), infoH, f);
    SetWindowPos(g_group, nullptr, S(262), groupTop, S(506), groupBottom - groupTop, f);
    SetWindowPos(g_panel, nullptr, S(270), panelTop, S(492), btnY - S(8) - panelTop, f);
    SetWindowPos(g_noParams, nullptr, S(276), panelTop + S(4), S(470), S(22), f);
    SetWindowPos(g_btnReset, nullptr, S(520), btnY, S(118), S(30), f);
    SetWindowPos(g_btnApply, nullptr, S(646), btnY, S(110), S(30), f);
    InvalidateRect(g_gui, nullptr, TRUE);
}

static void BuildParams() {
    SendMessageW(g_panel, WM_SETREDRAW, FALSE, 0);
    for (auto& r : g_rows) {
        DestroyWindow(r.label);
        DestroyWindow(r.ctrl);
        if (r.hint) DestroyWindow(r.hint);
    }
    g_rows.clear();

    const WallpaperInfo* w = FindWallpaper(g_gen.wallpaper);
    if (!w && !g_wallpapers.empty()) w = &g_wallpapers[0];
    std::wstring info;
    if (!w) {
        info = L"Положите папку с обоями (wallpaper.ini + код) в папку wallpapers.";
        SetWindowTextW(g_title, L"Нет обоев");
    } else {
        SetWindowTextW(g_title, w->name.c_str());
        info = w->desc;
        if (!info.empty()) info += L"\r\n";
        if (!w->author.empty()) info += L"Автор: " + w->author + L"   ·   ";
        info += L"Тип: " + TypeName(w->type) + L"   ·   Папка: " + w->id;
    }
    SetWindowTextW(g_info, info.c_str());
    LayoutTop(info);

    // Колонки панели: подпись слева (длинная переносится на несколько строк), элемент справа.
    // Полоса прокрутки показывается всегда (SIF_DISABLENOSCROLL), поэтому ширина не прыгает.
    RECT pc;
    GetClientRect(g_panel, &pc);
    const int pad = S(6), gap = S(10), ctrlH = S(26), rowGap = S(8);
    const int labelW = S(226), ctrlX = pad + labelW + gap, ctrlW = pc.right - ctrlX - pad;

    int y = S(4), i = 0;
    if (w) for (auto& p : w->params) {
        Row r;
        r.p = p;
        r.value = GetParamValue(*w, p);
        int textH = TextHeight(p.label, labelW);
        bool multi = textH > ctrlH;
        int rowH = std::max(ctrlH, textH);
        int top = y - g_scrollY, cy = top + (rowH - ctrlH) / 2;
        r.label = MakePx(g_panel, L"STATIC", p.label.c_str(), SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL | (multi ? 0 : SS_CENTERIMAGE),
                         pad, multi ? top : cy, labelW, multi ? textH : ctrlH);
        int id = IDC_PARAM + i;
        if (p.type == L"color") {
            r.ctrl = MakePx(g_panel, L"BUTTON", L"", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ctrlX, cy, ctrlW, ctrlH, id);
        } else if (p.type == L"choice") {
            r.ctrl = MakePx(g_panel, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, ctrlX, cy, ctrlW, S(280), id);
            int sel = 0;
            for (size_t k = 0; k < p.options.size(); ++k) {
                SendMessageW(r.ctrl, CB_ADDSTRING, 0, (LPARAM)p.options[k].c_str());
                if (p.options[k] == r.value) sel = (int)k;
            }
            SendMessageW(r.ctrl, CB_SETCURSEL, sel, 0);
            SetWindowSubclass(r.ctrl, ComboSub, 0, 0);
        } else if (p.type == L"bool") {
            r.ctrl = MakePx(g_panel, L"BUTTON", L"", BS_AUTOCHECKBOX | BS_NOTIFY | WS_TABSTOP, ctrlX, cy, S(26), ctrlH, id);
            SendMessageW(r.ctrl, BM_SETCHECK, (r.value == L"1" || r.value == L"true") ? BST_CHECKED : BST_UNCHECKED, 0);
        } else if ((p.type == L"int" || p.type == L"float") && p.ranged) {
            // число: поле покороче, справа серым — допустимый диапазон (раньше он обрезал подпись)
            int ew = S(90);
            r.ctrl = MakePx(g_panel, L"EDIT", r.value.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ctrlX, cy, ew, ctrlH, id, WS_EX_CLIENTEDGE);
            std::wstring hint = L"от " + Num(p.minV) + L" до " + Num(p.maxV);
            r.hint = MakePx(g_panel, L"STATIC", hint.c_str(), SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS,
                            ctrlX + ew + gap, cy, ctrlW - ew - gap, ctrlH);
        } else {
            r.ctrl = MakePx(g_panel, L"EDIT", r.value.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ctrlX, cy, ctrlW, ctrlH, id, WS_EX_CLIENTEDGE);
        }
        g_rows.push_back(r);
        y += rowH + rowGap;
        ++i;
    }
    g_contentH = g_rows.empty() ? 0 : y - rowGap + S(4);

    ShowWindow(g_noParams, w && g_rows.empty() ? SW_SHOW : SW_HIDE);
    ShowWindow(g_panel, g_rows.empty() ? SW_HIDE : SW_SHOW);
    EnableWindow(g_btnApply, !g_rows.empty());
    EnableWindow(g_btnReset, !g_rows.empty());
    SendMessageW(g_panel, WM_SETREDRAW, TRUE, 0);
    ScrollTo(g_scrollY);   // поджать позицию, если строк стало меньше, и обновить полосу прокрутки
    RedrawWindow(g_panel, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void ApplyParams() {
    const WallpaperInfo* w = FindWallpaper(g_gen.wallpaper);
    if (!w) return;
    std::wstring sec = L"wp." + w->id;
    for (auto& r : g_rows) {
        std::wstring v = r.value;
        if (r.p.type == L"choice") {
            int sel = (int)SendMessageW(r.ctrl, CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < (int)r.p.options.size()) v = r.p.options[sel];
        } else if (r.p.type == L"bool") {
            v = SendMessageW(r.ctrl, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"1" : L"0";
        } else if (r.p.type != L"color") {
            wchar_t b[512];
            GetWindowTextW(r.ctrl, b, 512);
            v = b;
            if (r.p.type == L"int" || r.p.type == L"float") {
                double d = _wtof(v.c_str());
                if (r.p.ranged) d = std::min(std::max(d, r.p.minV), r.p.maxV);
                v = r.p.type == L"int" ? std::to_wstring((long long)std::llround(d)) : Num(d);
            }
        }
        WritePrivateProfileStringW(sec.c_str(), r.p.key.c_str(), v.c_str(), g_settingsIni.c_str());
    }
    ReloadWallpaper();
    BuildParams();   // позиция прокрутки сохраняется
}

static void ResetParams() {
    if (const WallpaperInfo* w = FindWallpaper(g_gen.wallpaper))
        WritePrivateProfileStringW((L"wp." + w->id).c_str(), nullptr, nullptr, g_settingsIni.c_str());
    ReloadWallpaper();
    BuildParams();
}

static void PickColor(Row& r) {
    static COLORREF custom[16];
    CHOOSECOLORW cc{sizeof cc};
    cc.hwndOwner = g_gui;
    cc.rgbResult = ParseHex(r.value);
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) { r.value = ToHex(cc.rgbResult); InvalidateRect(r.ctrl, nullptr, TRUE); }
}

static void DrawColorButton(const DRAWITEMSTRUCT* d, const std::wstring& value) {
    RECT rc = d->rcItem;
    HDC dc = d->hDC;
    FillRect(dc, &rc, GetSysColorBrush(COLOR_WINDOW));
    HBRUSH frame = CreateSolidBrush((d->itemState & ODS_FOCUS) ? GetSysColor(COLOR_HIGHLIGHT) : RGB(170, 170, 170));
    FrameRect(dc, &rc, frame);
    RECT sw{rc.left + S(5), rc.top + S(4), rc.left + S(41), rc.bottom - S(4)};
    HBRUSH b = CreateSolidBrush(ParseHex(value));
    FillRect(dc, &sw, b);
    FrameRect(dc, &sw, frame);
    DeleteObject(b);
    DeleteObject(frame);
    RECT tr{sw.right + S(10), rc.top, rc.right, rc.bottom};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    HGDIOBJ old = SelectObject(dc, g_font);
    DrawTextW(dc, value.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

void GuiRefreshStatus() {
    if (!g_gui) return;
    SetWindowTextW(g_status, StatusText().c_str());
    SetWindowTextW(g_btnPause, g_userPaused ? L"Продолжить" : L"Пауза");
    InvalidateRect(g_status, nullptr, TRUE);
}

void GuiWallpapersChanged() {
    if (!g_gui) return;
    FillList();
    BuildParams();
    GuiRefreshStatus();
}

// ---------------------------------------------------------------- window
static void CreateControls() {
    Make(L"STATIC", L"Обои", SS_LEFT, 16, 14, 230, 20);
    g_list = Make(WC_LISTBOXW, L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, 16, 38, 230, 520, IDC_LIST, WS_EX_CLIENTEDGE);
    Make(L"BUTTON", L"Открыть папку обоев", BS_PUSHBUTTON | WS_TABSTOP, 16, 566, 230, 30, IDC_OPENDIR);

    g_title = Make(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, 262, 10, 506, 32);
    SendMessageW(g_title, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
    g_info = Make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, 262, 46, 506, 60);

    // Окна идут в порядке Tab: список → параметры (панель) → кнопки → общие.
    // Рамка создаётся раньше панели и не пересекается с ней по смыслу — панель лежит внутри.
    g_group = Make(L"BUTTON", L"Параметры обоев", BS_GROUPBOX | WS_CLIPSIBLINGS, 262, 120, 506, 346);
    g_panel = CreateWindowExW(WS_EX_CONTROLPARENT, kPanelClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                              S(270), S(144), S(492), S(270), g_gui, nullptr, g_inst, nullptr);
    g_noParams = Make(L"STATIC", L"У этих обоев нет настраиваемых параметров.", SS_LEFT, 276, 150, 470, 22);
    g_btnReset = Make(L"BUTTON", L"По умолчанию", BS_PUSHBUTTON | WS_TABSTOP, 520, 426, 118, 30, IDC_RESET);
    g_btnApply = Make(L"BUTTON", L"Применить", BS_DEFPUSHBUTTON | WS_TABSTOP, 646, 426, 110, 30, IDC_APPLY);

    Make(L"BUTTON", L"Общие", BS_GROUPBOX, 262, 476, 506, 124);
    auto check = [](const wchar_t* t, int y, int id, bool on) {
        HWND c = Make(L"BUTTON", t, BS_AUTOCHECKBOX | WS_TABSTOP, 276, y, 480, 22, id);
        SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    };
    check(L"Запускать вместе с Windows", 498, IDC_AUTO, AutostartEnabled());
    check(L"Пауза, когда рабочий стол закрыт окнами", 522, IDC_COVER, g_gen.pauseCovered);
    check(L"Пауза при работе от батареи", 546, IDC_BATT, g_gen.pauseBattery);
    check(L"Пауза в режиме экономии заряда", 570, IDC_SAVER, g_gen.pauseSaver);

    g_status = Make(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, 16, 612, 500, 30);
    g_btnPause = Make(L"BUTTON", L"Пауза", BS_PUSHBUTTON | WS_TABSTOP, 530, 612, 110, 30, IDC_PAUSE);
    Make(L"BUTTON", L"Закрыть", BS_PUSHBUTTON | WS_TABSTOP, 658, 612, 110, 30, IDC_CLOSE);

    FillList();
    BuildParams();
    GuiRefreshStatus();
}

static LRESULT CALLBACK GuiProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == IDC_LIST && code == LBN_SELCHANGE) {
            int sel = (int)SendMessageW(g_list, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < (int)g_wallpapers.size()) {
                std::wstring wid = g_wallpapers[sel].id;
                ActivateWallpaper(wid);
                g_scrollY = 0;
                BuildParams();
            }
        } else if (id >= IDC_PARAM && id < IDC_PARAM + (int)g_rows.size()) {
            size_t i = id - IDC_PARAM;
            if (code == BN_CLICKED && g_rows[i].p.type == L"color") PickColor(g_rows[i]);
        } else switch (id) {
            case IDC_OPENDIR: ShellExecuteW(h, L"open", g_wallDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
            case IDC_APPLY: case IDOK: ApplyParams(); break;
            case IDC_RESET: ResetParams(); break;
            case IDC_AUTO: SetAutostart(IsDlgButtonChecked(h, IDC_AUTO) == BST_CHECKED); break;
            case IDC_COVER: g_gen.pauseCovered = IsDlgButtonChecked(h, IDC_COVER) == BST_CHECKED; SaveGeneral(); NotifyStateChanged(); break;
            case IDC_BATT: g_gen.pauseBattery = IsDlgButtonChecked(h, IDC_BATT) == BST_CHECKED; SaveGeneral(); NotifyStateChanged(); break;
            case IDC_SAVER: g_gen.pauseSaver = IsDlgButtonChecked(h, IDC_SAVER) == BST_CHECKED; SaveGeneral(); NotifyStateChanged(); break;
            case IDC_PAUSE: SetUserPaused(!g_userPaused); break;
            case IDC_CLOSE: case IDCANCEL: DestroyWindow(h); break;
        }
        return 0;
    }
    case WM_DRAWITEM: {
        auto* d = (DRAWITEMSTRUCT*)lp;
        size_t i = d->CtlID - IDC_PARAM;
        if (d->CtlID >= IDC_PARAM && i < g_rows.size()) { DrawColorButton(d, g_rows[i].value); return TRUE; }
        break;
    }
    case WM_MOUSEWHEEL: {
        // колёсико где угодно над рамкой параметров прокручивает панель
        POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
        RECT gr;
        GetWindowRect(g_group, &gr);
        if (g_panel && IsWindowVisible(g_panel) && PtInRect(&gr, pt)) return SendMessageW(g_panel, m, wp, lp);
        break;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND c = (HWND)lp;
        bool grey = c == g_info || c == g_noParams;
        for (auto& r : g_rows) if (c == r.hint) grey = true;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        if (grey) SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        else if (c == g_status && StatusIsError()) SetTextColor(dc, RGB(196, 43, 28));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_CTLCOLORBTN:
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        g_rows.clear();
        g_gui = g_panel = g_group = nullptr;
        g_scrollY = g_contentH = g_wheelAcc = 0;
        DeleteObject(g_font); DeleteObject(g_fontTitle);
        g_font = g_fontTitle = nullptr;
        SetEfficiency(true);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void ShowSettings() {
    if (g_gui) {
        if (IsIconic(g_gui)) ShowWindow(g_gui, SW_RESTORE);
        SetForegroundWindow(g_gui);
        return;
    }
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = GuiProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = kGuiClass;
        wc.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
        wc.hIconSm = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        RegisterClassExW(&wc);

        WNDCLASSEXW pc{sizeof pc};
        pc.lpfnWndProc = PanelProc;
        pc.hInstance = g_inst;
        pc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        pc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        pc.lpszClassName = kPanelClass;
        RegisterClassExW(&pc);
        registered = true;
    }
    SetEfficiency(false);
    g_dpi = GetDpiForSystem();
    g_font = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontTitle = CreateFontW(-MulDiv(15, g_dpi, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r{0, 0, S(784), S(656)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, g_dpi);
    int w = r.right - r.left, h = r.bottom - r.top;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_gui = CreateWindowExW(WS_EX_CONTROLPARENT, kGuiClass, L"NativeWall — живые обои", style,
                            wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h,
                            nullptr, nullptr, g_inst, nullptr);
    if (!g_gui) { SetEfficiency(true); return; }
    CreateControls();
    ShowWindow(g_gui, SW_SHOW);
    SetForegroundWindow(g_gui);
    SetFocus(g_list);
}
