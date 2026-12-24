// 辦公日曆表產生器（Win32 GUI）：匯入 CSV、程式內預覽、匯出 PNG／HTML／PDF、命令列匯出
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <process.h>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "calendar.h"
#include "export.h"
#include "preview.h"
#include "store.h"
#include "ui.h"
#include "watermark.h"
#include "version.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using std::wstring;

namespace {

const wchar_t* const kClass = L"OfficeCalendar_Main";
const wchar_t* const kViewClass = L"OfficeCalendar_Preview";
const wchar_t* const kTitle = L"辦公日曆表產生器";
const UINT WM_APP_DONE = WM_APP + 2, WM_APP_SHOW = WM_APP + 3, WM_APP_ENV = WM_APP + 4, WM_APP_PREVIEW = WM_APP + 5, WM_APP_NOTICE = WM_APP + 6, WM_APP_REORDER = WM_APP + 7;

enum {
    ID_TAB = 100,
    ID_YEAR = 110, ID_IMPORT, ID_OUTDIR, ID_BROWSE, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_OPENDIR, ID_TOTALS, ID_EXP_PNG, ID_EXP_YEAR,
    ID_STATUS = 150, ID_LOGO, ID_APPNAME, ID_VERSION,
    ID_PV_PREV = 160, ID_PV_NEXT, ID_PV_VIEW, ID_PV_MODE, ID_PV_RANGE,
    ID_WM_IMPORT = 170, ID_WM_REMOVE, ID_WM_NAME, ID_WM_OPACITY, ID_WM_FIT, ID_DATAPATH,
    ID_WM_LIST, ID_WM_UP, ID_WM_DOWN, ID_WM_CLEAR,
    ID_NOTE_LINE = 180,   // 注意事項、版權各卡片的內文依序編號
    ID_ABOUT_LOGO = 200, ID_ABOUT_NAME, ID_ABOUT_VERSION, ID_ABOUT_COPY,
    ID_AUTHOR = 210, ID_LINK_SITE, ID_LICENSE, ID_LINK_PROJECT,
    ID_WM_VIEW, ID_WM_OTHER   // ID_WM_OTHER：目前未顯示的那個底圖清單
};
const int kResBobLogo = 2;   // app.rc 的 bobtw-logo.png
const wchar_t* const kSiteUrl = L"https://web.ija.one";
const wchar_t* const kDataUrl = L"https://data.gov.tw/dataset/14718";
const wchar_t* const kLicenseUrl = L"https://data.gov.tw/license";
const wchar_t* const kProjectUrl = L"https://github.com/mybobtw";

const COLORREF kBlue = ui::kAccent, kGreen = RGB(16, 137, 62), kOrange = RGB(202, 80, 16),
               kPurple = RGB(136, 23, 152), kTeal = RGB(0, 130, 153), kGray = RGB(96, 96, 96);
const wchar_t* const kTabName[5] = { L"匯入", L"預覽", L"匯出", L"注意事項", L"版權" };
enum { kPageImport, kPagePreview, kPageExport, kPageNotes, kPageAbout };
const wchar_t* const kCopyright = L"Copyright © 2026 office-calendar";   // 與 app.rc 的 LegalCopyright 一致
// 顯名聲明的長句（與 README.md 逐字相同），佔兩行並自動換行
const wchar_t* const kOpenData = L"此開放資料依政府資料開放授權條款（Open Government Data License）進行公眾釋出，使用者於遵守本條款各項規定之前提下，得利用之。";
// 注意事項與版權頁的文字卡片；上限數字須與 watermark.h、watermark.cpp 的常數一致
struct NoteCard { int page, y, h; const wchar_t* title; const wchar_t* lines[7]; };
const NoteCard kNoteCards[] = {
    { kPageNotes, 136, 128, L"底圖圖檔需求",
      { L"• 支援 PNG、JPG、BMP、GIF、WEBP（WEBP 需系統解碼器），依檔案內容判斷",
        L"• 單張最大 20 MB；像素上限 5,000 萬、單邊上限 16,384",
        L"• 張數須為 0、1、2、3、4、6 或 12（重覆填滿 12 個月），合計上限 60 MB" } },
    { kPageNotes, 276, 128, L"底圖建議",
      { L"• 比例約 1.4:1（例如 1400×1000）",
        L"• 裁掉四周透明留白，使用透明背景的 PNG",
        L"• 圖案置中、顏色不宜太深（節日的紅色格會蓋住底圖）" } },
    { kPageNotes, 416, 80, L"顯示方式",
      { L"• 「置中」維持比例，「拉伸填滿」會變形；兩者都不裁切", nullptr, nullptr } },
    { kPageAbout, 206, 74, L"聲明",
      { L"僅使用 Windows 內建元件，未使用第三方函式庫",
        L"外部相依：Microsoft Edge（Microsoft Edge 為 Microsoft 的商標）" } },
    { kPageAbout, 286, 194, L"資料說明與顯名聲明",
      { L"行事曆 CSV 資料版權屬中華民國政府，由行政院人事行政總處提供與維護",
        L"行政院人事行政總處 2026 年「中華民國政府行政機關辦公日曆表」（116 年版）",
        kOpenData,
        L"政府資料開放授權條款：<a href=\"https://data.gov.tw/license\">https://data.gov.tw/license</a>",
        L"來源：政府資料開放平臺 <a href=\"https://data.gov.tw/dataset/14718\">https://data.gov.tw/dataset/14718</a>",
        L"請自行下載 CSV 後匯入；本程式不會連網下載",
        L"農曆與節氣由程式計算，正式使用前請與官方公告核對" } },
};

struct Job {
    bool hasCalendar = false;
    oc::Calendar calendar;
    wstring outDir, stem, edge;   // stem：不含副檔名的完整路徑
    bool html = false, pdf = false, png = false;
    oc::Watermark wm;
};
struct Preview {
    int year = 0;
    std::vector<std::string> pages;   // 各頁的 BMP
    int months = 6;                   // 每頁月數
    wstring message;                  // 沒有頁面時顯示的說明
};
struct JobResult {
    int code = 0;
    wstring message, outDir;
    oc::ExportReport report;
};

HINSTANCE g_inst;
HWND g_wnd, g_tab;
HWND g_dataLink, g_termsLink;   // 版權頁的資料來源與授權條款連結
oc::AppData g_data;
oc::Settings& g_set = g_data.settings;
wstring g_dataDir, g_dataPath, g_exePath, g_edgeOverride, g_notice;
bool g_fallback = false, g_readOnly = false;
bool g_exiting = false, g_busy = false;
bool g_asking = false;                   // 匯出前的對話框開啟中
HANDLE g_mutex = nullptr;                // 單一執行個體
HANDLE g_worker = nullptr;
std::mutex g_resMx;
JobResult g_result;

// 版面以 96 DPI 為單位；page 為 -1 時各頁都顯示
enum : unsigned {
    kStretch = 1,   // w 是右邊距
    kRight = 2,     // x 是右邊距
    kBottom = 4,    // y 由底部起算
    kFill = 8       // h 是下邊距
};
struct Ctl {
    HWND hwnd;
    int page, x, y, w, h;
    unsigned flags;
};
std::vector<Ctl> g_ctl;
int g_page = kPageImport;
HICON g_logo = nullptr;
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
    const oc::LoadState state = oc::LoadData(g_dataPath, g_data, g_notice);
    g_readOnly = state == oc::LoadState::Unreadable;
    if (g_set.outDir.empty()) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) g_set.outDir = p;
        CoTaskMemFree(p);
    }
    if (!g_readOnly && state != oc::LoadState::Loaded && !SaveSettings()) g_notice += L"\r\n無法建立資料檔：" + g_dataPath;
}

