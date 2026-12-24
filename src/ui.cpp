// 介面外觀實作（GDI+ 與 comctl32 子類別化，皆為 Windows 內建）
#include "ui.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shlwapi.h>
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
#pragma comment(lib, "shlwapi.lib")

namespace ui {

extern const wchar_t* const kGridClass;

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

// 縮圖格狀清單的狀態
struct Grid {
    std::vector<std::wstring> items;
    std::vector<HBITMAP> images;
    int sel = -1;
    int top = 0;          // 最上方的列
    UINT dropMessage = 0;
};
Grid* GridOf(HWND h) {
    wchar_t name[64] = L"";
    GetClassNameW(h, name, 64);
    return wcscmp(name, kGridClass) ? nullptr : reinterpret_cast<Grid*>(GetWindowLongPtrW(h, GWLP_USERDATA));
}

const UINT_PTR kSubId = 1, kListSubId = 2, kItemSubId = 3;

HWND g_hotList = nullptr;   // 清單方塊中滑鼠所在的項目
int g_hotItem = -1;

// 清單方塊的滑鼠拖曳排序；list 非空表示按住項目中，active 表示已超過拖曳門檻
struct Drag {
    HWND list = nullptr;
    bool active = false;
    int from = -1;
    int insert = -1;    // 插入在第 insert 項之前；-1 表示滑鼠在清單外
    int scroll = 0;     // 自動捲動方向
    bool rowEnd = false;   // 格狀清單：插入點在某一列的最後
    POINT start = {}, at = {};
};
Drag g_drag;
bool g_dragLocked = false;
const UINT_PTR kScrollTimer = 0x7D01;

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
    // SS_EDITCONTROL：自動換行的多行文字；其餘為垂直置中的單行
    UINT format = (style & SS_EDITCONTROL) ? DT_WORDBREAK | DT_EDITCONTROL : DT_SINGLELINE | DT_VCENTER;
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
        const COLORREF full = kTabColor[i % 5];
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

void SetHot(HWND list, int item) {
    if (g_hotList == list && g_hotItem == item) return;
    g_hotList = list;
    g_hotItem = item;
    InvalidateRect(list, nullptr, FALSE);
}

// 結束拖曳（不放下）
void EndDrag() {
    const HWND h = g_drag.list;
    if (!h) return;
    g_drag = Drag();
    KillTimer(h, kScrollTimer);
    if (GetCapture() == h) ReleaseCapture();
    InvalidateRect(h, nullptr, FALSE);
}

// 排列：cols×rows 格，整個格線置中於 (x, y)；visible 為完整可見的列數
struct Cells { int cols, w, h, rows, visible, x, y; };

// 依清單區大小與張數挑出讓縮圖最大的欄列數；縮圖小到下限以下時固定下限尺寸並上下捲動
Cells Measure(HWND h) {
    const Grid& grid = *GridOf(h);
    RECT window, client;
    GetWindowRect(h, &window);
    GetClientRect(h, &client);
    const int width = static_cast<int>(window.right - window.left), height = static_cast<int>(client.bottom);
    const int count = static_cast<int>(grid.items.size());
    double aspect = 0;   // 縮圖的平均寬高比
    int known = 0;
    for (const HBITMAP image : grid.images) {
        BITMAP bm = {};
        if (image && GetObjectW(image, sizeof bm, &bm) && bm.bmHeight > 0) { aspect += static_cast<double>(bm.bmWidth) / bm.bmHeight; known++; }
    }
    aspect = known ? max(0.6, min(2.5, aspect / known)) : 1.4;
    const int label = 2 * S(17) + S(1);                       // 月份與檔名兩行
    const int sides = S(10), ends = S(10) + label;            // 縮圖以外的左右、上下空間
    const int minTall = S(46), minCell = S(72), maxWide = S(480), maxTall = S(360);

    Cells c = { 1, 1, 1, 0, 1, 0, 0 };
    double best = 0;
    for (int cols = 1; cols <= count; cols++) {
        const int rows = (count + cols - 1) / cols, w = width / cols, tall = height / rows;
        const double fit = min(min(static_cast<double>(w - sides), (tall - ends) * aspect), min(static_cast<double>(maxWide), maxTall * aspect));
        if (w >= minCell && fit >= minTall * aspect - 1 && fit > best + 0.5) {
            best = fit;
            c.cols = cols;
            c.rows = rows;
        }
    }
    if (best > 0) {
        c.w = min(width / c.cols, max(S(96), static_cast<int>(best) + S(32)));
        c.h = min(height / c.rows, static_cast<int>(best / aspect) + ends + S(8));
        c.visible = c.rows;
        c.y = max(0, (height - c.rows * c.h) / 2);
    } else {
        // 放不下：下限尺寸，預留捲軸寬度
        const int usable = width - GetSystemMetricsForDpi(SM_CXVSCROLL, static_cast<UINT>(g_dpi));
        c.cols = max(1, usable / S(96));
        c.w = max(1, usable / c.cols);
        c.h = minTall + ends;
        c.rows = (count + c.cols - 1) / c.cols;
        c.visible = max(1, height / c.h);
    }
    c.x = max(0, (static_cast<int>(client.right) - c.cols * c.w) / 2);
    return c;
}

RECT CellRect(HWND h, const Cells& c, int index) {
    const int x = c.x + (index % c.cols) * c.w, y = c.y + (index / c.cols - GridOf(h)->top) * c.h;
    return { x, y, x + c.w, y + c.h };
}

void GridScroll(HWND h, int top) {
    Grid& grid = *GridOf(h);
    const Cells c = Measure(h);
    grid.top = max(0, min(top, c.rows - c.visible));
    SCROLLINFO info = { sizeof info, SIF_RANGE | SIF_PAGE | SIF_POS };
    info.nMax = max(0, c.rows - 1);
    info.nPage = static_cast<UINT>(c.visible);
    info.nPos = grid.top;
    SetScrollInfo(h, SB_VERT, &info, TRUE);
    InvalidateRect(h, nullptr, FALSE);
}

// 依滑鼠位置更新插入點與自動捲動
void UpdateDrag() {
    const HWND h = g_drag.list;
    RECT client, window;
    GetClientRect(h, &client);
    GetWindowRect(h, &window);
    MapWindowPoints(HWND_DESKTOP, h, reinterpret_cast<POINT*>(&window), 2);
    const POINT at = g_drag.at;
    const bool inside = PtInRect(&window, at) != 0;
    const int count = static_cast<int>(SendMessageW(h, LB_GETCOUNT, 0, 0));
    const int height = static_cast<int>(SendMessageW(h, LB_GETITEMHEIGHT, 0, 0));
    const int first = static_cast<int>(SendMessageW(h, LB_GETTOPINDEX, 0, 0));
    g_drag.insert = inside && height > 0 ? min(count, first + (static_cast<int>(max(0L, at.y)) + height / 2) / height) : -1;
    g_drag.rowEnd = false;
    if (GridOf(h) && inside) {
        const Cells c = Measure(h);
        const int row = first / c.cols + max(0, static_cast<int>(at.y) - c.y) / c.h;
        const int col = min(c.cols, (max(0, static_cast<int>(at.x) - c.x) + c.w / 2) / c.w);
        g_drag.insert = min(count, row * c.cols + col);
        g_drag.rowEnd = col == c.cols;
    }
    // 靠近或超出上下緣時捲動
    int scroll = 0;
    if (at.x >= window.left && at.x < window.right) scroll = at.y < S(8) ? -1 : at.y >= client.bottom - S(8) ? 1 : 0;
    if (scroll != g_drag.scroll) {
        g_drag.scroll = scroll;
        if (scroll) SetTimer(h, kScrollTimer, 100, nullptr);
        else KillTimer(h, kScrollTimer);
    }
    SetCursor(LoadCursorW(nullptr, !inside ? IDC_NO : GridOf(h) ? IDC_SIZEALL : IDC_SIZENS));
    InvalidateRect(h, nullptr, FALSE);
}

// 拖曳相關訊息；回傳 true 表示已處理
bool DragMessage(HWND h, UINT m, WPARAM w, LPARAM l, UINT dropMessage, LRESULT& result) {
    result = 0;
    const POINT at = { static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)) };
    switch (m) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        // 不交給清單方塊本身，避免按住移動時改變選取項目
        SetFocus(h);
        const LRESULT hit = SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
        if (HIWORD(hit)) return true;
        const int item = LOWORD(hit);
        SendMessageW(h, LB_SETCURSEL, static_cast<WPARAM>(item), 0);
        SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), LBN_SELCHANGE), reinterpret_cast<LPARAM>(h));
        if (!g_dragLocked) {
            SetCapture(h);
            g_drag = Drag();
            g_drag.list = h;
            g_drag.from = item;
            g_drag.start = g_drag.at = at;
        }
        InvalidateRect(h, nullptr, FALSE);
        return true;
    }
    case WM_MOUSEMOVE:
        if (g_drag.list != h) return false;
        g_drag.at = at;
        if (!g_drag.active) {
            const UINT dpi = static_cast<UINT>(g_dpi);
            if (abs(at.x - g_drag.start.x) < GetSystemMetricsForDpi(SM_CXDRAG, dpi)
                && abs(at.y - g_drag.start.y) < GetSystemMetricsForDpi(SM_CYDRAG, dpi)) return true;
            g_drag.active = true;
            g_hotItem = -1;
        }
        UpdateDrag();
        return true;
    case WM_LBUTTONUP: {
        if (g_drag.list != h) return false;
        if (g_drag.active) {
            g_drag.at = at;
            UpdateDrag();
        }
        const Drag done = g_drag;
        EndDrag();
        if (done.active && done.insert >= 0) {
            const int to = done.insert > done.from ? done.insert - 1 : done.insert;
            if (to != done.from) SendMessageW(GetParent(h), dropMessage, static_cast<WPARAM>(done.from), to);
        }
        return true;
    }
    case WM_TIMER:
        if (w != kScrollTimer) return false;
        if (g_drag.list == h) {
            const int first = static_cast<int>(SendMessageW(h, LB_GETTOPINDEX, 0, 0));
            const int step = GridOf(h) ? Measure(h).cols : 1;
            SendMessageW(h, LB_SETTOPINDEX, static_cast<WPARAM>(max(0, first + g_drag.scroll * step)), 0);
            UpdateDrag();
        }
        return true;
    case WM_GETDLGCODE: {
        // 拖曳中的 Esc 留給清單，不當成對話框的取消
        const MSG* msg = reinterpret_cast<const MSG*>(l);
        if (g_drag.list != h || !msg || msg->message != WM_KEYDOWN || msg->wParam != VK_ESCAPE) return false;
        result = (GridOf(h) ? static_cast<LRESULT>(DLGC_WANTARROWS) : DefSubclassProc(h, m, w, l)) | DLGC_WANTMESSAGE;
        return true;
    }
    case WM_KEYDOWN:
        if (g_drag.list != h) return false;
        if (w == VK_ESCAPE) EndDrag();
        return true;   // 拖曳中不用按鍵改變選取
    case WM_CAPTURECHANGED: case WM_CANCELMODE: case LB_RESETCONTENT: case WM_NCDESTROY:
        if (g_drag.list == h) EndDrag();
        return false;
    default: return false;
    }
}

