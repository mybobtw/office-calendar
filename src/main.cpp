// 辦公日曆表產生器（Win32 GUI）：匯入 CSV、程式內預覽、匯出 HTML／PDF、命令列匯出
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <process.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "calendar.h"
#include "export.h"
#include "preview.h"
#include "store.h"
#include "watermark.h"
#include "version.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using std::wstring;

namespace {

const wchar_t* const kClass = L"OfficeCalendar_Main";
const wchar_t* const kViewClass = L"OfficeCalendar_Preview";
const wchar_t* const kTitle = L"辦公日曆表產生器";
const UINT WM_APP_DONE = WM_APP + 2, WM_APP_SHOW = WM_APP + 3, WM_APP_ENV = WM_APP + 4, WM_APP_PREVIEW = WM_APP + 5, WM_APP_NOTICE = WM_APP + 6;

enum {
    ID_TAB = 100,
    ID_YEAR = 110, ID_IMPORT, ID_OUTDIR, ID_BROWSE, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_OPENDIR, ID_TOTALS,
    ID_STATUS = 150, ID_LOGO, ID_APPNAME, ID_VERSION,
    ID_PV_PREV = 160, ID_PV_NEXT, ID_PV_VIEW, ID_PV_MODE, ID_PV_RANGE,
    ID_WM_IMPORT = 170, ID_WM_REMOVE, ID_WM_NAME, ID_WM_OPACITY, ID_WM_FIT, ID_DATAPATH
};

const COLORREF kBlue = RGB(0, 120, 215), kGreen = RGB(16, 137, 62), kOrange = RGB(202, 80, 16),
               kPurple = RGB(136, 23, 152), kTeal = RGB(0, 130, 153), kGray = RGB(96, 96, 96);
const COLORREF kTabColor[2] = { RGB(194, 24, 91), RGB(46, 125, 50) };
const wchar_t* const kTabName[2] = { L"行事曆", L"行事曆預覽" };
enum { kPageCalendar, kPagePreview };

// 背景工作使用的底圖設定
struct WmChoice {
    bool use = false;
    std::string bytes;
    int opacity = oc::kOpacityDefault;
    bool cover = true;
};

struct Job {
    bool hasCalendar = false;
    oc::Calendar calendar;
    wstring outDir, edge;
    bool html = false, pdf = false;
    WmChoice wm;
};
struct Preview {
    int year = 0;
    std::vector<std::string> pages;   // 各頁的 BMP
    int months = 6;                   // 每頁月數
    wstring message;                  // 沒有頁面時顯示的說明
};
struct JobResult {
    int code = 0;
    wstring message;
};

HINSTANCE g_inst;
HWND g_wnd, g_tab;
HFONT g_font, g_fontBold;
oc::AppData g_data;
oc::Settings& g_set = g_data.settings;
wstring g_dataDir, g_dataPath, g_exePath, g_edgeOverride, g_notice;
bool g_fallback = false, g_readOnly = false;
bool g_exiting = false, g_busy = false;
HANDLE g_mutex = nullptr;                // 單一執行個體
HANDLE g_worker = nullptr;
std::mutex g_resMx;
JobResult g_result;
std::vector<std::pair<HWND, int>> g_pageCtl;
HANDLE g_pvWorker = nullptr;
bool g_pvBusy = false, g_pvAgain = false;
const int kViewMonths[4] = { 1, 3, 6, 12 };
int g_pvMonth = 0;                    // 目前顯示頁的第一個月（0 起）
Preview g_preview, g_pvResult;        // g_pvResult 由背景執行緒寫入（g_resMx 保護）

void RequestPreview();

// ================= 控制項工具 =================
HWND H(int id) { return GetDlgItem(g_wnd, id); }
void SetTxt(int id, const wstring& s) { SetWindowTextW(H(id), s.c_str()); }
wstring Txt(int id) {
    int n = GetWindowTextLengthW(H(id));
    wstring s(static_cast<size_t>(n) + 1, L'\0');
    n = GetWindowTextW(H(id), &s[0], n + 1);
    s.resize(static_cast<size_t>(n));
    return s;
}
int ComboSel(int id) { return static_cast<int>(SendMessageW(H(id), CB_GETCURSEL, 0, 0)); }
void ComboAdd(int id, const wstring& s) { SendMessageW(H(id), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str())); }
bool Checked(int id) { return SendMessageW(H(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
void SetChecked(int id, bool b) { SendMessageW(H(id), BM_SETCHECK, b ? BST_CHECKED : BST_UNCHECKED, 0); }
void Status(const wstring& s) { SetTxt(ID_STATUS, s); }

// ================= 資料檔 =================
bool SaveSettings() {
    wstring err;
    if (g_readOnly) err = L"資料檔無法安全寫入";
    else if (oc::SaveData(g_dataPath, g_data, err)) return true;
    if (g_wnd) Status(L"儲存失敗：" + err);
    return false;
}

void LoadSettings() {
    bool fallback = false;
    g_dataPath = oc::ChooseDataPath(g_exePath, g_dataDir, fallback);
    g_fallback = fallback;
    const oc::LoadState state = oc::LoadData(g_dataPath, g_dataDir, g_data, g_notice);
    g_readOnly = state == oc::LoadState::Unreadable;
    if (g_set.outDir.empty()) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) g_set.outDir = p;
        CoTaskMemFree(p);
    }
    if (!g_readOnly && state != oc::LoadState::Loaded && !SaveSettings()) g_notice += L"\r\n無法建立資料檔：" + g_dataPath;
}

HWND Make(int page, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_wnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_inst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    if (page >= 0) g_pageCtl.push_back({ c, page });
    return c;
}
void Label(int page, const wchar_t* t, int x, int y, int w) { Make(page, L"STATIC", t, SS_LEFT, x, y, w, 22, 0); }
void Button(int page, const wchar_t* t, int x, int y, int w, int id) { Make(page, L"BUTTON", t, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 32, id); }
void Combo(int page, int x, int y, int w, int id) { Make(page, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x, y, w, 260, id); }

void ShowPage(int page) {
    for (auto& c : g_pageCtl) ShowWindow(c.first, c.second == page ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_wnd, nullptr, TRUE);
}

// ================= 畫面更新 =================
void RefreshTotals() {
    const auto it = g_data.calendars.find(g_set.year);
    if (it == g_data.calendars.end()) { SetTxt(ID_TOTALS, L"尚未匯入任何年度的 CSV，請按「匯入 CSV」"); return; }
    SetTxt(ID_TOTALS, L"全年上班 " + std::to_wstring(it->second.work) + L" 天／放假 " + std::to_wstring(it->second.off) + L" 天");
}

void FillYears() {
    std::vector<int> years;
    for (const auto& item : g_data.calendars) years.push_back(item.first);
    SendMessageW(H(ID_YEAR), CB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < years.size(); i++) {
        ComboAdd(ID_YEAR, std::to_wstring(years[i] - 1911) + L" 年（" + std::to_wstring(years[i]) + L"）");
        SendMessageW(H(ID_YEAR), CB_SETITEMDATA, i, years[i]);
        if (years[i] == g_set.year) sel = static_cast<int>(i);
    }
    if (sel < 0 && !years.empty()) sel = static_cast<int>(years.size()) - 1;
    g_set.year = sel < 0 ? 0 : years[static_cast<size_t>(sel)];
    SendMessageW(H(ID_YEAR), CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    RefreshTotals();
}

void ShowMain() {
    ShowWindow(g_wnd, SW_SHOW);
    ShowWindow(g_wnd, SW_RESTORE);
    SetForegroundWindow(g_wnd);
}

// ================= 檔案對話框 =================
bool PickFolder(wstring& out) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    bool ok = false;
    if (SUCCEEDED(d->Show(g_wnd))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; }
            it->Release();
        }
    }
    d->Release();
    return ok;
}

