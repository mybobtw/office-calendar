// 辦公日曆表產生器（Win32 GUI）：匯入 CSV、匯出 HTML／PDF、排程、系統匣、命令列匯出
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
#include "sched.h"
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
const UINT WM_APP_TRAY = WM_APP + 1, WM_APP_DONE = WM_APP + 2, WM_APP_SHOW = WM_APP + 3, WM_APP_ENV = WM_APP + 4, WM_APP_PREVIEW = WM_APP + 5;

enum {
    ID_TAB = 100,
    ID_YEAR = 110, ID_IMPORT, ID_OUTDIR, ID_BROWSE, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_OPENDIR, ID_TOTALS,
    ID_SC_EN = 130, ID_SC_MODE, ID_SC_DAY, ID_SC_HH, ID_SC_MM, ID_SC_SAVE, ID_SC_RUN, ID_SC_NEXT, ID_SC_LAST, ID_SC_AUTO,
    ID_STATUS = 150, ID_LOGO, ID_APPNAME, ID_VERSION,
    ID_PV_FIRST = 160, ID_PV_SECOND, ID_PV_VIEW,
    ID_TM_SCHED = 900,
    ID_TRAY_SHOW = 950, ID_TRAY_RUN, ID_TRAY_EXIT
};

const COLORREF kBlue = RGB(0, 120, 215), kGreen = RGB(16, 137, 62), kOrange = RGB(202, 80, 16),
               kPurple = RGB(136, 23, 152), kTeal = RGB(0, 130, 153), kGray = RGB(96, 96, 96);
const COLORREF kTabColor[3] = { RGB(194, 24, 91), RGB(46, 125, 50), RGB(31, 58, 95) };
const wchar_t* const kTabName[3] = { L"行事曆", L"行事曆預覽", L"排程" };
enum { kPageCalendar, kPagePreview, kPageSchedule };

struct Settings {
    wstring outDir;
    int year = 0;
    bool enabled = false;
    oc::Sched sched;
    long long lastSlot = 0;
    wstring lastRun, lastResult;
};

struct Job {
    int year = 0;
    wstring outDir, edge;
    bool html = false, pdf = false, record = false;   // record：排程／立即執行，需記錄結果
};
struct Preview {
    int year = 0;
    std::vector<std::string> pages;   // 上半年、下半年的 BMP
    wstring message;                  // 沒有頁面時顯示的說明
};
struct JobResult {
    int code = 0;
    bool record = false;
    wstring message;
};

HINSTANCE g_inst;
HWND g_wnd, g_tab;
HFONT g_font, g_fontBold;
Settings g_set;
wstring g_dataDir, g_exePath, g_edgeOverride;
bool g_trayStart = false, g_balloonShown = false, g_exiting = false, g_busy = false;
HANDLE g_worker = nullptr;
std::mutex g_resMx;
JobResult g_result;
NOTIFYICONDATAW g_nid;
UINT g_msgTaskbar = 0;
std::vector<std::pair<HWND, int>> g_pageCtl;
HANDLE g_pvWorker = nullptr;
bool g_pvBusy = false, g_pvAgain = false;
int g_half = 0;                       // 0 上半年、1 下半年
Preview g_preview, g_pvResult;        // g_pvResult 由背景執行緒寫入（g_resMx 保護）

void RequestPreview();

// ================= 設定（UTF-16LE INI） =================
wstring IniPath() { return g_dataDir + L"\\settings.ini"; }
wstring IniGet(const wchar_t* key) {
    wchar_t b[2048];
    GetPrivateProfileStringW(L"main", key, L"", b, 2048, IniPath().c_str());
    return b;
}
int IniInt(const wchar_t* key, int def, int lo, int hi) {
    wstring s = IniGet(key);
    if (s.empty()) return def;
    int v = _wtoi(s.c_str());
    return v < lo || v > hi ? def : v;
}
void IniSet(const wchar_t* key, const wstring& v) { WritePrivateProfileStringW(L"main", key, v.c_str(), IniPath().c_str()); }

