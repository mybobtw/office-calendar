// 介面外觀實作（GDI+ 與 comctl32 子類別化，皆為 Windows 內建）
#include "ui.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <algorithm>
#include <string>
using std::min;
using std::max;
#pragma warning(push)
#pragma warning(disable: 4458 6385 6386 6387 6101 28251 28252 28253)
#include <gdiplus.h>
#pragma warning(pop)

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

namespace ui {

namespace {

int g_dpi = 96;
HFONT g_fonts[5] = {};
ULONG_PTR g_gdiplus = 0;

struct State {
    Kind kind;
    COLORREF color;
    bool hover = false;
    int hot = -1;       // 頁籤：滑鼠所在項目
    int down = -1;      // 頁籤：按住中的項目
};

const UINT_PTR kSubId = 1, kListSubId = 2;

// c 往白色靠近 percent%
COLORREF Tint(COLORREF c, int percent) {
    const auto mix = [percent](int v) { return v + (255 - v) * percent / 100; };
    return RGB(mix(GetRValue(c)), mix(GetGValue(c)), mix(GetBValue(c)));
}
COLORREF Darker(COLORREF c) { return RGB(GetRValue(c) * 3 / 4, GetGValue(c) * 3 / 4, GetBValue(c) * 3 / 4); }
Gdiplus::Color Gp(COLORREF c) { return Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)); }

void Fill(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Text(HDC dc, const wchar_t* s, RECT r, COLORREF color, UINT format, HFONT font) {
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, s, -1, &r, format);
    SelectObject(dc, old);
}

// 鍵盤操作時才顯示焦點框
void FocusRing(HWND h, HDC dc, RECT r) {
    if (GetFocus() != h || (SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) return;
    InflateRect(&r, -S(4), -S(4));
    SetTextColor(dc, RGB(0, 0, 0));
    SetBkColor(dc, RGB(255, 255, 255));
    DrawFocusRect(dc, &r);
}

void PaintText(HWND h, HDC dc, const RECT& r) {
    // 底色與文字色沿用主視窗的 WM_CTLCOLORSTATIC
    HBRUSH back = reinterpret_cast<HBRUSH>(SendMessageW(GetParent(h), WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(h)));
    FillRect(dc, &r, back);
    std::wstring s(static_cast<size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
    GetWindowTextW(h, &s[0], static_cast<int>(s.size()));
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
    UINT format = DT_SINGLELINE | DT_VCENTER;
    if (style & SS_NOPREFIX) format |= DT_NOPREFIX;
    if ((style & SS_ELLIPSISMASK) == SS_PATHELLIPSIS) format |= DT_PATH_ELLIPSIS;
    else if ((style & SS_ELLIPSISMASK) == SS_ENDELLIPSIS) format |= DT_END_ELLIPSIS;
    HGDIOBJ old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0)));
    RECT t = r;
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s.c_str(), -1, &t, format);
    SelectObject(dc, old);
}