bool PickFile(const wchar_t* filter, const wchar_t* title, wstring& out) {
    wchar_t buf[2048] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g_wnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 2048;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = buf;
    return true;
}

void ImportCsv() {
    wstring path, err;
    if (!PickFile(L"CSV 檔案 (*.csv)\0*.csv\0所有檔案\0*.*\0", L"匯入行事曆 CSV", path)) return;
    std::string bytes;
    oc::Calendar cal;
    if (!oc::ReadFileAll(path, bytes, err) || !oc::ParseCsv(bytes, cal, err)) {
        MessageBoxW(g_wnd, (L"匯入失敗：\r\n" + err).c_str(), kTitle, MB_OK | MB_ICONWARNING);
        Status(L"匯入失敗");
        return;
    }
    if (g_data.calendars.count(cal.year)) {
        wstring q = std::to_wstring(cal.year - 1911) + L" 年的資料已經匯入過，要以新檔案取代嗎？";
        if (MessageBoxW(g_wnd, q.c_str(), kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    const oc::AppData before = g_data;
    g_data.calendars[cal.year] = cal;
    g_set.year = cal.year;
    if (!SaveSettings()) {
        g_data = before;
        MessageBoxW(g_wnd, (L"無法儲存匯入的資料：\r\n" + g_dataPath).c_str(), kTitle, MB_OK | MB_ICONWARNING);
        return;
    }
    FillYears();
    RequestPreview();
    Status(L"已匯入 " + std::to_wstring(cal.year - 1911) + L" 年行事曆");
}

// ================= 底圖（浮水印） =================
WmChoice CurrentWm() { return { !g_set.wmName.empty(), g_data.wmBytes, g_set.wmOpacity, g_set.wmCover }; }

// 驗證已保存的底圖；未設定時 wm 保持空指標
bool LoadStoredWm(const WmChoice& choice, oc::Watermark& store, const oc::Watermark*& wm, wstring& err) {
    wm = nullptr;
    if (!choice.use) return true;
    if (!oc::CheckImage(choice.bytes, store, err)) { err = L"底圖無法讀取，請重新匯入或移除底圖：" + err; return false; }
    store.opacity = choice.opacity;
    store.cover = choice.cover;
    wm = &store;
    return true;
}

void RefreshWm() {
    SetTxt(ID_WM_NAME, g_set.wmName.empty() ? wstring(L"（未設定底圖）") : g_set.wmName);
    EnableWindow(H(ID_WM_REMOVE), !g_set.wmName.empty());
}

void ImportWatermark() {
    wstring path, err;
    if (!PickFile(L"圖片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0所有檔案\0*.*\0", L"匯入底圖", path)) return;
    oc::Watermark image;
    if (!oc::LoadImageFile(path, image, err)) {
        MessageBoxW(g_wnd, (L"匯入底圖失敗：\r\n" + err).c_str(), kTitle, MB_OK | MB_ICONWARNING);
        Status(L"匯入底圖失敗");
        return;
    }
    const oc::AppData before = g_data;
    g_data.wmBytes = image.bytes;
    g_set.wmName = path.substr(path.find_last_of(L"\\/") + 1);
    if (!SaveSettings()) { g_data = before; return; }
    RefreshWm();
    RequestPreview();
    Status(L"已匯入底圖 " + g_set.wmName);
}

void RemoveWatermark() {
    const oc::AppData before = g_data;
    g_data.wmBytes.clear();
    g_set.wmName.clear();
    if (!SaveSettings()) { g_data = before; return; }
    RefreshWm();
    RequestPreview();
    Status(L"已移除底圖");
}

// ================= 背景匯出 =================
unsigned __stdcall Worker(void* p) {
    std::unique_ptr<Job> job(static_cast<Job*>(p));
    JobResult r;
    wstring err;
    oc::Watermark store;
    const oc::Watermark* wm = nullptr;
    if (!job->hasCalendar) { r.code = oc::kExportBadCsv; r.message = L"尚未匯入 CSV"; }
    else if (!LoadStoredWm(job->wm, store, wm, err)) { r.code = oc::kExportBadCsv; r.message = err; }
    else r.code = oc::ExportAll(job->calendar, job->outDir, job->html, job->pdf, job->edge, r.message, wm);
    { std::lock_guard<std::mutex> lock(g_resMx); g_result = r; }
    PostMessageW(g_wnd, WM_APP_DONE, 0, 0);
    return 0;
}

void SetBusy(bool busy) {
    g_busy = busy;
    for (int id : { ID_IMPORT, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_WM_IMPORT }) EnableWindow(H(id), !busy);
}

void StartExport(bool html, bool pdf) {
    if (g_busy) return;
    g_set.outDir = Txt(ID_OUTDIR);
    SaveSettings();
    std::unique_ptr<Job> job(new Job);
    const auto found = g_data.calendars.find(g_set.year);
    job->hasCalendar = found != g_data.calendars.end();
    if (job->hasCalendar) job->calendar = found->second;
    job->outDir = g_set.outDir;
    job->edge = g_edgeOverride;
    job->html = html;
    job->pdf = pdf;
    job->wm = CurrentWm();
    if (job->outDir.empty()) { Status(L"請先指定匯出資料夾"); return; }
    if (g_worker) { CloseHandle(g_worker); g_worker = nullptr; }
    SetBusy(true);
    Status(L"匯出中…");
    unsigned tid = 0;
    g_worker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Worker, job.get(), 0, &tid));
    if (g_worker) static_cast<void>(job.release());
    else { SetBusy(false); Status(L"無法啟動背景工作"); }
}

void OnDone() {
    JobResult r;
    { std::lock_guard<std::mutex> lock(g_resMx); r = g_result; }
    SetBusy(false);
    Status(r.message);
    if (r.code != oc::kExportOk) MessageBoxW(g_wnd, r.message.c_str(), kTitle, MB_OK | MB_ICONWARNING);
}

// ================= 程式內預覽 =================
// 預覽區的視窗文字同時作為狀態（畫面訊息與測試用）
wstring RangeText(int month, int months) {
    if (months == 1) return std::to_wstring(month + 1) + L" 月";
    if (months == 3) return L"第 " + std::to_wstring(month / 3 + 1) + L" 季（" + std::to_wstring(month + 1) + L"–" + std::to_wstring(month + 3) + L" 月）";
    if (months == 6) return month ? L"下半年" : L"上半年";
    return L"全年";
}

void UpdateView() {
    const int months = g_set.previewMonths;
    g_pvMonth = g_pvMonth / months * months;
    const bool any = g_data.calendars.count(g_set.year) != 0;
    wstring t = g_preview.message;
    if (!g_preview.pages.empty()) t = L"行事曆預覽 " + std::to_wstring(g_preview.year) + L" " + RangeText(g_pvMonth, months);
    SetTxt(ID_PV_VIEW, t);
    SetTxt(ID_PV_RANGE, any ? std::to_wstring(g_set.year - 1911) + L" 年 " + RangeText(g_pvMonth, months) : wstring());
    SetTxt(ID_PV_PREV, months == 1 ? L"上個月" : months == 3 ? L"上一季" : months == 6 ? L"上半年" : L"上一頁");
    SetTxt(ID_PV_NEXT, months == 1 ? L"下個月" : months == 3 ? L"下一季" : months == 6 ? L"下半年" : L"下一頁");
    EnableWindow(H(ID_PV_PREV), any && g_pvMonth > 0);
    EnableWindow(H(ID_PV_NEXT), any && g_pvMonth + months < 12);
    InvalidateRect(H(ID_PV_VIEW), nullptr, FALSE);
    InvalidateRect(H(ID_PV_PREV), nullptr, TRUE);
    InvalidateRect(H(ID_PV_NEXT), nullptr, TRUE);
}

struct PreviewJob {
    int year = 0;
    oc::Calendar calendar;
    wstring edge;
    WmChoice wm;
    int months = 6;
};

void BuildPreview(const PreviewJob& job, Preview& out) {
    std::string html, pdf;
    wstring warning, err;
    oc::Watermark store;
    const oc::Watermark* wm = nullptr;
    if (!LoadStoredWm(job.wm, store, wm, err) || !oc::RenderHtml(job.calendar, html, warning, err, wm, job.months)) {
        out.message = L"預覽產生失敗：" + err;
        return;
    }
    wstring edge = oc::FindEdge(job.edge);
    if (edge.empty()) {
        out.message = L"找不到 Microsoft Edge，無法在程式內顯示預覽。\r\n請在命令提示字元執行：winget install Microsoft.Edge";
        return;
    }
    // 頁數越多，單頁解析度越低，以控制記憶體用量
    const unsigned width = job.months == 1 ? 1600 : job.months == 3 ? 2000 : job.months == 6 ? 2200 : 2600;
    wchar_t temp[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    wstring path = wstring(temp, n <= MAX_PATH ? n : 0) + L"office-calendar_preview_" + std::to_wstring(GetCurrentProcessId()) + L".pdf";
    if (!oc::ExportPdf(edge, html, path, err) || !oc::ReadFileAll(path, pdf, err, 256 * 1024 * 1024) || !oc::RenderPdfPages(pdf, width, static_cast<unsigned>(12 / job.months), out.pages, err)) {
        out.pages.clear();
        out.message = L"預覽產生失敗：" + err;
    }
    DeleteFileW(path.c_str());
}

unsigned __stdcall PreviewWorker(void* p) {
    std::unique_ptr<PreviewJob> job(static_cast<PreviewJob*>(p));
    Preview r;
    r.year = job->year;
    r.months = job->months;
    BuildPreview(*job, r);
    { std::lock_guard<std::mutex> lock(g_resMx); g_pvResult = std::move(r); }
    PostMessageW(g_wnd, WM_APP_PREVIEW, 0, 0);
    return 0;
}

// 重新產生預覽；產生中又有新要求時，完成後再做一次
void RequestPreview() {
    if (g_exiting) return;
    g_preview = Preview();
    if (!g_data.calendars.count(g_set.year)) {
        g_preview.message = L"尚未匯入 CSV，請到「行事曆」頁按「匯入 CSV」。";
        UpdateView();
        return;
    }
    g_preview.message = L"產生中…";
    UpdateView();
    if (g_pvBusy) { g_pvAgain = true; return; }
    if (g_pvWorker) { CloseHandle(g_pvWorker); g_pvWorker = nullptr; }
    std::unique_ptr<PreviewJob> job(new PreviewJob);
    job->year = g_set.year;
    job->calendar = g_data.calendars[g_set.year];
    job->edge = g_edgeOverride;
    job->wm = CurrentWm();
    job->months = g_set.previewMonths;
    unsigned tid = 0;
    g_pvWorker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, PreviewWorker, job.get(), 0, &tid));
    if (g_pvWorker) { static_cast<void>(job.release()); g_pvBusy = true; }
    else { g_preview.message = L"無法啟動背景工作"; UpdateView(); }
}