LRESULT CALLBACK ItemProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR dropMessage) {
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ItemProc, id);
    LRESULT handled = 0;
    if (DragMessage(h, m, w, l, static_cast<UINT>(dropMessage), handled)) return handled;
    if (m == WM_MOUSEMOVE) {
        const LRESULT at = SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
        SetHot(h, HIWORD(at) ? -1 : static_cast<int>(LOWORD(at)));
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
    } else if (m == WM_MOUSELEAVE || m == WM_MOUSEWHEEL || m == WM_VSCROLL || m == LB_RESETCONTENT) {
        SetHot(h, -1);
    }
    const LRESULT result = DefSubclassProc(h, m, w, l);
    if (m == WM_MOUSEWHEEL && g_drag.list == h && g_drag.active) UpdateDrag();
    if (m == WM_ENABLE) InvalidateRect(h, nullptr, FALSE);
    return result;
}

// 清單項目：一般、懸停、按下／選取、停用
void DrawListItem(const DRAWITEMSTRUCT* d) {
    const int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
    Buffer buffer(d->hDC, d->rcItem.left, d->rcItem.top, w, h);
    const RECT r = { 0, 0, w, h };
    const bool enabled = !(d->itemState & ODS_DISABLED) && IsWindowEnabled(d->hwndItem);
    const bool selected = (d->itemState & ODS_SELECTED) != 0;
    const bool item = d->itemID != static_cast<UINT>(-1);
    COLORREF face = kCard, ink = enabled ? kText : kDisabledText;
    if (selected) {
        if (!enabled) face = kDisabledFace;
        else if (GetCapture() == d->hwndItem && GetKeyState(VK_LBUTTON) < 0) { face = kAccent; ink = RGB(255, 255, 255); }
        else face = Tint(kAccent, 85);
    } else if (enabled && item && g_hotList == d->hwndItem && g_hotItem == static_cast<int>(d->itemID)) face = Tint(kAccent, 93);
    Fill(buffer.dc(), r, kCard);
    if (face != kCard) Panel(buffer.dc(), r, S(6), face);
    if (item) {
        const LRESULT n = SendMessageW(d->hwndItem, LB_GETTEXTLEN, d->itemID, 0);
        if (n > 0) {
            std::wstring t(static_cast<size_t>(n) + 1, L'\0');
            SendMessageW(d->hwndItem, LB_GETTEXT, d->itemID, reinterpret_cast<LPARAM>(&t[0]));
            RECT text = r;
            text.left += S(10);
            text.right -= S(6);
            Text(buffer.dc(), t.c_str(), text, ink, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, BaseFont());
        }
    }
    // 拖曳的插入位置：相鄰兩列邊界上的強調色橫線
    if (item && g_drag.active && g_drag.list == d->hwndItem) {
        const int index = static_cast<int>(d->itemID);
        if (g_drag.insert == index) Fill(buffer.dc(), { S(4), 0, w - S(4), S(2) }, kAccent);
        if (g_drag.insert == index + 1) Fill(buffer.dc(), { S(4), h - S(2), w - S(4), h }, kAccent);
    }
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) {
        RECT ring = r;
        InflateRect(&ring, -S(2), -S(2));
        SetTextColor(buffer.dc(), RGB(0, 0, 0));
        SetBkColor(buffer.dc(), RGB(255, 255, 255));
        DrawFocusRect(buffer.dc(), &ring);
    }
}