void LoadSettings() {
    if (!oc::FileExists(IniPath())) {
        std::wstring err;
        oc::AtomicWrite(IniPath(), std::string("\xFF\xFE", 2), err);   // BOM，讓 INI API 以 Unicode 讀寫
    }
    g_set.outDir = IniGet(L"outDir");
    if (g_set.outDir.empty()) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) g_set.outDir = p;
        CoTaskMemFree(p);
    }
    g_set.year = IniInt(L"year", 0, 1912, 2100);
    g_set.enabled = IniInt(L"schedEnabled", 0, 0, 1) != 0;
    g_set.sched.weekly = IniInt(L"weekly", 0, 0, 1) != 0;
    g_set.sched.day = IniInt(L"weekday", 1, 0, 6);
    g_set.sched.hh = IniInt(L"hour", 8, 0, 23);
    g_set.sched.mm = IniInt(L"minute", 0, 0, 59);
    g_set.lastSlot = _wtoi64(IniGet(L"lastSlot").c_str());
    g_set.lastRun = IniGet(L"lastRun");
    g_set.lastResult = IniGet(L"lastResult");
}

void SaveSettings() {
    IniSet(L"outDir", g_set.outDir);
    IniSet(L"year", std::to_wstring(g_set.year));
    IniSet(L"schedEnabled", g_set.enabled ? L"1" : L"0");
    IniSet(L"weekly", g_set.sched.weekly ? L"1" : L"0");
    IniSet(L"weekday", std::to_wstring(g_set.sched.day));
    IniSet(L"hour", std::to_wstring(g_set.sched.hh));
    IniSet(L"minute", std::to_wstring(g_set.sched.mm));
    IniSet(L"lastSlot", std::to_wstring(g_set.lastSlot));
    IniSet(L"lastRun", g_set.lastRun);
    IniSet(L"lastResult", g_set.lastResult);
}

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
    if (!g_set.year) { SetTxt(ID_TOTALS, L"尚未匯入任何年度的 CSV，請按「匯入 CSV」"); return; }
    oc::Calendar cal;
    wstring err;
    if (!oc::LoadCalendar(oc::StoredCsvPath(g_set.year), cal, err)) { SetTxt(ID_TOTALS, L"讀取失敗：" + err); return; }
    SetTxt(ID_TOTALS, L"全年上班 " + std::to_wstring(cal.work) + L" 天／放假 " + std::to_wstring(cal.off) + L" 天");
}