void OnPreviewDone() {
    g_pvBusy = false;
    if (g_pvAgain) { g_pvAgain = false; RequestPreview(); return; }
    { std::lock_guard<std::mutex> lock(g_resMx); g_preview = std::move(g_pvResult); }
    UpdateView();
}

LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT) {
        PAINTSTRUCT ps;
        HDC screen = m == WM_PAINT ? BeginPaint(h, &ps) : reinterpret_cast<HDC>(w);
        RECT r;
        GetClientRect(h, &r);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bm = CreateCompatibleBitmap(screen, r.right > 0 ? r.right : 1, r.bottom > 0 ? r.bottom : 1);
        HGDIOBJ old = SelectObject(dc, bm);
        HBRUSH back = CreateSolidBrush(RGB(236, 239, 241));
        FillRect(dc, &r, back);
        DeleteObject(back);
        const size_t page = static_cast<size_t>(g_pvMonth / g_preview.months);
        if (page < g_preview.pages.size()) {
            RECT area = r;
            InflateRect(&area, -6, -6);
            oc::DrawBmp(dc, g_preview.pages[page], area);
        } else {
            HGDIOBJ of = SelectObject(dc, g_font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(31, 58, 95));
            RECT t = r;
            InflateRect(&t, -16, -16);
            RECT calc = t;
            DrawTextW(dc, g_preview.message.c_str(), -1, &calc, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
            if (calc.bottom - calc.top < t.bottom - t.top) t.top += ((t.bottom - t.top) - (calc.bottom - calc.top)) / 2;
            DrawTextW(dc, g_preview.message.c_str(), -1, &t, DT_CENTER | DT_WORDBREAK);
            SelectObject(dc, of);
        }
        BitBlt(screen, 0, 0, r.right, r.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bm);
        DeleteDC(dc);
        if (m == WM_PAINT) EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// 依視窗大小調整頁籤、預覽區與狀態列
void Layout() {
    RECT r;
    GetClientRect(g_wnd, &r);
    MoveWindow(g_tab, 8, 68, r.right - 16, 32, TRUE);
    MoveWindow(H(ID_PV_VIEW), 8, 146, r.right - 16, r.bottom - 146 - 32, TRUE);
    MoveWindow(H(ID_STATUS), 24, r.bottom - 26, r.right - 40, 22, TRUE);
    InvalidateRect(g_wnd, nullptr, TRUE);
}

// ================= 建立介面 =================
void BuildUi() {
    HWND logo = Make(-1, L"STATIC", L"", SS_ICON | SS_REALSIZEIMAGE, 16, 10, 48, 48, ID_LOGO);
    SendMessageW(logo, STM_SETICON, reinterpret_cast<WPARAM>(LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 48, 48, LR_SHARED)), 0);
    HWND name = Make(-1, L"STATIC", kTitle, SS_LEFT, 78, 14, 400, 22, ID_APPNAME);
    SendMessageW(name, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBold), TRUE);
    Make(-1, L"STATIC", L"版本 " VER_WSTR, SS_LEFT, 78, 38, 400, 22, ID_VERSION);

    g_tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | TCS_OWNERDRAWFIXED | TCS_FIXEDWIDTH | WS_TABSTOP,
                            8, 68, 624, 32, g_wnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TAB)), g_inst, nullptr);
    SendMessageW(g_tab, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    TabCtrl_SetItemSize(g_tab, 110, 28);
    for (int i = 0; i < 2; i++) {
        TCITEMW t = {};
        t.mask = TCIF_TEXT;
        t.pszText = const_cast<LPWSTR>(kTabName[i]);
        TabCtrl_InsertItem(g_tab, i, &t);
    }

    Label(kPagePreview, L"顯示", 24, 113, 40);
    Combo(kPagePreview, 68, 110, 110, ID_PV_MODE);
    Button(kPagePreview, L"上半年", 194, 108, 100, ID_PV_PREV);
    Button(kPagePreview, L"下半年", 304, 108, 100, ID_PV_NEXT);
    Make(kPagePreview, L"STATIC", L"", SS_LEFT, 420, 113, 200, 22, ID_PV_RANGE);
    Make(kPagePreview, kViewClass, L"", 0, 8, 146, 624, 220, ID_PV_VIEW);

    Label(kPageCalendar, L"年度", 24, 122, 90);
    Combo(kPageCalendar, 120, 118, 200, ID_YEAR);
    Button(kPageCalendar, L"匯入 CSV", 340, 114, 120, ID_IMPORT);
    Make(kPageCalendar, L"STATIC", L"", SS_LEFT, 120, 160, 490, 22, ID_TOTALS);
    Label(kPageCalendar, L"匯出資料夾", 24, 204, 90);
    Make(kPageCalendar, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 120, 202, 396, 24, ID_OUTDIR);
    Button(kPageCalendar, L"瀏覽", 526, 198, 90, ID_BROWSE);
    Button(kPageCalendar, L"匯出 HTML", 120, 256, 116, ID_EXP_HTML);
    Button(kPageCalendar, L"匯出 PDF", 246, 256, 116, ID_EXP_PDF);
    Button(kPageCalendar, L"開啟瀏覽器預覽", 372, 256, 116, ID_PREVIEW);
    Button(kPageCalendar, L"開啟資料夾", 498, 256, 116, ID_OPENDIR);

    Label(kPageCalendar, L"底圖浮水印", 24, 310, 90);
    Button(kPageCalendar, L"匯入底圖", 120, 304, 116, ID_WM_IMPORT);
    Button(kPageCalendar, L"移除底圖", 246, 304, 116, ID_WM_REMOVE);
    Make(kPageCalendar, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 374, 310, 250, 22, ID_WM_NAME);
    Label(kPageCalendar, L"不透明度", 24, 352, 90);
    Combo(kPageCalendar, 120, 348, 100, ID_WM_OPACITY);
    Label(kPageCalendar, L"顯示方式", 246, 352, 70);
    Combo(kPageCalendar, 322, 348, 100, ID_WM_FIT);

    Make(kPageCalendar, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS, 24, 386, 600, 22, ID_DATAPATH);
    SetTxt(ID_DATAPATH, (g_fallback ? L"設定檔（程式資料夾無法寫入）：" : L"設定檔：") + g_dataPath);

    Make(-1, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS, 24, 370, 600, 22, ID_STATUS);

    for (int v = oc::kOpacityMin; v <= oc::kOpacityMax; v += 5) {
        ComboAdd(ID_WM_OPACITY, std::to_wstring(v) + L"%");
        if (v <= g_set.wmOpacity) SendMessageW(H(ID_WM_OPACITY), CB_SETCURSEL, static_cast<WPARAM>((v - oc::kOpacityMin) / 5), 0);
    }
    ComboAdd(ID_WM_FIT, L"填滿");
    ComboAdd(ID_WM_FIT, L"置中");
    SendMessageW(H(ID_WM_FIT), CB_SETCURSEL, g_set.wmCover ? 0 : 1, 0);
    RefreshWm();
    for (int i = 0; i < 4; i++) {
        ComboAdd(ID_PV_MODE, std::to_wstring(kViewMonths[i]) + L" 個月");
        if (kViewMonths[i] == g_set.previewMonths) SendMessageW(H(ID_PV_MODE), CB_SETCURSEL, static_cast<WPARAM>(i), 0);
    }
    SetTxt(ID_OUTDIR, g_set.outDir);
    FillYears();
    ShowPage(kPageCalendar);
    Layout();
    RequestPreview();
}