// 透明處以棋盤格呈現
void Checker(HDC dc, const RECT& r) {
    const int step = max(1, S(8));
    for (int y = r.top, row = 0; y < r.bottom; y += step, row++)
        for (int x = r.left, col = 0; x < r.right; x += step, col++) {
            const int right = min(x + step, static_cast<int>(r.right)), bottom = min(y + step, static_cast<int>(r.bottom));
            Fill(dc, { x, y, right, bottom }, ((row + col) % 2) ? RGB(226, 230, 234) : RGB(255, 255, 255));
        }
}

void PaintCell(HWND h, HDC dc, const RECT& r, int index, bool enabled) {
    const Grid& grid = *GridOf(h);
    const bool selected = grid.sel == index;
    RECT box = r;
    InflateRect(&box, -S(2), -S(2));
    COLORREF face = kCard, ink = enabled ? kText : kDisabledText;
    if (selected) face = enabled ? Tint(kAccent, 85) : kDisabledFace;
    else if (enabled && g_hotList == h && g_hotItem == index) face = Tint(kAccent, 93);
    if (face != kCard) Panel(dc, box, S(6), face, selected && enabled ? kAccent : CLR_INVALID, S(1));
    const int line = S(17);
    RECT area = { box.left + S(3), box.top + S(3), box.right - S(3), box.bottom - 2 * line - S(1) };
    const HBITMAP image = index < static_cast<int>(grid.images.size()) ? grid.images[static_cast<size_t>(index)] : nullptr;
    BITMAP bm = {};
    if (image && GetObjectW(image, sizeof bm, &bm) && bm.bmBits) {
        // 快取的大圖以高品質縮放畫到目前的格子大小，不重新解碼
        const double ratio = min(static_cast<double>(area.right - area.left) / bm.bmWidth, static_cast<double>(area.bottom - area.top) / bm.bmHeight);
        const int w = max(1, static_cast<int>(bm.bmWidth * ratio)), tall = max(1, static_cast<int>(bm.bmHeight * ratio));
        const int x = (area.left + area.right - w) / 2, y = (area.top + area.bottom - tall) / 2;
        const RECT shown = { x, y, x + w, y + tall };
        Checker(dc, shown);
        Gdiplus::Bitmap source(bm.bmWidth, bm.bmHeight, bm.bmWidth * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bm.bmBits));
        Gdiplus::Graphics g(dc);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(&source, x, y, w, tall);
    } else {
        Text(dc, L"無法顯示", area, kDisabledText, DT_CENTER | DT_VCENTER | DT_SINGLELINE, BaseFont());
    }
    const std::wstring& text = grid.items[static_cast<size_t>(index)];
    const size_t cut = text.find(L'\u3000');
    RECT month = { box.left + S(3), area.bottom, box.right - S(3), area.bottom + line };
    RECT name = { month.left, month.bottom, month.right, month.bottom + line };
    const UINT format = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
    // 月份清單放不下時改用緊湊寫法（1,4,7,10月）
    std::wstring months = text.substr(0, cut);
    SIZE size = {};
    const HGDIOBJ previous = SelectObject(dc, BoldFont());
    GetTextExtentPoint32W(dc, months.c_str(), static_cast<int>(months.size()), &size);
    SelectObject(dc, previous);
    if (size.cx > month.right - month.left) {
        std::wstring compact;
        for (const wchar_t c : months)
            if (c != L' ') compact += c == L'、' ? L',' : c;
        months = compact;
    }
    Text(dc, months.c_str(), month, ink, format, BoldFont());
    if (cut != std::wstring::npos) Text(dc, text.substr(cut + 1).c_str(), name, ink, format, BaseFont());
    if (selected && GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        RECT ring = box;
        InflateRect(&ring, -S(2), -S(2));
        SetTextColor(dc, RGB(0, 0, 0));
        SetBkColor(dc, RGB(255, 255, 255));
        DrawFocusRect(dc, &ring);
    }
}