void PaintButton(HWND h, HDC dc, const RECT& r, const State& st) {
    const bool enabled = IsWindowEnabled(h) != 0;
    const bool pushed = (SendMessageW(h, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
    COLORREF face = st.color;
    if (!enabled) face = kDisabledFace;
    else if (pushed) face = Darker(face);
    else if (st.hover) face = Tint(face, 15);
    Fill(dc, r, kCard);
    Panel(dc, r, S(8), face);
    wchar_t t[64] = L"";
    GetWindowTextW(h, t, 64);
    Text(dc, t, r, enabled ? RGB(255, 255, 255) : kDisabledText, DT_CENTER | DT_VCENTER | DT_SINGLELINE, BoldFont());
    if (enabled) FocusRing(h, dc, r);
}

void PaintCombo(HWND h, HDC dc, const RECT& r, const State& st) {
    const bool enabled = IsWindowEnabled(h) != 0;
    const bool dropped = SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0) != 0;
    Fill(dc, r, kCard);
    COLORREF line = kLine;
    int width = S(1);
    if (enabled && dropped) { line = kAccent; width = S(2); }
    else if (enabled && st.hover) line = kAccent;
    Panel(dc, r, S(8), enabled ? kCard : kDisabledFace, line, width);
    const LRESULT sel = SendMessageW(h, CB_GETCURSEL, 0, 0);
    wchar_t t[128] = L"";
    if (sel >= 0 && SendMessageW(h, CB_GETLBTEXTLEN, static_cast<WPARAM>(sel), 0) < 128) SendMessageW(h, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(t));
    const COLORREF ink = enabled ? kText : kDisabledText;
    RECT text = r;
    text.left += S(10);
    text.right -= S(26);
    Text(dc, t, text, ink, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, BaseFont());
    // 下拉箭號
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Pen pen(Gp(ink), static_cast<Gdiplus::REAL>(S(2)));
    const int cx = r.right - S(15), cy = (r.top + r.bottom) / 2;
    const Gdiplus::Point chevron[3] = { { cx - S(4), cy - S(2) }, { cx, cy + S(2) }, { cx + S(4), cy - S(2) } };
    g.DrawLines(&pen, chevron, 3);
    if (enabled && !dropped) FocusRing(h, dc, r);
}

void PaintTab(HWND h, HDC dc, const RECT& r, const State& st) {
    Fill(dc, r, kBg);
    const bool enabled = IsWindowEnabled(h) != 0;
    const int sel = TabCtrl_GetCurSel(h);
    for (int i = 0; i < TabCtrl_GetItemCount(h); i++) {
        RECT item;
        if (!TabCtrl_GetItemRect(h, i, &item)) continue;
        InflateRect(&item, -S(3), 0);
        const COLORREF full = kTabColor[i % 3];
        // 未選取：淡色底加頁籤色的框線與文字，與停用的灰色明顯區分
        COLORREF face = Tint(full, 90), ink = full, line = full;
        if (!enabled) { face = kDisabledFace; ink = kDisabledText; }
        else if (st.down == i) { face = Darker(full); ink = RGB(255, 255, 255); }
        else if (sel == i) { face = full; ink = RGB(255, 255, 255); }
        else if (st.hot == i) { face = Tint(full, 72); ink = Darker(full); }
        if (!enabled || st.down == i || sel == i) line = CLR_INVALID;
        Panel(dc, item, S(8), face, line, S(2));
        wchar_t t[64] = L"";
        TCITEMW info = {};
        info.mask = TCIF_TEXT;
        info.pszText = t;
        info.cchTextMax = 64;
        SendMessageW(h, TCM_GETITEMW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&info));
        Text(dc, t, item, ink, DT_CENTER | DT_VCENTER | DT_SINGLELINE, BoldFont());
        if (enabled && sel == i) FocusRing(h, dc, item);
    }
}

void Paint(HWND h, HDC target, const State& st) {
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0) return;
    Buffer buffer(target, 0, 0, r.right, r.bottom);
    switch (st.kind) {
    case Kind::Text: PaintText(h, buffer.dc(), r); break;
    case Kind::Button: PaintButton(h, buffer.dc(), r, st); break;
    case Kind::Combo: PaintCombo(h, buffer.dc(), r, st); break;
    case Kind::Tab: PaintTab(h, buffer.dc(), r, st); break;
    }
}

void ClearHover(State& st) {
    st.hover = false;
    st.hot = st.down = -1;
}

int HitTab(HWND h, LPARAM l) {
    TCHITTESTINFO info = {};
    info.pt = { static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)) };
    return TabCtrl_HitTest(h, &info);
}