// ================= 指令處理 =================
void DoExit() {
    if (g_exiting) return;
    g_exiting = true;
    ShowWindow(g_wnd, SW_HIDE);
    g_set.outDir = Txt(ID_OUTDIR);
    SaveSettings();
    // 先放開單一執行個體鎖，等背景工作收尾時仍可再次啟動；之後不再寫入資料檔
    if (g_mutex) { CloseHandle(g_mutex); g_mutex = nullptr; }
    if (g_worker) WaitForSingleObject(g_worker, 90000);
    if (g_pvWorker) WaitForSingleObject(g_pvWorker, 90000);
    DestroyWindow(g_wnd);
}

void OnCommand(int id, int code) {
    switch (id) {
    case ID_YEAR:
        if (code == CBN_SELCHANGE && ComboSel(ID_YEAR) >= 0) {
            g_set.year = static_cast<int>(SendMessageW(H(ID_YEAR), CB_GETITEMDATA, static_cast<WPARAM>(ComboSel(ID_YEAR)), 0));
            SaveSettings();
            RefreshTotals();
            RequestPreview();
        }
        break;
    case ID_IMPORT: ImportCsv(); break;
    case ID_WM_IMPORT: ImportWatermark(); break;
    case ID_WM_REMOVE: RemoveWatermark(); break;
    case ID_WM_OPACITY: case ID_WM_FIT:
        if (code == CBN_SELCHANGE && ComboSel(ID_WM_OPACITY) >= 0 && ComboSel(ID_WM_FIT) >= 0) {
            g_set.wmOpacity = oc::kOpacityMin + 5 * ComboSel(ID_WM_OPACITY);
            g_set.wmCover = ComboSel(ID_WM_FIT) == 0;
            SaveSettings();
            if (!g_set.wmName.empty()) RequestPreview();
        }
        break;
    case ID_PV_PREV:
        if (g_pvMonth >= g_set.previewMonths) { g_pvMonth -= g_set.previewMonths; UpdateView(); }
        break;
    case ID_PV_NEXT:
        if (g_pvMonth + g_set.previewMonths < 12) { g_pvMonth += g_set.previewMonths; UpdateView(); }
        break;
    case ID_PV_MODE:
        if (code == CBN_SELCHANGE && ComboSel(ID_PV_MODE) >= 0) {
            g_set.previewMonths = kViewMonths[ComboSel(ID_PV_MODE) % 4];
            SaveSettings();
            RequestPreview();
        }
        break;
    case ID_BROWSE: {
        wstring p;
        if (PickFolder(p)) { g_set.outDir = p; SetTxt(ID_OUTDIR, p); SaveSettings(); }
        break;
    }
    case ID_EXP_HTML: StartExport(true, false); break;
    case ID_EXP_PDF: StartExport(false, true); break;
    case ID_PREVIEW: {
        std::string html;
        wstring warning, err, path = g_dataDir + L"\\preview.html";
        const auto found = g_data.calendars.find(g_set.year);
        if (found == g_data.calendars.end()) { Status(L"尚未匯入 CSV"); break; }
        oc::Watermark store;
        const oc::Watermark* wm = nullptr;
        if (!LoadStoredWm(CurrentWm(), store, wm, err) || !oc::RenderHtml(found->second, html, warning, err, wm) || !oc::AtomicWrite(path, html, err)) {
            MessageBoxW(g_wnd, err.c_str(), kTitle, MB_OK | MB_ICONWARNING);
            break;
        }
        ShellExecuteW(g_wnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        Status(warning.empty() ? L"已開啟預覽" : warning);
        break;
    }
    case ID_OPENDIR: {
        wstring d = Txt(ID_OUTDIR);
        DWORD a = GetFileAttributesW(d.c_str());
        // 只開啟資料夾，避免欄位內容被當成程式執行
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ShellExecuteW(g_wnd, L"explore", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        else Status(L"資料夾尚不存在");
        break;
    }
    default: break;
    }
}

void DrawButton(const DRAWITEMSTRUCT* d) {
    COLORREF c = kGray;
    switch (d->CtlID) {
    case ID_IMPORT: c = kPurple; break;
    case ID_WM_IMPORT: c = RGB(121, 85, 72); break;
    case ID_WM_REMOVE: c = RGB(196, 43, 28); break;
    case ID_EXP_HTML: c = kBlue; break;
    case ID_EXP_PDF: c = kGreen; break;
    case ID_PREVIEW: c = kOrange; break;
    case ID_PV_PREV: case ID_PV_NEXT: c = kTeal; break;
    case ID_OPENDIR: c = kTeal; break;
    default: break;
    }
    if (d->itemState & ODS_SELECTED) c = RGB(GetRValue(c) / 2, GetGValue(c) / 2, GetBValue(c) / 2);
    if (d->itemState & ODS_DISABLED) c = RGB(170, 170, 170);
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d->hDC, &d->rcItem, b);
    DeleteObject(b);
    wchar_t t[64];
    GetWindowTextW(d->hwndItem, t, 64);
    HGDIOBJ old = SelectObject(d->hDC, g_font);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, RGB(255, 255, 255));
    RECT r = d->rcItem;
    DrawTextW(d->hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (d->itemState & ODS_FOCUS) { InflateRect(&r, -3, -3); DrawFocusRect(d->hDC, &r); }
    SelectObject(d->hDC, old);
}

void DrawTab(const DRAWITEMSTRUCT* d) {
    COLORREF c = kTabColor[d->itemID % 2];
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    if (!sel) c = RGB((GetRValue(c) + 510) / 3, (GetGValue(c) + 510) / 3, (GetBValue(c) + 510) / 3);
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d->hDC, &d->rcItem, b);
    DeleteObject(b);
    HGDIOBJ old = SelectObject(d->hDC, g_font);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, sel ? RGB(255, 255, 255) : RGB(30, 30, 30));
    RECT r = d->rcItem;
    DrawTextW(d->hDC, kTabName[d->itemID % 2], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(d->hDC, old);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        BuildUi();
        return 0;
    case WM_APP_DONE: OnDone(); return 0;
    case WM_APP_PREVIEW: OnPreviewDone(); return 0;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED && g_tab) Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        RECT r = { 0, 0, 640, 440 };
        AdjustWindowRect(&r, static_cast<DWORD>(GetWindowLongPtrW(h, GWL_STYLE)), FALSE);
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { r.right - r.left, r.bottom - r.top };
        return 0;
    }
    case WM_APP_SHOW: ShowMain(); return 0;
    case WM_APP_NOTICE:
        MessageBoxW(IsWindowVisible(h) ? h : nullptr, g_notice.c_str(), kTitle, MB_OK | MB_ICONWARNING);
        return 0;
    case WM_APP_ENV: {
        const wchar_t* msg = L"找不到 Microsoft Edge，無法匯出 PDF（HTML 匯出仍可使用）。\r\n\r\n請在命令提示字元執行下列指令安裝：\r\nwinget install Microsoft.Edge";
        MessageBoxW(IsWindowVisible(h) ? h : nullptr, msg, kTitle, MB_OK | MB_ICONWARNING);
        return 0;
    }
    case WM_NOTIFY: {
        const NMHDR* n = reinterpret_cast<const NMHDR*>(l);
        if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE) {
            int page = TabCtrl_GetCurSel(g_tab);
            ShowPage(page);
        }
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if (d->CtlType == ODT_TAB) DrawTab(d); else DrawButton(d);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(w);
        int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        COLORREF c = RGB(31, 58, 95);
        if (id == ID_APPNAME) c = RGB(194, 24, 91);
        else if (id == ID_VERSION) c = RGB(96, 125, 139);
        else if (id == ID_TOTALS) c = RGB(16, 110, 50);
        else if (id == ID_STATUS) c = RGB(170, 70, 0);
        SetTextColor(dc, c);
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }
    case WM_COMMAND: OnCommand(LOWORD(w), HIWORD(w)); return 0;
    case WM_CLOSE: DoExit(); return 0;
    case WM_ENDSESSION:
        if (w) DoExit();
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(h, m, w, l);
}