void PaintGrid(HWND h, HDC target) {
    RECT client;
    GetClientRect(h, &client);
    if (client.right <= 0 || client.bottom <= 0) return;
    Buffer buffer(target, 0, 0, client.right, client.bottom);
    HDC dc = buffer.dc();
    Fill(dc, client, kCard);
    const Grid& grid = *GridOf(h);
    const Cells c = Measure(h);
    const int count = static_cast<int>(grid.items.size());
    const bool enabled = IsWindowEnabled(h) != 0;
    for (int i = grid.top * c.cols; i < count; i++) {
        const RECT r = CellRect(h, c, i);
        if (r.top >= client.bottom) break;
        PaintCell(h, dc, r, i, enabled);
    }
    // 拖曳的插入位置：兩個縮圖之間的強調色直線
    if (g_drag.active && g_drag.list == h && g_drag.insert >= 0 && count) {
        const bool after = g_drag.rowEnd || g_drag.insert >= count;
        const RECT r = CellRect(h, c, after ? g_drag.insert - 1 : g_drag.insert);
        const int x = after ? r.right - S(3) : r.left;
        Fill(dc, { x, r.top + S(4), x + S(3), r.bottom - S(4) }, kAccent);
    }
}

void GridSelect(HWND h, int index) {
    Grid& grid = *GridOf(h);
    const Cells c = Measure(h);
    grid.sel = index >= 0 && index < static_cast<int>(grid.items.size()) ? index : -1;
    int top = grid.top;
    if (grid.sel >= 0) {
        const int row = grid.sel / c.cols;
        if (row < top) top = row;
        else if (row >= top + c.visible) top = row - c.visible + 1;
    }
    GridScroll(h, top);
}