void FillYears() {
    std::vector<int> years = oc::StoredYears();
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

wstring FormatTicks(int64_t t) {
    SYSTEMTIME st = oc::TicksToSystemTime(t);
    wchar_t b[32];
    swprintf_s(b, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return b;
}

void RefreshSchedInfo() {
    SetTxt(ID_SC_NEXT, L"下次執行：" + (g_set.enabled ? FormatTicks(oc::NextSlot(g_set.sched, oc::LocalNowTicks())) : wstring(L"（排程未啟用）")));
    SetTxt(ID_SC_LAST, L"上次結果：" + (g_set.lastRun.empty() ? wstring(L"（尚未執行）") : g_set.lastRun + L"　" + g_set.lastResult));
}

// ================= 系統匣 =================
void TrayAdd() {
    g_nid = {};
    g_nid.cbSize = sizeof g_nid;
    g_nid.hWnd = g_wnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = static_cast<HICON>(LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    wcscpy_s(g_nid.szTip, kTitle);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void Balloon(const wstring& msg) {
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(n.szInfoTitle, kTitle, _TRUNCATE);
    wcsncpy_s(n.szInfo, msg.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

void ShowMain() {
    ShowWindow(g_wnd, SW_SHOW);
    ShowWindow(g_wnd, SW_RESTORE);
    SetForegroundWindow(g_wnd);
}

// ================= 開機自動啟動 =================
const wchar_t* const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* const kRunValue = L"office-calendar";
bool AutoGet() { return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
void AutoSet(bool on) {
    LSTATUS r;
    if (on) {
        wstring v = L"\"" + g_exePath + L"\" --tray";
        r = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, v.c_str(), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    } else r = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
    Status(r == ERROR_SUCCESS ? (on ? L"已設定開機自動啟動" : L"已取消開機自動啟動") : L"設定開機自動啟動失敗：" + oc::Win32Message(static_cast<DWORD>(r)));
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

bool PickCsv(wstring& out) {
    wchar_t buf[2048] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g_wnd;
    ofn.lpstrFilter = L"CSV 檔案 (*.csv)\0*.csv\0所有檔案\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 2048;
    ofn.lpstrTitle = L"匯入行事曆 CSV";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = buf;
    return true;
}

void ImportCsv() {
    wstring path, err;
    if (!PickCsv(path)) return;
    std::string bytes;
    oc::Calendar cal;
    if (!oc::ReadFileAll(path, bytes, err) || !oc::ParseCsv(bytes, cal, err)) {
        MessageBoxW(g_wnd, (L"匯入失敗：\r\n" + err).c_str(), kTitle, MB_OK | MB_ICONWARNING);
        Status(L"匯入失敗");
        return;
    }
    wstring target = oc::StoredCsvPath(cal.year);
    if (oc::FileExists(target)) {
        wstring q = std::to_wstring(cal.year - 1911) + L" 年的資料已經匯入過，要以新檔案取代嗎？";
        if (MessageBoxW(g_wnd, q.c_str(), kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    if (!oc::AtomicWrite(target, bytes, err)) { MessageBoxW(g_wnd, err.c_str(), kTitle, MB_OK | MB_ICONWARNING); return; }
    g_set.year = cal.year;
    FillYears();
    SaveSettings();
    RequestPreview();
    Status(L"已匯入 " + std::to_wstring(cal.year - 1911) + L" 年行事曆");
}

// ================= 背景匯出 =================
unsigned __stdcall Worker(void* p) {
    std::unique_ptr<Job> job(static_cast<Job*>(p));
    JobResult r;
    r.record = job->record;
    oc::Calendar cal;
    wstring err;
    if (!job->year) { r.code = oc::kExportBadCsv; r.message = L"尚未匯入 CSV"; }
    else if (!oc::LoadCalendar(oc::StoredCsvPath(job->year), cal, err)) { r.code = oc::kExportBadCsv; r.message = err; }
    else r.code = oc::ExportAll(cal, job->outDir, job->html, job->pdf, job->edge, r.message);
    { std::lock_guard<std::mutex> lock(g_resMx); g_result = r; }
    PostMessageW(g_wnd, WM_APP_DONE, 0, 0);
    return 0;
}

void SetBusy(bool busy) {
    g_busy = busy;
    for (int id : { ID_IMPORT, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_SC_RUN }) EnableWindow(H(id), !busy);
}

void StartExport(bool html, bool pdf, bool record) {
    if (g_busy) return;
    g_set.outDir = Txt(ID_OUTDIR);
    SaveSettings();
    std::unique_ptr<Job> job(new Job);
    job->year = g_set.year;
    job->outDir = g_set.outDir;
    job->edge = g_edgeOverride;
    job->html = html;
    job->pdf = pdf;
    job->record = record;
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
    if (r.record) {
        g_set.lastRun = FormatTicks(oc::LocalNowTicks());
        g_set.lastResult = (r.code == oc::kExportOk ? L"成功：" : L"失敗：") + r.message;
        SaveSettings();
        RefreshSchedInfo();
        if (r.code != oc::kExportOk) Balloon(L"匯出失敗：" + r.message);
    } else if (r.code != oc::kExportOk) {
        MessageBoxW(g_wnd, r.message.c_str(), kTitle, MB_OK | MB_ICONWARNING);
    }
}

void SchedTick() {
    if (!g_set.enabled || g_busy) return;
    int64_t now = oc::LocalNowTicks(), slot = oc::LatestSlot(g_set.sched, now);
    int64_t window = g_set.sched.weekly ? 7 * oc::kDayTicks : oc::kDayTicks;
    if (slot > g_set.lastSlot && now - slot <= window) {
        g_set.lastSlot = slot;   // 成功或失敗都不重跑同一個時段
        SaveSettings();
        StartExport(true, true, true);
    }
}

// ================= 程式內預覽 =================
// 預覽區的視窗文字同時作為狀態（畫面訊息與測試用）
void UpdateView() {
    wstring t = g_preview.message;
    if (!g_preview.pages.empty())
        t = L"行事曆預覽 " + std::to_wstring(g_preview.year) + (g_half ? L" 下半年" : L" 上半年");
    SetTxt(ID_PV_VIEW, t);
    InvalidateRect(H(ID_PV_VIEW), nullptr, FALSE);
    InvalidateRect(H(ID_PV_FIRST), nullptr, TRUE);
    InvalidateRect(H(ID_PV_SECOND), nullptr, TRUE);
}

struct PreviewJob {
    int year = 0;
    wstring edge;
};

void BuildPreview(const PreviewJob& job, Preview& out) {
    oc::Calendar cal;
    std::string html, pdf;
    wstring warning, err;
    if (!oc::LoadCalendar(oc::StoredCsvPath(job.year), cal, err) || !oc::RenderHtml(cal, html, warning, err)) {
        out.message = L"預覽產生失敗：" + err;
        return;
    }
    wstring edge = oc::FindEdge(job.edge);
    if (edge.empty()) {
        out.message = L"找不到 Microsoft Edge，無法在程式內顯示預覽。\r\n請在命令提示字元執行：winget install Microsoft.Edge";
        return;
    }
    wchar_t temp[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    wstring path = wstring(temp, n <= MAX_PATH ? n : 0) + L"office-calendar_preview_" + std::to_wstring(GetCurrentProcessId()) + L".pdf";
    if (!oc::ExportPdf(edge, html, path, err) || !oc::ReadFileAll(path, pdf, err) || !oc::RenderPdfPages(pdf, 2200, out.pages, err)) {
        out.pages.clear();
        out.message = L"預覽產生失敗：" + err;
    }
    DeleteFileW(path.c_str());
}

unsigned __stdcall PreviewWorker(void* p) {
    std::unique_ptr<PreviewJob> job(static_cast<PreviewJob*>(p));
    Preview r;
    r.year = job->year;
    BuildPreview(*job, r);
    { std::lock_guard<std::mutex> lock(g_resMx); g_pvResult = std::move(r); }
    PostMessageW(g_wnd, WM_APP_PREVIEW, 0, 0);
    return 0;
}

// 重新產生預覽；產生中又有新要求時，完成後再做一次
void RequestPreview() {
    if (g_exiting) return;
    g_preview = Preview();
    if (!g_set.year) {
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
    job->edge = g_edgeOverride;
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
        if (static_cast<size_t>(g_half) < g_preview.pages.size()) {
            RECT area = r;
            InflateRect(&area, -6, -6);
            oc::DrawBmp(dc, g_preview.pages[static_cast<size_t>(g_half)], area);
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
    for (int i = 0; i < 3; i++) {
        TCITEMW t = {};
        t.mask = TCIF_TEXT;
        t.pszText = const_cast<LPWSTR>(kTabName[i]);
        TabCtrl_InsertItem(g_tab, i, &t);
    }

    Button(kPagePreview, L"上半年", 24, 108, 100, ID_PV_FIRST);
    Button(kPagePreview, L"下半年", 134, 108, 100, ID_PV_SECOND);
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

    Label(kPageSchedule, L"定期匯出", 24, 116, 90);
    Make(kPageSchedule, L"BUTTON", L"啟用排程", BS_AUTOCHECKBOX | WS_TABSTOP, 120, 114, 200, 24, ID_SC_EN);
    Label(kPageSchedule, L"頻率", 24, 150, 90);
    Combo(kPageSchedule, 120, 146, 100, ID_SC_MODE);
    Combo(kPageSchedule, 232, 146, 100, ID_SC_DAY);
    Label(kPageSchedule, L"時間", 24, 186, 90);
    Combo(kPageSchedule, 120, 182, 70, ID_SC_HH);
    Label(kPageSchedule, L"時", 196, 186, 24);
    Combo(kPageSchedule, 232, 182, 70, ID_SC_MM);
    Label(kPageSchedule, L"分", 308, 186, 24);
    Button(kPageSchedule, L"儲存排程", 120, 218, 116, ID_SC_SAVE);
    Button(kPageSchedule, L"立即執行", 246, 218, 116, ID_SC_RUN);
    Make(kPageSchedule, L"STATIC", L"", SS_LEFT, 24, 262, 592, 22, ID_SC_NEXT);
    Make(kPageSchedule, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, 24, 286, 592, 58, ID_SC_LAST);
    Make(kPageSchedule, L"BUTTON", L"開機自動啟動（啟動後隱藏至系統匣）", BS_AUTOCHECKBOX | WS_TABSTOP, 24, 352, 320, 24, ID_SC_AUTO);

    Make(-1, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_PATHELLIPSIS, 24, 370, 600, 22, ID_STATUS);

    ComboAdd(ID_SC_MODE, L"每日");
    ComboAdd(ID_SC_MODE, L"每週");
    for (const wchar_t* d : { L"週日", L"週一", L"週二", L"週三", L"週四", L"週五", L"週六" }) ComboAdd(ID_SC_DAY, d);
    for (int i = 0; i < 60; i++) {
        wchar_t b[8];
        swprintf_s(b, L"%02d", i);
        if (i < 24) ComboAdd(ID_SC_HH, b);
        ComboAdd(ID_SC_MM, b);
    }
    SetChecked(ID_SC_EN, g_set.enabled);
    SendMessageW(H(ID_SC_MODE), CB_SETCURSEL, g_set.sched.weekly ? 1 : 0, 0);
    SendMessageW(H(ID_SC_DAY), CB_SETCURSEL, static_cast<WPARAM>(g_set.sched.day), 0);
    SendMessageW(H(ID_SC_HH), CB_SETCURSEL, static_cast<WPARAM>(g_set.sched.hh), 0);
    SendMessageW(H(ID_SC_MM), CB_SETCURSEL, static_cast<WPARAM>(g_set.sched.mm), 0);
    SetChecked(ID_SC_AUTO, AutoGet());
    SetTxt(ID_OUTDIR, g_set.outDir);
    FillYears();
    RefreshSchedInfo();
    ShowPage(kPageCalendar);
    EnableWindow(H(ID_SC_DAY), g_set.sched.weekly);
    Layout();
    RequestPreview();
}

// ================= 指令處理 =================
void DoExit() {
    if (g_exiting) return;
    g_exiting = true;
    ShowWindow(g_wnd, SW_HIDE);
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_worker) WaitForSingleObject(g_worker, 90000);
    if (g_pvWorker) WaitForSingleObject(g_pvWorker, 90000);
    g_set.outDir = Txt(ID_OUTDIR);
    SaveSettings();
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
    case ID_PV_FIRST: g_half = 0; UpdateView(); break;
    case ID_PV_SECOND: g_half = 1; UpdateView(); break;
    case ID_BROWSE: {
        wstring p;
        if (PickFolder(p)) { g_set.outDir = p; SetTxt(ID_OUTDIR, p); SaveSettings(); }
        break;
    }
    case ID_EXP_HTML: StartExport(true, false, false); break;
    case ID_EXP_PDF: StartExport(false, true, false); break;
    case ID_PREVIEW: {
        oc::Calendar cal;
        std::string html;
        wstring warning, err, path = g_dataDir + L"\\preview.html";
        if (!g_set.year) { Status(L"尚未匯入 CSV"); break; }
        if (!oc::LoadCalendar(oc::StoredCsvPath(g_set.year), cal, err) || !oc::RenderHtml(cal, html, warning, err) || !oc::AtomicWrite(path, html, err)) {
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
    case ID_SC_MODE:
        if (code == CBN_SELCHANGE) EnableWindow(H(ID_SC_DAY), ComboSel(ID_SC_MODE) == 1);
        break;
    case ID_SC_SAVE:
        g_set.enabled = Checked(ID_SC_EN);
        g_set.sched.weekly = ComboSel(ID_SC_MODE) == 1;
        g_set.sched.day = ComboSel(ID_SC_DAY);
        g_set.sched.hh = ComboSel(ID_SC_HH);
        g_set.sched.mm = ComboSel(ID_SC_MM);
        g_set.lastSlot = oc::LatestSlot(g_set.sched, oc::LocalNowTicks());   // 儲存時不立即補跑
        g_set.outDir = Txt(ID_OUTDIR);
        SaveSettings();
        RefreshSchedInfo();
        Status(g_set.enabled ? L"排程已儲存" : L"排程已停用");
        break;
    case ID_SC_RUN: case ID_TRAY_RUN: StartExport(true, true, true); break;
    case ID_SC_AUTO:
        AutoSet(Checked(ID_SC_AUTO));
        SetChecked(ID_SC_AUTO, AutoGet());
        break;
    case ID_TRAY_SHOW: ShowMain(); break;
    case ID_TRAY_EXIT: DoExit(); break;
    default: break;
    }
}

void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_TRAY_SHOW, L"開啟主視窗");
    AppendMenuW(m, MF_STRING, ID_TRAY_RUN, L"立即匯出");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_TRAY_EXIT, L"結束");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_wnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
}

void DrawButton(const DRAWITEMSTRUCT* d) {
    COLORREF c = kGray;
    switch (d->CtlID) {
    case ID_IMPORT: c = kPurple; break;
    case ID_EXP_HTML: case ID_SC_SAVE: c = kBlue; break;
    case ID_EXP_PDF: case ID_SC_RUN: c = kGreen; break;
    case ID_PREVIEW: c = kOrange; break;
    case ID_PV_FIRST: c = g_half == 0 ? kTeal : kGray; break;
    case ID_PV_SECOND: c = g_half == 1 ? kTeal : kGray; break;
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
    COLORREF c = kTabColor[d->itemID % 3];
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    if (!sel) c = RGB((GetRValue(c) + 510) / 3, (GetGValue(c) + 510) / 3, (GetBValue(c) + 510) / 3);
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d->hDC, &d->rcItem, b);
    DeleteObject(b);
    HGDIOBJ old = SelectObject(d->hDC, g_font);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, sel ? RGB(255, 255, 255) : RGB(30, 30, 30));
    RECT r = d->rcItem;
    DrawTextW(d->hDC, kTabName[d->itemID % 3], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(d->hDC, old);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_msgTaskbar && m == g_msgTaskbar) { TrayAdd(); return 0; }
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        BuildUi();
        TrayAdd();
        SetTimer(h, ID_TM_SCHED, 20000, nullptr);
        return 0;
    case WM_TIMER:
        if (w == ID_TM_SCHED && !g_exiting) { SchedTick(); RefreshSchedInfo(); }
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
    case WM_APP_ENV: {
        const wchar_t* msg = L"找不到 Microsoft Edge，無法匯出 PDF（HTML 匯出仍可使用）。\r\n\r\n請在命令提示字元執行下列指令安裝：\r\nwinget install Microsoft.Edge";
        if (g_trayStart) Balloon(L"找不到 Microsoft Edge，無法匯出 PDF。安裝指令：winget install Microsoft.Edge");
        MessageBoxW(IsWindowVisible(h) ? h : nullptr, msg, kTitle, MB_OK | MB_ICONWARNING);
        return 0;
    }
    case WM_APP_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK) ShowMain();
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) TrayMenu();
        return 0;
    case WM_NOTIFY: {
        const NMHDR* n = reinterpret_cast<const NMHDR*>(l);
        if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE) {
            int page = TabCtrl_GetCurSel(g_tab);
            ShowPage(page);
            if (page == kPageSchedule) { SetChecked(ID_SC_AUTO, AutoGet()); RefreshSchedInfo(); }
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
    case WM_CLOSE:
        if (g_set.enabled) {
            ShowWindow(h, SW_HIDE);
            if (!g_balloonShown) { g_balloonShown = true; Balloon(L"排程啟用中，程式已縮到系統匣繼續待命；要結束請在圖示上按右鍵選「結束」。"); }
        } else DoExit();
        return 0;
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

int CliExport(const wstring& csv, const wstring& outDir) {
    oc::Calendar cal;
    wstring err;
    if (!oc::LoadCalendar(csv, cal, err)) { CliPrint(L"CSV 錯誤：" + err); return oc::kExportBadCsv; }
    int code = oc::ExportAll(cal, outDir, true, true, g_edgeOverride, err);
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
    wstring csv, outDir;
    bool cli = false, bad = false;
    for (int i = 1; argv && i < argc; i++) {
        if (!wcscmp(argv[i], L"--tray")) g_trayStart = true;
        else if (!wcscmp(argv[i], L"--edge") && i + 1 < argc) g_edgeOverride = argv[++i];
        else if (!wcscmp(argv[i], L"--export") && i + 2 < argc) { cli = true; csv = argv[++i]; outDir = argv[++i]; }
        else bad = true;
    }
    if (argv) LocalFree(argv);
    if (bad) {
        CliPrint(L"用法：office-calendar_x64.exe [--tray] [--edge <msedge.exe>] [--export <CSV> <輸出資料夾>]");
        return oc::kExportBadCsv;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
    if (cli) return CliExport(csv, outDir);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\office-calendar-single-instance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {   // 已有執行中的程式：喚醒它
        HWND other = FindWindowW(kClass, nullptr);
        if (other && !g_trayStart) {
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
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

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
    if (!g_trayStart) { ShowWindow(wnd, SW_SHOW); UpdateWindow(wnd); }
    if (oc::FindEdge(g_edgeOverride).empty()) PostMessageW(wnd, WM_APP_ENV, 0, 0);   // 啟動環境檢查

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(wnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return 0;
}