LRESULT CALLBACK ControlProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    State* st = reinterpret_cast<State*>(data);
    switch (m) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, ControlProc, id);
        delete st;
        return DefSubclassProc(h, m, w, l);
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        Paint(h, dc, *st);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: Paint(h, reinterpret_cast<HDC>(w), *st); return 0;
    default: break;
    }
    if (st->kind == Kind::Text) {
        if (m != WM_SETTEXT) return DefSubclassProc(h, m, w, l);
        const LRESULT result = DefWindowProcW(h, m, w, l);   // 只存文字，避免靜態控制項自行重畫
        InvalidateRect(h, nullptr, FALSE);
        return result;
    }

    bool repaint = false;
    switch (m) {
    case WM_MOUSEMOVE: {
        const int hot = st->kind == Kind::Tab ? HitTab(h, l) : -1;
        repaint = !st->hover || st->hot != hot;
        if (!st->hover) {
            TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
            TrackMouseEvent(&t);
        }
        st->hover = true;
        st->hot = hot;
        // 未按下時不交給下拉選單本身，避免佈景主題的漸變效果
        if (st->kind == Kind::Combo && GetCapture() != h && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) {
            if (repaint) InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case WM_MOUSELEAVE:
        ClearHover(*st);
        InvalidateRect(h, nullptr, FALSE);
        if (st->kind == Kind::Combo) return 0;
        break;
    case WM_ENABLE:
        if (!w) ClearHover(*st);
        repaint = true;
        break;
    case WM_SHOWWINDOW:
        if (!w) ClearHover(*st);
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if (st->kind == Kind::Tab) st->down = HitTab(h, l);
        repaint = true;
        break;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        st->down = -1;
        repaint = true;
        break;
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_KEYDOWN: case WM_KEYUP: case WM_UPDATEUISTATE: case WM_SETTEXT: case WM_COMMAND:
    case BM_SETSTATE: case CB_SETCURSEL: case CB_SHOWDROPDOWN: case CB_RESETCONTENT: case TCM_SETCURSEL: case TCM_SETCURFOCUS:
        repaint = true;
        break;
    default: break;
    }
    const LRESULT result = DefSubclassProc(h, m, w, l);
    if (repaint) InvalidateRect(h, nullptr, FALSE);
    return result;
}

// 下拉清單：按下與放開時重畫項目
LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ListProc, id);
    const LRESULT result = DefSubclassProc(h, m, w, l);
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) InvalidateRect(h, nullptr, FALSE);
    return result;
}

State* StateOf(HWND h) {
    DWORD_PTR data = 0;
    return GetWindowSubclass(h, ControlProc, kSubId, &data) ? reinterpret_cast<State*>(data) : nullptr;
}

}  // namespace

void Startup() {
    Gdiplus::GdiplusStartupInput in;
    Gdiplus::GdiplusStartup(&g_gdiplus, &in, nullptr);
}

void Shutdown() {
    if (g_gdiplus) Gdiplus::GdiplusShutdown(g_gdiplus);
    g_gdiplus = 0;
}

int S(int v) { return MulDiv(v, g_dpi, 96); }

HFONT BaseFont() { return g_fonts[0]; }
HFONT HeadingFont() { return g_fonts[1]; }
HFONT KeyFont() { return g_fonts[2]; }
HFONT TitleFont() { return g_fonts[3]; }
HFONT BoldFont() { return g_fonts[4]; }

void SetDpi(int dpi, HWND top) {
    g_dpi = dpi > 0 ? dpi : 96;
    struct Fonts { HFONT before[5], after[5]; } f;
    const int size[5] = { 14, 16, 18, 20, 14 };
    for (int i = 0; i < 5; i++) {
        f.before[i] = g_fonts[i];
        f.after[i] = g_fonts[i] = CreateFontW(-S(size[i]), 0, 0, 0, i ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                               CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    }
    if (!f.before[0]) return;
    EnumChildWindows(top, [](HWND h, LPARAM l) -> BOOL {
        const Fonts* fonts = reinterpret_cast<const Fonts*>(l);
        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
        for (int i = 0; i < 5; i++)
            if (font == fonts->before[i]) { SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(fonts->after[i]), TRUE); break; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&f));
    for (HFONT old : f.before) DeleteObject(old);
}

Buffer::Buffer(HDC target, int x, int y, int w, int h)
    : target_(target), dc_(CreateCompatibleDC(target)), bm_(CreateCompatibleBitmap(target, w > 0 ? w : 1, h > 0 ? h : 1)),
      old_(SelectObject(dc_, bm_)), x_(x), y_(y), w_(w), h_(h) {}

Buffer::~Buffer() {
    BitBlt(target_, x_, y_, w_, h_, dc_, 0, 0, SRCCOPY);
    SelectObject(dc_, old_);
    DeleteObject(bm_);
    DeleteDC(dc_);
}

void Panel(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF line, int width) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const auto shape = [&r, radius](Gdiplus::GraphicsPath& path, Gdiplus::REAL inset) {
        const Gdiplus::REAL x = r.left + inset, y = r.top + inset, w = r.right - r.left - 2 * inset, h = r.bottom - r.top - 2 * inset;
        const Gdiplus::REAL d = max(1.0f, min(min(w, h), 2 * (radius - inset)));
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
    };
    Gdiplus::GraphicsPath area;
    shape(area, 0);
    Gdiplus::SolidBrush brush(Gp(fill));
    g.FillPath(&brush, &area);
    if (line == CLR_INVALID) return;
    Gdiplus::GraphicsPath edge;
    shape(edge, width / 2.0f);
    Gdiplus::Pen pen(Gp(line), static_cast<Gdiplus::REAL>(width));
    g.DrawPath(&pen, &edge);
}