HWND Make(int page, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, unsigned flags = 0) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, g_wnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_inst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(ui::BaseFont()), TRUE);
    g_ctl.push_back({ c, page, x, y, w, h, flags });
    return c;
}
// 可用鍵盤操作的連結。連結控制項的文字靠上，往下移使其與一般文字行對齊
HWND Link(int page, const wchar_t* t, int x, int y, int w, int id, unsigned flags = 0) {
    return Make(page, WC_LINK, t, WS_TABSTOP, x, y + 1, w, 18, id, flags);
}
HWND Static(int page, const wchar_t* t, int x, int y, int w, int h, int id = 0, DWORD style = 0, unsigned flags = 0, HFONT font = nullptr) {
    HWND c = Make(page, L"STATIC", t, SS_LEFT | style, x, y, w, h, id, flags);
    if (font) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    ui::Subclass(c, ui::Kind::Text);
    return c;
}
COLORREF ButtonColor(int id) {
    switch (id) {
    case ID_IMPORT: return kPurple;
    case ID_WM_IMPORT: return RGB(121, 85, 72);
    case ID_WM_REMOVE: case ID_WM_CLEAR: return RGB(196, 43, 28);
    case ID_WM_UP: case ID_WM_DOWN: return kTeal;
    case ID_EXP_PNG: return kPurple;
    case ID_EXP_HTML: return kBlue;
    case ID_EXP_PDF: return kGreen;
    case ID_PREVIEW: return kOrange;
    case ID_PV_PREV: case ID_PV_NEXT: case ID_OPENDIR: return kTeal;
    default: return kGray;
    }
}
void Button(int page, const wchar_t* t, int x, int y, int w, int id, unsigned flags = 0) {
    ui::Subclass(Make(page, L"BUTTON", t, BS_OWNERDRAW | WS_TABSTOP, x, y, w, 36, id, flags), ui::Kind::Button, ButtonColor(id));
}
// h 是下拉清單展開後的高度
void Combo(int page, int x, int y, int w, int id) {
    ui::Subclass(Make(page, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, x, y, w, 260, id), ui::Kind::Combo);
}