// ================= 命令列 =================
void CliPrint(const wstring& s) {
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        h = GetStdHandle(STD_ERROR_HANDLE);
    }
    wstring line = s + L"\r\n";
    DWORD mode = 0, n = 0;
    if (GetConsoleMode(h, &mode)) WriteConsoleW(h, line.data(), static_cast<DWORD>(line.size()), &n, nullptr);
    else {
        std::string u = oc::Utf8(line);
        WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &n, nullptr);
    }
}

int CliExport(const wstring& csv, const wstring& outDir, const wstring& image, int opacity) {
    oc::Calendar cal;
    wstring err;
    if (!oc::LoadCalendar(csv, cal, err)) { CliPrint(L"CSV 錯誤：" + err); return oc::kExportBadCsv; }
    oc::Watermark store;
    const oc::Watermark* wm = nullptr;
    if (!image.empty()) {
        if (!oc::LoadImageFile(image, store, err)) { CliPrint(L"底圖錯誤：" + err); return oc::kExportBadCsv; }
        store.opacity = opacity;
        wm = &store;
    }
    int code = oc::ExportAll(cal, outDir, true, true, g_edgeOverride, err, wm);
    CliPrint(err);
    return code;
}

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE hi, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int) {
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_inst = hi;

    wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, &exe[0], static_cast<DWORD>(exe.size())));
    g_exePath = exe;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wstring csv, outDir, image;
    int opacity = oc::kOpacityDefault;
    bool cli = false, bad = false, wmArgs = false;
    for (int i = 1; argv && i < argc; i++) {
        if (!wcscmp(argv[i], L"--tray")) continue;   // 舊版開機啟動參數，忽略
        else if (!wcscmp(argv[i], L"--edge") && i + 1 < argc) g_edgeOverride = argv[++i];
        else if (!wcscmp(argv[i], L"--export") && i + 2 < argc) { cli = true; csv = argv[++i]; outDir = argv[++i]; }
        else if (!wcscmp(argv[i], L"--watermark") && i + 1 < argc) { image = argv[++i]; wmArgs = true; if (image.empty()) bad = true; }
        else if (!wcscmp(argv[i], L"--opacity") && i + 1 < argc) {
            wchar_t* end = nullptr;
            const long v = wcstol(argv[++i], &end, 10);
            wmArgs = true;
            if (end == argv[i] || *end || v < oc::kOpacityMin || v > oc::kOpacityMax) bad = true;
            else opacity = static_cast<int>(v);
        }
        else bad = true;
    }
    if (wmArgs && !cli) bad = true;
    if (argv) LocalFree(argv);
    if (bad) {
        CliPrint(L"用法：office-calendar_x64.exe [--edge <msedge.exe>] [--export <CSV> <輸出資料夾> [--watermark <圖檔>] [--opacity 5-60]]");
        return oc::kExportBadCsv;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    if (cli) return CliExport(csv, outDir, image, opacity);

    g_mutex = CreateMutexW(nullptr, TRUE, L"Local\\office-calendar-single-instance");
    if (g_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {   // 已有執行中的程式：喚醒它
        HWND other = FindWindowW(kClass, nullptr);
        if (other) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(other, WM_APP_SHOW, 0, 0);
        }
        return 0;
    }

    g_dataDir = oc::DataDir();
    if (g_dataDir.empty()) {
        MessageBoxW(nullptr, L"找不到 APPDATA 環境變數，無法建立資料夾。", kTitle, MB_OK | MB_ICONERROR);
        return 1;
    }
    LoadSettings();

    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_TAB_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);
    g_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    g_fontBold = CreateFontW(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    RegisterClassExW(&wc);
    WNDCLASSEXW view = { sizeof view };
    view.lpfnWndProc = ViewProc;
    view.hInstance = hi;
    view.lpszClassName = kViewClass;
    view.hCursor = wc.hCursor;
    view.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&view);
    // 預設大小足以閱讀整頁，但不超過工作區
    RECT rc = { 0, 0, 1060, 900 };
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&rc, style, FALSE);
    RECT work = { 0, 0, 1024, 768 };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int ww = (std::min)(static_cast<int>(rc.right - rc.left), static_cast<int>(work.right - work.left));
    int wh = (std::min)(static_cast<int>(rc.bottom - rc.top), static_cast<int>(work.bottom - work.top));
    HWND wnd = CreateWindowExW(0, kClass, kTitle, style, work.left + (work.right - work.left - ww) / 2,
                               work.top + (work.bottom - work.top - wh) / 2, ww, wh, nullptr, nullptr, hi, nullptr);
    if (!wnd) return 1;
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    if (!g_notice.empty()) PostMessageW(wnd, WM_APP_NOTICE, 0, 0);
    if (oc::FindEdge(g_edgeOverride).empty()) PostMessageW(wnd, WM_APP_ENV, 0, 0);   // 啟動環境檢查

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(wnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return 0;
}