void Subclass(HWND h, Kind kind, COLORREF color) {
    State* st = new State{ kind, color };
    if (!SetWindowSubclass(h, ControlProc, kSubId, reinterpret_cast<DWORD_PTR>(st))) { delete st; return; }
    if (kind != Kind::Combo) return;
    COMBOBOXINFO info = { sizeof info };
    if (!GetComboBoxInfo(h, &info) || !info.hwndList) return;
    SetWindowSubclass(info.hwndList, ListProc, kListSubId, 0);
    const DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;
    DwmSetWindowAttribute(info.hwndList, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);   // 舊版 Windows 不支援時忽略
}

void DrawItem(const DRAWITEMSTRUCT* d) {
    if (d->CtlType == ODT_BUTTON || (d->CtlType == ODT_COMBOBOX && (d->itemState & ODS_COMBOBOXEDIT))) {
        if (const State* st = StateOf(d->hwndItem)) Paint(d->hwndItem, d->hDC, *st);
        return;
    }
    if (d->CtlType != ODT_COMBOBOX) return;
    const int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
    Buffer buffer(d->hDC, d->rcItem.left, d->rcItem.top, w, h);
    const RECT r = { 0, 0, w, h };
    const bool enabled = !(d->itemState & ODS_DISABLED) && IsWindowEnabled(d->hwndItem);
    COLORREF face = kCard, ink = enabled ? kText : kDisabledText;
    if (enabled && (d->itemState & ODS_SELECTED)) {
        if (GetKeyState(VK_LBUTTON) < 0) { face = kAccent; ink = RGB(255, 255, 255); }
        else face = Tint(kAccent, 85);
    }
    Fill(buffer.dc(), r, kCard);
    if (face != kCard) {
        RECT inner = r;
        InflateRect(&inner, -S(3), -S(1));
        Panel(buffer.dc(), inner, S(8), face);
    }
    wchar_t t[128] = L"";
    if (d->itemID != static_cast<UINT>(-1) && SendMessageW(d->hwndItem, CB_GETLBTEXTLEN, d->itemID, 0) < 128)
        SendMessageW(d->hwndItem, CB_GETLBTEXT, d->itemID, reinterpret_cast<LPARAM>(t));
    RECT text = r;
    text.left += S(10);
    Text(buffer.dc(), t, text, ink, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, BaseFont());
}

void MeasureItem(MEASUREITEMSTRUCT* m) {
    if (m->CtlType == ODT_COMBOBOX) m->itemHeight = static_cast<UINT>(S(28));
}

void SizeCombo(HWND combo, int height) {
    SendMessageW(combo, CB_SETITEMHEIGHT, 0, S(28));
    int field = S(height) - S(6);
    SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), field);
    RECT r;
    GetWindowRect(combo, &r);
    field += S(height) - static_cast<int>(r.bottom - r.top);   // 扣掉系統邊框，使總高一致
    SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), field);
}

}  // namespace ui