LRESULT CALLBACK GridProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new Grid));
    Grid* grid = reinterpret_cast<Grid*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!grid) return DefWindowProcW(h, m, w, l);
    LRESULT handled = 0;
    if (DragMessage(h, m, w, l, grid->dropMessage, handled)) return handled;
    const int count = static_cast<int>(grid->items.size());
    const int index = static_cast<int>(w);
    switch (m) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        delete grid;
        break;
    case LB_ADDSTRING:
        grid->items.push_back(reinterpret_cast<const wchar_t*>(l));
        GridScroll(h, grid->top);
        return count;
    case LB_RESETCONTENT:
        grid->items.clear();
        grid->images.clear();
        grid->sel = -1;
        if (g_hotList == h) g_hotList = nullptr;
        GridScroll(h, 0);
        return 0;
    case LB_GETCOUNT: return count;
    case LB_GETCURSEL: return grid->sel;
    case LB_SETCURSEL: GridSelect(h, index); return 0;
    case LB_GETTEXTLEN: return index >= 0 && index < count ? static_cast<LRESULT>(grid->items[static_cast<size_t>(index)].size()) : LB_ERR;
    case LB_GETTEXT:
        if (index < 0 || index >= count) return LB_ERR;
        wcscpy_s(reinterpret_cast<wchar_t*>(l), grid->items[static_cast<size_t>(index)].size() + 1, grid->items[static_cast<size_t>(index)].c_str());
        return static_cast<LRESULT>(grid->items[static_cast<size_t>(index)].size());
    case LB_GETITEMHEIGHT: return Measure(h).h;
    case LB_GETITEMRECT:
        if (index < 0 || index >= count) return LB_ERR;
        *reinterpret_cast<RECT*>(l) = CellRect(h, Measure(h), index);
        return 0;
    case LB_GETTOPINDEX: return static_cast<LRESULT>(grid->top) * Measure(h).cols;
    case LB_SETTOPINDEX: GridScroll(h, index / Measure(h).cols); return 0;
    case LB_ITEMFROMPOINT: {
        const Cells c = Measure(h);
        const int x = static_cast<short>(LOWORD(l)) - c.x, y = static_cast<short>(HIWORD(l)) - c.y;
        const int at = x >= 0 && y >= 0 && x / c.w < c.cols ? (grid->top + y / c.h) * c.cols + x / c.w : -1;
        return at >= 0 && at < count ? MAKELRESULT(at, 0) : MAKELRESULT(0, 1);
    }
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_KEYDOWN: {
        const Cells c = Measure(h);
        int to = grid->sel;
        if (w == VK_LEFT) to--;
        else if (w == VK_RIGHT) to++;
        else if (w == VK_UP) to -= c.cols;
        else if (w == VK_DOWN) to += c.cols;
        else if (w == VK_PRIOR) to -= c.cols * c.visible;
        else if (w == VK_NEXT) to += c.cols * c.visible;
        else if (w == VK_HOME) to = 0;
        else if (w == VK_END) to = count - 1;
        else break;
        if (!count) return 0;
        to = grid->sel < 0 ? 0 : max(0, min(to, count - 1));
        if (to != grid->sel) {
            GridSelect(h, to);
            SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), LBN_SELCHANGE), reinterpret_cast<LPARAM>(h));
        }
        return 0;
    }
    case WM_VSCROLL: {
        const Cells c = Measure(h);
        int top = grid->top;
        switch (LOWORD(w)) {
        case SB_LINEUP: top--; break;
        case SB_LINEDOWN: top++; break;
        case SB_PAGEUP: top -= c.visible; break;
        case SB_PAGEDOWN: top += c.visible; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: top = HIWORD(w); break;
        default: break;
        }
        GridScroll(h, top);
        return 0;
    }
    case WM_MOUSEWHEEL:
        g_hotItem = -1;
        GridScroll(h, grid->top + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1));
        if (g_drag.list == h && g_drag.active) UpdateDrag();
        return 0;
    case WM_MOUSEMOVE: {
        const LRESULT at = SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
        SetHot(h, HIWORD(at) ? -1 : static_cast<int>(LOWORD(at)));
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: SetHot(h, -1); return 0;
    case WM_SIZE: GridSelect(h, grid->sel); return 0;   // 重新排列後選取項目仍可見
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_ENABLE: case WM_UPDATEUISTATE:
        InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintGrid(h, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: PaintGrid(h, reinterpret_cast<HDC>(w)); return 0;
    default: break;
    }
    return DefWindowProcW(h, m, w, l);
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

void DrawPng(HDC dc, HINSTANCE inst, int id, const RECT& r) {
    const HRSRC found = FindResourceW(inst, MAKEINTRESOURCEW(id), RT_RCDATA);
    const HGLOBAL loaded = found ? LoadResource(inst, found) : nullptr;
    if (!loaded) return;
    IStream* stream = SHCreateMemStream(static_cast<const BYTE*>(LockResource(loaded)), SizeofResource(inst, found));
    if (!stream) return;
    {
        Gdiplus::Bitmap image(stream);
        Gdiplus::Graphics g(dc);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(&image, static_cast<INT>(r.left), static_cast<INT>(r.top), static_cast<INT>(r.right - r.left), static_cast<INT>(r.bottom - r.top));
    }
    stream->Release();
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
    if (d->CtlType == ODT_LISTBOX) { DrawListItem(d); return; }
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
    if (m->CtlType == ODT_LISTBOX) m->itemHeight = static_cast<UINT>(S(24));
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

void TrackList(HWND list, UINT dropMessage) {
    if (Grid* grid = GridOf(list)) grid->dropMessage = dropMessage;
    else SetWindowSubclass(list, ItemProc, kItemSubId, dropMessage);
}

const wchar_t* const kGridClass = L"OfficeCalendar_Grid";

void RegisterGrid(HINSTANCE inst) {
    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = GridProc;
    wc.hInstance = inst;
    wc.lpszClassName = kGridClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&wc);
}

void SetThumbnails(HWND h, const std::vector<HBITMAP>& images) {
    if (Grid* grid = GridOf(h)) {
        grid->images = images;
        GridScroll(h, grid->top);   // 寬高比改變會影響排列
    }
}

void LockDrag(bool locked) {
    g_dragLocked = locked;
    if (locked) EndDrag();
}

}  // namespace ui