void ShowPage(int page) {
    g_page = page;
    for (const Ctl& c : g_ctl)
        if (c.page >= 0) ShowWindow(c.hwnd, c.page == page ? SW_SHOW : SW_HIDE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

// ================= 畫面更新 =================
void RefreshTotals() {
    const auto it = g_data.calendars.find(g_set.year);
    SetTxt(ID_EXP_YEAR, it == g_data.calendars.end() ? wstring(L"尚未匯入 CSV，請到「匯入」頁匯入")
                                                     : std::to_wstring(it->first - 1911) + L" 年（" + std::to_wstring(it->first) + L"）");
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
    ShowWindow(g_wnd, IsIconic(g_wnd) ? SW_RESTORE : SW_SHOW);   // 最大化的視窗維持原狀
    SetForegroundWindow(GetLastActivePopup(g_wnd));
}

// ================= 檔案對話框 =================
// 讓對話框從 start 開始；不存在時往上找到存在的資料夾
void SetStartFolder(IFileDialog* d, wstring start) {
    while (!start.empty()) {
        const DWORD a = GetFileAttributesW(start.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) break;
        const size_t cut = start.find_last_of(L'\\');
        start.resize(cut == wstring::npos ? 0 : cut);
    }
    if (start.empty()) return;
    if (start.back() == L':') start += L'\\';
    IShellItem* folder = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        d->SetFolder(folder);
        folder->Release();
    }
}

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

// 另存新檔。overwritePrompt 為 false 時不由對話框詢問覆寫（PNG 實際寫出的是另外兩個檔名）
bool PickSaveFile(const wchar_t* title, const COMDLG_FILTERSPEC& type, const wchar_t* extension, const wstring& folder,
                  const wstring& name, bool overwritePrompt, wstring& out) {
    IFileSaveDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD o = 0;
    d->GetOptions(&o);
    o |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
    d->SetOptions(overwritePrompt ? o | FOS_OVERWRITEPROMPT : o & ~static_cast<DWORD>(FOS_OVERWRITEPROMPT));
    d->SetTitle(title);
    d->SetFileTypes(1, &type);
    d->SetDefaultExtension(extension);
    d->SetFileName(name.c_str());
    SetStartFolder(d, folder);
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
oc::Watermark CurrentWm() { return { g_data.wmImages, g_set.wmOpacity, g_set.wmStretch }; }

// 使用前驗證已保存的底圖；未設定時 wm 保持空指標
bool LoadStoredWm(oc::Watermark& stored, const oc::Watermark*& wm, wstring& err) {
    wm = nullptr;
    for (oc::WmImage& image : stored.images)
        if (!oc::CheckImage(image, err)) { err = L"底圖「" + image.name + L"」無法讀取，請移除後重新匯入：" + err; return false; }
    if (!stored.images.empty()) wm = &stored;
    return true;
}

HWND g_wmRows, g_wmGrid;                              // 底圖的清單與縮圖兩種檢視；顯示中者的 ID 為 ID_WM_LIST
std::map<std::pair<size_t, size_t>, HBITMAP> g_thumbs;   // 以內容大小與雜湊為鍵，調整順序不重新解碼

void FreeThumbnails() {
    for (const auto& item : g_thumbs) if (item.second) DeleteObject(item.second);
    g_thumbs.clear();
}

// 依清單順序取得縮圖；已移除圖片的快取一併釋放
std::vector<HBITMAP> Thumbnails() {
    std::map<std::pair<size_t, size_t>, HBITMAP> keep;
    std::vector<HBITMAP> out;
    for (const oc::WmImage& image : g_data.wmImages) {
        const std::pair<size_t, size_t> key(image.bytes.size(), std::hash<std::string>()(image.bytes));
        auto found = keep.find(key);
        if (found == keep.end()) {
            const auto old = g_thumbs.find(key);
            HBITMAP bm = nullptr;
            if (old != g_thumbs.end()) { bm = old->second; g_thumbs.erase(old); }
            else bm = oc::MakeThumbnail(image.bytes, static_cast<unsigned>(ui::S(480)), static_cast<unsigned>(ui::S(360)));
            found = keep.emplace(key, bm).first;
        }
        out.push_back(found->second);
    }
    FreeThumbnails();
    g_thumbs.swap(keep);
    return out;
}

int WmSel() { return static_cast<int>(SendMessageW(H(ID_WM_LIST), LB_GETCURSEL, 0, 0)); }

void UpdateWmButtons() {
    const int sel = WmSel(), count = static_cast<int>(g_data.wmImages.size());
    const HWND focus = GetFocus();
    EnableWindow(H(ID_WM_UP), sel > 0);
    EnableWindow(H(ID_WM_DOWN), sel >= 0 && sel < count - 1);
    EnableWindow(H(ID_WM_REMOVE), sel >= 0);
    EnableWindow(H(ID_WM_CLEAR), count > 0);
    if (focus && GetParent(focus) == g_wnd && !IsWindowEnabled(focus)) SetFocus(H(ID_WM_LIST));   // 鍵盤焦點不留在停用的按鈕上
}

void RefreshWm(int sel = -1) {
    const size_t count = g_data.wmImages.size();
    for (const HWND each : { g_wmRows, g_wmGrid }) {
        SendMessageW(each, LB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < count; i++) {
            const wstring row = oc::MonthsLabel(i, count) + L"　" + g_data.wmImages[i].name;
            SendMessageW(each, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
        }
    }
    ui::SetThumbnails(g_wmGrid, Thumbnails());
    const HWND list = H(ID_WM_LIST);
    if (sel >= 0 && count) SendMessageW(list, LB_SETCURSEL, (std::min)(static_cast<size_t>(sel), count - 1), 0);
    // 張數無法整除 12（移除圖片後或舊資料）仍照樣重覆套用，以紅字提醒
    SetTxt(ID_WM_NAME, !count ? wstring(L"未設定底圖")
                       : count == 1 ? wstring(L"1 張，套用全部月份")
                       : oc::AllowedCount(count) ? std::to_wstring(count) + L" 張，依序重覆填滿 12 個月"
                       : L"注意：目前 " + std::to_wstring(count) + L" 張，請調整為 1、2、3、4、6、12 張");
    UpdateWmButtons();
}

// 依設定顯示清單或縮圖；選取的項目帶到新的檢視
void ApplyWmView() {
    const HWND show = g_set.wmList ? g_wmRows : g_wmGrid, hide = g_set.wmList ? g_wmGrid : g_wmRows;
    const int sel = static_cast<int>(SendMessageW(hide, LB_GETCURSEL, 0, 0));
    ui::LockDrag(g_busy);   // 取消進行中的拖曳
    SetWindowLongPtrW(hide, GWLP_ID, ID_WM_OTHER);
    SetWindowLongPtrW(show, GWLP_ID, ID_WM_LIST);
    for (Ctl& c : g_ctl)
        if (c.hwnd == show || c.hwnd == hide) c.page = c.hwnd == show ? kPageImport : -2;   // -2：任何頁都不顯示
    ShowWindow(hide, SW_HIDE);
    ShowWindow(show, g_page == kPageImport ? SW_SHOW : SW_HIDE);
    if (sel >= 0) SendMessageW(show, LB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    SendMessageW(hide, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    UpdateWmButtons();
}

// 底圖清單變更：立即存檔，失敗時還原
void CommitWm(std::vector<oc::WmImage>& images, int sel, const wstring& status) {
    g_data.wmImages.swap(images);
    if (!SaveSettings()) { g_data.wmImages.swap(images); return; }
    RefreshWm(sel);
    RequestPreview();
    Status(status);
}

// 可複選圖檔；依檔名自然順序（1、2、…、10）排列
bool PickImages(std::vector<wstring>& out) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    const COMDLG_FILTERSPEC types[] = { { L"圖片", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp" }, { L"所有檔案", L"*.*" } };
    d->SetFileTypes(2, types);
    d->SetTitle(L"匯入底圖（可選多張）");
    if (SUCCEEDED(d->Show(g_wnd))) {
        IShellItemArray* items = nullptr;
        if (SUCCEEDED(d->GetResults(&items))) {
            DWORD n = 0;
            items->GetCount(&n);
            for (DWORD i = 0; i < n; i++) {
                IShellItem* it = nullptr;
                if (FAILED(items->GetItemAt(i, &it))) continue;
                PWSTR p = nullptr;
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out.push_back(p); CoTaskMemFree(p); }
                it->Release();
            }
            items->Release();
        }
    }
    d->Release();
    std::sort(out.begin(), out.end(), [](const wstring& a, const wstring& b) {
        return StrCmpLogicalW(PathFindFileNameW(a.c_str()), PathFindFileNameW(b.c_str())) < 0;
    });
    return !out.empty();
}

// 全部通過檢查才加到清單末端
void ImportWatermarks() {
    std::vector<wstring> paths;
    if (!PickImages(paths)) return;
    // 匯入是加到清單末端，合計張數須能整除 12
    const size_t total = g_data.wmImages.size() + paths.size();
    if (!oc::AllowedCount(total)) {
        MessageBoxW(g_wnd, (L"匯入底圖失敗：底圖張數須能整除 12 個月。\r\n目前 " + std::to_wstring(g_data.wmImages.size()) + L" 張，本次選取 "
                            + std::to_wstring(paths.size()) + L" 張，合計 " + std::to_wstring(total)
                            + L" 張。\r\n合計可為 1、2、3、4、6 或 12 張（匯入會加到清單末端；要整組更換請先按「全部移除」）。").c_str(),
                    kTitle, MB_OK | MB_ICONWARNING);
        Status(L"匯入底圖失敗");
        return;
    }
    const HCURSOR cursor = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::vector<oc::WmImage> images = g_data.wmImages;
    const int first = static_cast<int>(images.size());
    wstring err;
    for (const wstring& path : paths)
        if (!oc::AddImage(images, path, err)) {
            SetCursor(cursor);
            MessageBoxW(g_wnd, (L"匯入底圖失敗：\r\n" + wstring(PathFindFileNameW(path.c_str())) + L"\r\n" + err).c_str(), kTitle, MB_OK | MB_ICONWARNING);
            Status(L"匯入底圖失敗");
            return;
        }
    CommitWm(images, first, L"已匯入 " + std::to_wstring(paths.size()) + L" 張底圖");
    SetCursor(cursor);
}

// 上移、下移與滑鼠拖曳共用：把第 from 張移到第 to 個位置（月份跟著順序），保持選取
void MoveWatermark(int from, int to) {
    const int count = static_cast<int>(g_data.wmImages.size());
    if (from < 0 || from >= count || to < 0 || to >= count || from == to) return;
    std::vector<oc::WmImage> images = g_data.wmImages;
    const auto at = images.begin();
    if (from < to) std::rotate(at + from, at + from + 1, at + to + 1);
    else std::rotate(at + to, at + from, at + from + 1);
    CommitWm(images, to, L"已調整底圖順序");
}

void RemoveWatermark() {
    const int sel = WmSel();
    if (sel < 0 || sel >= static_cast<int>(g_data.wmImages.size())) return;
    std::vector<oc::WmImage> images = g_data.wmImages;
    const wstring name = images[static_cast<size_t>(sel)].name;
    images.erase(images.begin() + sel);
    CommitWm(images, sel, L"已移除底圖 " + name);
}

void ClearWatermarks() {
    if (g_data.wmImages.empty()) return;
    std::vector<oc::WmImage> images;
    CommitWm(images, -1, L"已移除全部底圖");
}

// ================= 背景匯出 =================
unsigned __stdcall Worker(void* p) {
    std::unique_ptr<Job> job(static_cast<Job*>(p));
    JobResult r;
    wstring err;
    const oc::Watermark* wm = nullptr;
    if (!job->hasCalendar) { r.code = oc::kExportBadCsv; r.message = L"尚未匯入 CSV"; }
    else if (!LoadStoredWm(job->wm, wm, err)) { r.code = oc::kExportBadCsv; r.message = err; }
    else r.code = oc::ExportAll(job->calendar, job->stem, job->html, job->pdf, job->png, job->edge, r.message, wm, &r.report);
    r.outDir = job->outDir;
    { std::lock_guard<std::mutex> lock(g_resMx); g_result = r; }
    PostMessageW(g_wnd, WM_APP_DONE, 0, 0);
    return 0;
}

void SetBusy(bool busy) {
    g_busy = busy;
    ui::LockDrag(busy);
    for (int id : { ID_IMPORT, ID_EXP_PNG, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW, ID_WM_IMPORT }) EnableWindow(H(id), !busy);
}

// 只開啟資料夾，避免欄位內容被當成程式執行
void OpenFolder(const wstring& d) {
    const DWORD a = GetFileAttributesW(d.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ShellExecuteW(g_wnd, L"explore", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else Status(L"資料夾尚不存在");
}

// 以另存新檔決定匯出的資料夾與檔名；回傳 false 表示不匯出
bool AskExportTarget(Job& job) {
    const wchar_t* title = job.html ? L"匯出 HTML" : job.pdf ? L"匯出 PDF" : L"匯出 PNG（產生 檔名_1.png 與 檔名_2.png）";
    const wchar_t* extension = job.html ? L"html" : job.pdf ? L"pdf" : L"png";
    const COMDLG_FILTERSPEC type = job.html ? COMDLG_FILTERSPEC{ L"HTML 網頁", L"*.html" }
                                 : job.pdf ? COMDLG_FILTERSPEC{ L"PDF 文件", L"*.pdf" } : COMDLG_FILTERSPEC{ L"PNG 圖片", L"*.png" };
    wstring path;
    if (!PickSaveFile(title, type, extension, Txt(ID_OUTDIR), oc::DefaultName(job.calendar.year), !job.png, path) || g_exiting) return false;

    // 去掉副檔名得到檔名主體；HTML／PDF 沒有正確副檔名時會補上
    const wstring suffix = wstring(L".") + extension;
    const bool hasSuffix = path.size() > suffix.size() && !_wcsicmp(path.c_str() + path.size() - suffix.size(), suffix.c_str());
    job.stem = hasSuffix ? path.substr(0, path.size() - suffix.size()) : path;
    wstring dir = path.substr(0, path.find_last_of(L'\\'));
    if (!dir.empty() && dir.back() == L':') dir += L'\\';

    // 對話框只問過它看到的那個檔名；PNG 的兩個檔案與補上副檔名後的檔案在此詢問
    if (job.png || !hasSuffix) {
        wstring old;
        for (const wstring& target : oc::ExportTargets(job.stem, job.html, job.pdf, job.png))
            if (oc::FileExists(target)) old += L"\r\n" + target;
        if (!old.empty() && MessageBoxW(g_wnd, (L"下列檔案已存在，要覆寫嗎？\r\n" + old).c_str(), L"確認覆寫", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            if (!g_exiting) Status(L"已取消匯出");
            return false;
        }
        if (g_exiting) return false;
    }
    g_set.outDir = dir;
    SetTxt(ID_OUTDIR, dir);
    SaveSettings();
    job.outDir = dir;
    return true;
}

void StartExport(bool html, bool pdf, bool png) {
    if (g_busy || g_asking || g_exiting) return;
    const auto found = g_data.calendars.find(g_set.year);
    if (found == g_data.calendars.end()) {
        Status(L"尚未匯入 CSV");
        g_asking = true;
        MessageBoxW(g_wnd, L"匯出失敗\r\n\r\n尚未匯入 CSV，請到「匯入」頁匯入。", L"匯出失敗", MB_OK | MB_ICONWARNING);
        g_asking = false;
        return;
    }
    std::unique_ptr<Job> job(new Job);
    job->hasCalendar = true;
    job->calendar = found->second;
    job->edge = g_edgeOverride;
    job->html = html;
    job->pdf = pdf;
    job->png = png;
    job->wm = CurrentWm();
    g_asking = true;
    const bool go = AskExportTarget(*job);
    g_asking = false;
    if (!go) return;
    if (g_worker) { CloseHandle(g_worker); g_worker = nullptr; }
    SetBusy(true);
    Status(L"匯出中…");
    unsigned tid = 0;
    g_worker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Worker, job.get(), 0, &tid));
    if (g_worker) static_cast<void>(job.release());
    else { SetBusy(false); Status(L"無法啟動背景工作"); }
}

void OnDone() {
    if (g_exiting) return;   // 視窗關閉中，不再顯示訊息
    JobResult r;
    { std::lock_guard<std::mutex> lock(g_resMx); r = g_result; }
    SetBusy(false);
    Status(r.message);
    wstring files;
    for (const wstring& path : r.report.written) files += L"\r\n" + path;
    if (r.code == oc::kExportOk) {
        wstring text = L"匯出完成\r\n" + files;
        if (!r.report.warning.empty()) text += L"\r\n\r\n" + r.report.warning;
        text += L"\r\n\r\n要開啟資料夾嗎？";
        // 對話框開啟期間程式可能被要求結束
        if (MessageBoxW(g_wnd, text.c_str(), L"匯出完成", MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2) == IDYES && !g_exiting)
            OpenFolder(r.outDir);
        return;
    }
    wstring text = L"匯出失敗\r\n";
    if (r.report.failed.empty()) text += L"\r\n" + r.message;
    for (const wstring& reason : r.report.failed) text += L"\r\n" + reason;
    if (!files.empty()) text += L"\r\n\r\n已完成匯出：" + files;
    MessageBoxW(g_wnd, text.c_str(), L"匯出失敗", MB_OK | MB_ICONWARNING);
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
    InvalidateRect(H(ID_PV_PREV), nullptr, FALSE);
    InvalidateRect(H(ID_PV_NEXT), nullptr, FALSE);
}

struct PreviewJob {
    int year = 0;
    oc::Calendar calendar;
    wstring edge;
    oc::Watermark wm;
    int months = 6;
};

void BuildPreview(PreviewJob& job, Preview& out) {
    std::string html, pdf;
    wstring warning, err;
    const oc::Watermark* wm = nullptr;
    if (!LoadStoredWm(job.wm, wm, err) || !oc::RenderHtml(job.calendar, html, warning, err, wm, job.months)) {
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
        g_preview.message = L"尚未匯入 CSV，請到「匯入」頁按「匯入 CSV」。";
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

void PaintView(HWND h, HDC target) {
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0) return;
    ui::Buffer buffer(target, 0, 0, r.right, r.bottom);
    HDC dc = buffer.dc();
    HBRUSH back = CreateSolidBrush(ui::kBg);
    FillRect(dc, &r, back);
    DeleteObject(back);
    ui::Panel(dc, r, ui::S(10), ui::kCard);
    const size_t page = static_cast<size_t>(g_pvMonth / g_preview.months);
    if (page < g_preview.pages.size()) {
        RECT area = r;
        InflateRect(&area, -ui::S(8), -ui::S(8));
        oc::DrawBmp(dc, g_preview.pages[page], area);
        return;
    }
    HGDIOBJ of = SelectObject(dc, ui::BaseFont());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ui::kText);
    RECT t = r;
    InflateRect(&t, -ui::S(16), -ui::S(16));
    RECT calc = t;
    DrawTextW(dc, g_preview.message.c_str(), -1, &calc, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
    if (calc.bottom - calc.top < t.bottom - t.top) t.top += ((t.bottom - t.top) - (calc.bottom - calc.top)) / 2;
    DrawTextW(dc, g_preview.message.c_str(), -1, &t, DT_CENTER | DT_WORDBREAK);
    SelectObject(dc, of);
}

LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PRINTCLIENT) { PaintView(h, reinterpret_cast<HDC>(w)); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintView(h, dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ================= 版面 =================
// y 為負值時由底部起算；h 為負值時是下邊距
struct Card { int page, y, h; };
const Card kCards[] = {
    { -1, 12, 64 },                                                                       // 標題
    { kPageAbout, 136, 64 }, { kPageAbout, 486, 92 },                                    // 版權：程式資訊、作者與授權
    { kPageImport, 136, 132 }, { kPageImport, 280, -92 }, { kPageImport, -80, 40 },       // 行事曆資料、底圖、資料檔
    { kPagePreview, 136, 60 },                                                            // 預覽工具列
    { kPageExport, 136, 132 }, { kPageExport, 280, 136 }                                  // 匯出設定、匯出動作
};                                                                                        // 文字卡片見 kNoteCards

void PaintMain(HWND h, HDC target) {
    RECT r;
    GetClientRect(h, &r);
    if (r.right <= 0 || r.bottom <= 0) return;
    ui::Buffer buffer(target, 0, 0, r.right, r.bottom);
    HDC dc = buffer.dc();
    HBRUSH back = CreateSolidBrush(ui::kBg);
    FillRect(dc, &r, back);
    DeleteObject(back);
    for (const Card& c : kCards) {
        if (c.page >= 0 && c.page != g_page) continue;
        const int top = c.y < 0 ? r.bottom + ui::S(c.y) : ui::S(c.y);
        const int bottom = c.h < 0 ? r.bottom + ui::S(c.h) : top + ui::S(c.h);
        const RECT card = { ui::S(16), top, r.right - ui::S(16), bottom };
        ui::Panel(dc, card, ui::S(10), ui::kCard, ui::kLine, ui::S(1));
    }
    for (const NoteCard& c : kNoteCards) {
            if (c.page != g_page) continue;
            const RECT card = { ui::S(16), ui::S(c.y), r.right - ui::S(16), ui::S(c.y + c.h) };
            ui::Panel(dc, card, ui::S(10), ui::kCard, ui::kLine, ui::S(1));
        }
    if (g_page == kPageAbout) {    // 作者卡片右下角的標誌（原圖 206×256）
        const RECT logo = { r.right - ui::S(118), ui::S(490), r.right - ui::S(28), ui::S(574) };
        ui::DrawPng(dc, g_inst, kResBobLogo, logo);
    }
    if (g_page == kPageImport) {   // 底圖清單的外框
        const RECT frame = { ui::S(32), ui::S(416), r.right - ui::S(32), r.bottom - ui::S(104) };
        ui::Panel(dc, frame, ui::S(8), ui::kCard, ui::kLine, ui::S(1));
    }
    if (g_page == kPageExport) {   // 匯出資料夾輸入框的外框
        const RECT frame = { ui::S(124), ui::S(218), r.right - ui::S(134), ui::S(254) };
        ui::Panel(dc, frame, ui::S(8), ui::kCard, ui::kLine, ui::S(1));
    }
}

// 依視窗大小與 DPI 排列控制項
void Layout() {
    RECT r;
    GetClientRect(g_wnd, &r);
    HDWP defer = BeginDeferWindowPos(static_cast<int>(g_ctl.size()));
    for (const Ctl& c : g_ctl) {
        if (!defer) break;
        int x = ui::S(c.x), y = ui::S(c.y), w = ui::S(c.w), h = ui::S(c.h);
        if (c.flags & kStretch) w = r.right - x - w;
        if (c.flags & kRight) x = r.right - x - w;
        if (c.flags & kBottom) y = r.bottom - y;
        if (c.flags & kFill) h = r.bottom - y - h;
        defer = DeferWindowPos(defer, c.hwnd, nullptr, x, y, (std::max)(w, 0), (std::max)(h, 0), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    }
    if (defer) EndDeferWindowPos(defer);
    RedrawWindow(g_wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// 字型以外、隨 DPI 改變的尺寸
void ApplyMetrics() {
    TabCtrl_SetItemSize(g_tab, ui::S(120), ui::S(36));
    for (int id : { ID_YEAR, ID_PV_MODE, ID_WM_OPACITY, ID_WM_FIT, ID_WM_VIEW }) ui::SizeCombo(H(id), 36);
    SendMessageW(g_wmRows, LB_SETITEMHEIGHT, 0, ui::S(24));
    FreeThumbnails();   // DPI 改變時依新尺寸重做
    ui::SetThumbnails(g_wmGrid, Thumbnails());
    HICON logo = nullptr;
    if (SUCCEEDED(LoadIconWithScaleDown(g_inst, MAKEINTRESOURCEW(1), ui::S(48), ui::S(48), &logo))) {
        for (int id : { ID_LOGO, ID_ABOUT_LOGO }) SendMessageW(H(id), STM_SETICON, reinterpret_cast<WPARAM>(logo), 0);
        if (g_logo) DestroyIcon(g_logo);
        g_logo = logo;
    }
}

// ================= 建立介面 =================
void BuildUi() {
    // 先建立的控制項在 Tab 鍵順序前面
    Make(-1, L"STATIC", L"", SS_ICON | SS_REALSIZEIMAGE, 28, 20, 48, 48, ID_LOGO);
    Static(-1, kTitle, 88, 18, 400, 28, ID_APPNAME, 0, 0, ui::TitleFont());
    Static(-1, L"版本 " VER_WSTR, 88, 46, 400, 22, ID_VERSION);

    g_tab = Make(-1, WC_TABCONTROLW, L"", TCS_FIXEDWIDTH | WS_TABSTOP, 16, 88, 16, 40, ID_TAB, kStretch);
    for (int i = 0; i < 5; i++) {
        TCITEMW t = {};
        t.mask = TCIF_TEXT;
        t.pszText = const_cast<LPWSTR>(kTabName[i]);
        TabCtrl_InsertItem(g_tab, i, &t);
    }
    ui::Subclass(g_tab, ui::Kind::Tab);

    Static(kPagePreview, L"顯示", 32, 148, 40, 36);
    Combo(kPagePreview, 76, 148, 110, ID_PV_MODE);
    Button(kPagePreview, L"上半年", 198, 148, 100, ID_PV_PREV);
    Button(kPagePreview, L"下半年", 310, 148, 100, ID_PV_NEXT);
    Static(kPagePreview, L"", 426, 148, 32, 36, ID_PV_RANGE, SS_ENDELLIPSIS, kStretch, ui::HeadingFont());
    Make(kPagePreview, kViewClass, L"", 0, 16, 208, 16, 40, ID_PV_VIEW, kStretch | kFill);

    Static(kPageImport, L"行事曆資料", 32, 146, 200, 24, 0, 0, 0, ui::HeadingFont());
    Static(kPageImport, L"年度", 32, 180, 80, 36);
    Combo(kPageImport, 120, 180, 200, ID_YEAR);
    Button(kPageImport, L"匯入 CSV", 336, 180, 120, ID_IMPORT);
    Static(kPageImport, L"", 32, 228, 32, 28, ID_TOTALS, 0, kStretch, ui::KeyFont());
    Static(kPageImport, L"底圖浮水印", 32, 290, 100, 24, 0, 0, 0, ui::HeadingFont());
    Static(kPageImport, L"", 140, 290, 150, 24, ID_WM_NAME, SS_NOPREFIX | SS_ENDELLIPSIS, kStretch);
    Combo(kPageImport, 32, 284, 110, ID_WM_VIEW);
    g_ctl.back().flags = kRight;
    Button(kPageImport, L"匯入底圖", 32, 324, 104, ID_WM_IMPORT);
    Button(kPageImport, L"上移", 148, 324, 72, ID_WM_UP);
    Button(kPageImport, L"下移", 232, 324, 72, ID_WM_DOWN);
    Button(kPageImport, L"移除", 316, 324, 72, ID_WM_REMOVE);
    Button(kPageImport, L"全部移除", 400, 324, 96, ID_WM_CLEAR);
    Static(kPageImport, L"不透明度", 32, 368, 88, 36);
    Combo(kPageImport, 124, 368, 104, ID_WM_OPACITY);
    Static(kPageImport, L"顯示方式", 240, 368, 76, 36);
    Combo(kPageImport, 324, 368, 140, ID_WM_FIT);
    g_wmRows = Make(kPageImport, L"LISTBOX", L"", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP,
                    36, 420, 36, 108, ID_WM_LIST, kStretch | kFill);
    ui::TrackList(g_wmRows, WM_APP_REORDER);
    g_wmGrid = Make(kPageImport, ui::kGridClass, L"", WS_VSCROLL | WS_TABSTOP, 36, 420, 36, 108, ID_WM_OTHER, kStretch | kFill);
    ui::TrackList(g_wmGrid, WM_APP_REORDER);
    Static(kPageImport, L"", 32, 71, 32, 22, ID_DATAPATH, SS_NOPREFIX | SS_PATHELLIPSIS, kStretch | kBottom);
    SetTxt(ID_DATAPATH, (g_fallback ? L"設定檔（程式資料夾無法寫入）：" : L"設定檔：") + g_dataPath);

    Static(kPageExport, L"匯出設定", 32, 146, 200, 24, 0, 0, 0, ui::HeadingFont());
    Static(kPageExport, L"匯出年度", 32, 180, 88, 28);
    Static(kPageExport, L"", 124, 180, 32, 28, ID_EXP_YEAR, 0, kStretch, ui::KeyFont());
    Static(kPageExport, L"匯出資料夾", 32, 218, 88, 36);
    Make(kPageExport, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 132, 226, 142, 20, ID_OUTDIR, kStretch);
    Button(kPageExport, L"瀏覽", 32, 218, 90, ID_BROWSE, kRight);
    Static(kPageExport, L"匯出動作", 32, 290, 200, 24, 0, 0, 0, ui::HeadingFont());
    Button(kPageExport, L"匯出 PNG", 32, 324, 120, ID_EXP_PNG);
    Button(kPageExport, L"匯出 HTML", 164, 324, 120, ID_EXP_HTML);
    Button(kPageExport, L"匯出 PDF", 296, 324, 120, ID_EXP_PDF);
    Button(kPageExport, L"開啟瀏覽器預覽", 32, 368, 120, ID_PREVIEW);
    Button(kPageExport, L"開啟資料夾", 164, 368, 120, ID_OPENDIR);

    int line = ID_NOTE_LINE;
    for (const NoteCard& c : kNoteCards) {
        const bool compact = c.page == kPageAbout;   // 版權頁卡片較多，間距縮小
        Static(c.page, c.title, 32, c.y + (compact ? 6 : 10), 200, 24, 0, 0, 0, ui::HeadingFont());
        int y = c.y + (compact ? 30 : 44);
        const int step = compact ? 20 : 24;
        for (const wchar_t* text : c.lines) {
            if (!text) break;
            const int height = text == kOpenData ? step * 2 : step;
            if (wcsstr(text, L"<a ")) (wcsstr(text, kDataUrl) ? g_dataLink : g_termsLink) = Link(c.page, text, 32, y, 32, line++, kStretch);
            else if (text == kOpenData) Static(c.page, text, 32, y, 32, height, line++, SS_NOPREFIX | SS_EDITCONTROL, kStretch);
            else Static(c.page, text, 32, y, 32, height, line++, SS_NOPREFIX | SS_ENDELLIPSIS, kStretch);
            y += height;
        }
    }

    Make(kPageAbout, L"STATIC", L"", SS_ICON | SS_REALSIZEIMAGE, 32, 144, 48, 48, ID_ABOUT_LOGO);
    Static(kPageAbout, kTitle, 96, 138, 32, 28, ID_ABOUT_NAME, 0, kStretch, ui::TitleFont());
    Static(kPageAbout, L"版本 " VER_WSTR, 96, 170, 196, 22, ID_ABOUT_VERSION);
    Static(kPageAbout, kCopyright, 300, 170, 32, 22, ID_ABOUT_COPY, SS_NOPREFIX, kStretch);

    // 作者與授權；右側留給標誌
    Static(kPageAbout, L"作\u3000\u3000者：", 32, 492, 84, 20);
    Static(kPageAbout, L"嘸用", 120, 492, 126, 20, ID_AUTHOR, 0, kStretch);
    Static(kPageAbout, L"授權說明：", 32, 512, 84, 20);
    Static(kPageAbout, L"本程式採用 MIT License（不含政府資料與 bob.tw 標誌）", 120, 512, 126, 20, ID_LICENSE, 0, kStretch);
    Link(kPageAbout, L"歡迎推廣 <a href=\"https://web.ija.one\">https://web.ija.one</a>", 120, 532, 126, ID_LINK_SITE, kStretch);
    Static(kPageAbout, L"專案網址：", 32, 552, 84, 20);
    Link(kPageAbout, L"<a href=\"https://github.com/mybobtw\">https://github.com/mybobtw</a>", 120, 552, 126, ID_LINK_PROJECT, kStretch);

    Static(-1, L"", 32, 32, 32, 22, ID_STATUS, SS_NOPREFIX | SS_PATHELLIPSIS, kStretch | kBottom);

    for (int v = oc::kOpacityMin; v <= oc::kOpacityMax; v += 5) {
        ComboAdd(ID_WM_OPACITY, std::to_wstring(v) + L"%");
        if (v <= g_set.wmOpacity) SendMessageW(H(ID_WM_OPACITY), CB_SETCURSEL, static_cast<WPARAM>((v - oc::kOpacityMin) / 5), 0);
    }
    ComboAdd(ID_WM_FIT, L"置中");
    ComboAdd(ID_WM_FIT, L"拉伸填滿");
    SendMessageW(H(ID_WM_FIT), CB_SETCURSEL, g_set.wmStretch ? 1 : 0, 0);
    ComboAdd(ID_WM_VIEW, L"縮圖");
    ComboAdd(ID_WM_VIEW, L"清單");
    SendMessageW(H(ID_WM_VIEW), CB_SETCURSEL, g_set.wmList ? 1 : 0, 0);
    ApplyWmView();
    RefreshWm();
    for (int i = 0; i < 4; i++) {
        ComboAdd(ID_PV_MODE, std::to_wstring(kViewMonths[i]) + L" 個月");
        if (kViewMonths[i] == g_set.previewMonths) SendMessageW(H(ID_PV_MODE), CB_SETCURSEL, static_cast<WPARAM>(i), 0);
    }
    SetTxt(ID_OUTDIR, g_set.outDir);
    FillYears();
    ApplyMetrics();
    ShowPage(kPageImport);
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
    case ID_WM_IMPORT: ImportWatermarks(); break;
    case ID_WM_UP: MoveWatermark(WmSel(), WmSel() - 1); break;
    case ID_WM_DOWN: MoveWatermark(WmSel(), WmSel() + 1); break;
    case ID_WM_REMOVE: RemoveWatermark(); break;
    case ID_WM_CLEAR: ClearWatermarks(); break;
    case ID_WM_LIST:
        if (code == LBN_SELCHANGE) UpdateWmButtons();
        break;
    case ID_WM_VIEW:
        if (code == CBN_SELCHANGE && ComboSel(ID_WM_VIEW) >= 0) {
            g_set.wmList = ComboSel(ID_WM_VIEW) == 1;
            SaveSettings();
            ApplyWmView();
        }
        break;
    case ID_WM_OPACITY: case ID_WM_FIT:
        if (code == CBN_SELCHANGE && ComboSel(ID_WM_OPACITY) >= 0 && ComboSel(ID_WM_FIT) >= 0) {
            g_set.wmOpacity = oc::kOpacityMin + 5 * ComboSel(ID_WM_OPACITY);
            g_set.wmStretch = ComboSel(ID_WM_FIT) == 1;
            SaveSettings();
            if (!g_data.wmImages.empty()) RequestPreview();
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
    case ID_EXP_PNG: StartExport(false, false, true); break;
    case ID_EXP_HTML: StartExport(true, false, false); break;
    case ID_EXP_PDF: StartExport(false, true, false); break;
    case ID_PREVIEW: {
        std::string html;
        wstring warning, err, path = g_dataDir + L"\\preview.html";
        const auto found = g_data.calendars.find(g_set.year);
        if (found == g_data.calendars.end()) { Status(L"尚未匯入 CSV"); break; }
        oc::Watermark stored = CurrentWm();
        const oc::Watermark* wm = nullptr;
        if (!LoadStoredWm(stored, wm, err) || !oc::RenderHtml(found->second, html, warning, err, wm) || !oc::AtomicWrite(path, html, err)) {
            MessageBoxW(g_wnd, err.c_str(), kTitle, MB_OK | MB_ICONWARNING);
            break;
        }
        ShellExecuteW(g_wnd, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        Status(warning.empty() ? L"已開啟預覽" : warning);
        break;
    }
    case ID_OPENDIR: OpenFolder(Txt(ID_OUTDIR)); break;
    default: break;
    }
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        ui::SetDpi(static_cast<int>(GetDpiForWindow(h)), h);
        BuildUi();
        return 0;
    case WM_APP_DONE: OnDone(); return 0;
    case WM_APP_REORDER: MoveWatermark(static_cast<int>(w), static_cast<int>(l)); return 0;
    case WM_APP_PREVIEW: OnPreviewDone(); return 0;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED && g_tab) Layout();
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintMain(h, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: PaintMain(h, reinterpret_cast<HDC>(w)); return 0;
    case WM_DPICHANGED: {
        ui::SetDpi(HIWORD(w), h);
        ApplyMetrics();
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        // 最小用戶區 680×620，但不超過工作區
        const UINT dpi = GetDpiForWindow(h);
        RECT r = { 0, 0, MulDiv(680, dpi, 96), MulDiv(620, dpi, 96) };
        AdjustWindowRectExForDpi(&r, static_cast<DWORD>(GetWindowLongPtrW(h, GWL_STYLE)), FALSE, 0, dpi);
        MONITORINFO mi = { sizeof mi };
        POINT size = { r.right - r.left, r.bottom - r.top };
        if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
            size.x = (std::min)(size.x, mi.rcWork.right - mi.rcWork.left);
            size.y = (std::min)(size.y, mi.rcWork.bottom - mi.rcWork.top);
        }
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = size;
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
        // 只開啟固定的四個 https 網址，由系統預設瀏覽器處理
        if (n->code == NM_CLICK || n->code == NM_RETURN) {
            const wchar_t* url = n->hwndFrom == g_dataLink ? kDataUrl : n->hwndFrom == g_termsLink ? kLicenseUrl : n->idFrom == ID_LINK_SITE ? kSiteUrl
                                 : n->idFrom == ID_LINK_PROJECT ? kProjectUrl : nullptr;
            if (url) {
                ShellExecuteW(h, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            }
        }
        if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE) {
            int page = TabCtrl_GetCurSel(g_tab);
            ShowPage(page);
        }
        return 0;
    }
    case WM_MEASUREITEM: ui::MeasureItem(reinterpret_cast<MEASUREITEMSTRUCT*>(l)); return TRUE;
    case WM_DRAWITEM: ui::DrawItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(w);
        int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        COLORREF c = ui::kText;
        if (id == ID_APPNAME || id == ID_ABOUT_NAME) c = RGB(194, 24, 91);
        else if (id == ID_VERSION || id == ID_ABOUT_VERSION) c = RGB(96, 125, 139);
        else if (id == ID_TOTALS) c = RGB(16, 110, 50);
        else if (id == ID_STATUS) c = RGB(170, 70, 0);
        else if (id == ID_WM_NAME && !oc::AllowedCount(g_data.wmImages.size())) c = RGB(196, 30, 30);
        const COLORREF back = id == ID_STATUS ? ui::kBg : ui::kCard;
        SetTextColor(dc, c);
        SetBkColor(dc, back);
        SetDCBrushColor(dc, back);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, ui::kText);
        SetBkColor(dc, ui::kCard);
        SetDCBrushColor(dc, ui::kCard);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_COMMAND:
        if (HIWORD(w) == CBN_CLOSEUP) InvalidateRect(reinterpret_cast<HWND>(l), nullptr, FALSE);
        OnCommand(LOWORD(w), HIWORD(w));
        return 0;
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

int CliExport(const wstring& csv, const wstring& outDir, const std::vector<wstring>& images, int opacity) {
    oc::Calendar cal;
    wstring err;
    if (!oc::LoadCalendar(csv, cal, err)) { CliPrint(L"CSV 錯誤：" + err); return oc::kExportBadCsv; }
    oc::Watermark store;
    const oc::Watermark* wm = nullptr;
    if (!oc::AllowedCount(images.size())) {
        CliPrint(L"底圖錯誤：張數須為 0、1、2、3、4、6 或 12（本次 " + std::to_wstring(images.size()) + L" 張）");
        return oc::kExportBadCsv;
    }
    for (const wstring& image : images)
        if (!oc::AddImage(store.images, image, err)) { CliPrint(L"底圖錯誤：" + image + L"：" + err); return oc::kExportBadCsv; }
    if (!images.empty()) {
        store.opacity = opacity;
        wm = &store;
    }
    wstring stem;
    if (!oc::DefaultStem(cal.year, outDir, stem)) { CliPrint(L"匯出資料夾路徑無效"); return oc::kExportHtmlFail; }
    int code = oc::ExportAll(cal, stem, true, true, true, g_edgeOverride, err, wm);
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
    std::vector<wstring> images;   // 依參數順序對應 1、2、…月並重覆填滿
    int opacity = oc::kOpacityDefault;
    bool cli = false, bad = false, wmArgs = false;
    for (int i = 1; argv && i < argc; i++) {
        if (!wcscmp(argv[i], L"--tray")) continue;   // 舊版開機啟動參數，忽略
        else if (!wcscmp(argv[i], L"--edge") && i + 1 < argc) g_edgeOverride = argv[++i];
        else if (!wcscmp(argv[i], L"--export") && i + 2 < argc) { cli = true; csv = argv[++i]; outDir = argv[++i]; }
        else if (!wcscmp(argv[i], L"--watermark") && i + 1 < argc) { images.push_back(argv[++i]); wmArgs = true; if (images.back().empty()) bad = true; }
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
        CliPrint(L"用法：office-calendar_x64.exe [--edge <msedge.exe>] [--export <CSV> <輸出資料夾> [--watermark <圖檔>]…（最多 12 張，依序對應各月） [--opacity 5-60]]");
        return oc::kExportBadCsv;
    }
    // 命令列在本執行緒轉 PNG（WinRT），需使用多執行緒套間；介面維持單執行緒套間
    const DWORD com = cli ? COINIT_MULTITHREADED : COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE;
    if (FAILED(CoInitializeEx(nullptr, com))) return 1;
    if (cli) return CliExport(csv, outDir, images, opacity);

    g_mutex = CreateMutexW(nullptr, TRUE, L"Local\\office-calendar-single-instance");
    if (g_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {   // 已有執行中的程式：提醒後喚醒它（不讀寫資料檔）
        MessageBoxW(nullptr, L"辦公日曆表產生器已在執行中。\r\n\r\n按「確定」切換到執行中的視窗。", kTitle, MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        // 正在結束的舊視窗已隱藏（鎖已先放開），只找看得到的視窗
        HWND other = nullptr;
        while ((other = FindWindowExW(nullptr, other, kClass, nullptr)) != nullptr && !IsWindowVisible(other)) {}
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

    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_TAB_CLASSES | ICC_STANDARD_CLASSES | ICC_LINK_CLASS };
    InitCommonControlsEx(&ic);
    ui::Startup();
    ui::RegisterGrid(hi);

    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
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
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT work = { 0, 0, 1024, 768 };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    HWND wnd = CreateWindowExW(0, kClass, kTitle, style, work.left, work.top, 800, 600, nullptr, nullptr, hi, nullptr);
    if (!wnd) return 1;
    // 預設大小足以閱讀整頁：依視窗的 DPI 換算，不超過工作區並置中
    const UINT dpi = GetDpiForWindow(wnd);
    RECT rc = { 0, 0, MulDiv(1060, dpi, 96), MulDiv(900, dpi, 96) };
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    MONITORINFO mi = { sizeof mi };
    if (GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi)) work = mi.rcWork;
    const int ww = (std::min)(static_cast<int>(rc.right - rc.left), static_cast<int>(work.right - work.left));
    const int wh = (std::min)(static_cast<int>(rc.bottom - rc.top), static_cast<int>(work.bottom - work.top));
    SetWindowPos(wnd, nullptr, work.left + (work.right - work.left - ww) / 2, work.top + (work.bottom - work.top - wh) / 2, ww, wh,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(wnd, SW_SHOW);
    UpdateWindow(wnd);
    if (!g_notice.empty()) PostMessageW(wnd, WM_APP_NOTICE, 0, 0);
    if (oc::FindEdge(g_edgeOverride).empty()) PostMessageW(wnd, WM_APP_ENV, 0, 0);   // 啟動環境檢查

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(wnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    FreeThumbnails();
    ui::Shutdown();
    return 0;
}
