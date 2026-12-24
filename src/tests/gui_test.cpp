// GUI 整合測試：實際啟動 EXE 操作介面。
// 用法：gui_test <exe 完整路徑> <build 資料夾完整路徑> <2027.csv 完整路徑>
// APPDATA 會指向 build 下的測試資料夾。
#include <array>
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#include <algorithm>
using std::min;
using std::max;
#pragma warning(push)
#pragma warning(disable: 4458 6385 6386 6387 6101 28251 28252 28253)
#include <gdiplus.h>
#pragma warning(pop)
#include <stdio.h>
#include <initializer_list>
#include <string>
#include <vector>
#include "../store.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "version.lib")

using std::wstring;

// 需與 src/main.cpp 一致
static const wchar_t* const kClass = L"OfficeCalendar_Main";
static const int ID_TAB = 100, ID_YEAR = 110, ID_IMPORT = 111, ID_PV_PREV = 160, ID_PV_NEXT = 161, ID_PV_VIEW = 162, ID_PV_MODE = 163;
static const int ID_OUTDIR = 112, ID_EXP_HTML = 114, ID_EXP_PDF = 115, ID_PREVIEW = 116, ID_TOTALS = 118, ID_EXP_PNG = 119, ID_EXP_YEAR = 120;
static const int ID_WM_IMPORT = 170, ID_WM_REMOVE = 171, ID_WM_NAME = 172, ID_WM_OPACITY = 173, ID_WM_FIT = 174, ID_DATAPATH = 175;
static const int ID_STATUS = 150;
static const int ID_WM_LIST = 176, ID_WM_UP = 177, ID_WM_DOWN = 178, ID_WM_CLEAR = 179;
static const int ID_NOTE_FIRST = 180, ID_NOTE_LAST = 186, ID_ABOUT_FIRST = 187, ID_ABOUT_LAST = 195;
static const int ID_ABOUT_WRAP = 191, ID_LINK_TERMS = 192, ID_LINK_DATA = 193;   // 顯名聲明長句、授權條款行、來源行
static const int ID_AUTHOR = 210, ID_LINK_SITE = 211, ID_LICENSE = 212, ID_LINK_PROJECT = 213;
static const int ID_WM_VIEW = 214;
static const int ID_ABOUT_LOGO = 200, ID_ABOUT_NAME = 201, ID_ABOUT_VERSION = 202, ID_ABOUT_COPY = 203;
static const int kTabImport = 0, kTabPreview = 1, kTabExport = 2, kTabNotes = 3, kTabAbout = 4;

static int g_fail = 0, g_pass = 0;
static void Check(bool ok, const char* what) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    fflush(stdout);
    if (ok) g_pass++; else g_fail++;
}

static std::vector<HANDLE> g_procs;   // 本測試啟動的行程

struct Proc { HANDLE h = nullptr; DWORD pid = 0; };
static wstring g_exe;
static Proc Launch(const wstring& args) {
    wstring cmd = L"\"" + g_exe + L"\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    Proc p;
    if (CreateProcessW(g_exe.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        p.h = pi.hProcess;
        p.pid = pi.dwProcessId;
        g_procs.push_back(p.h);
    }
    return p;
}
static bool Exited(const Proc& p, DWORD ms) { return WaitForSingleObject(p.h, ms) == WAIT_OBJECT_0; }

struct Find { DWORD pid; const wchar_t* cls; HWND found; };
static HWND FindTop(DWORD pid, const wchar_t* cls, DWORD ms) {
    ULONGLONG t0 = GetTickCount64();
    do {
        Find f = { pid, cls, nullptr };
        EnumWindows([](HWND h, LPARAM l) -> BOOL {
            Find* f2 = reinterpret_cast<Find*>(l);
            DWORD pid2 = 0;
            GetWindowThreadProcessId(h, &pid2);
            wchar_t c[64] = L"";
            GetClassNameW(h, c, 64);
            if (pid2 == f2->pid && !wcscmp(c, f2->cls) && (IsWindowVisible(h) || !wcscmp(f2->cls, kClass))) { f2->found = h; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&f));
        if (f.found) return f.found;
        Sleep(100);
    } while (GetTickCount64() - t0 < ms);
    return nullptr;
}

static wstring AllText(HWND top) {
    wstring all;
    EnumChildWindows(top, [](HWND h, LPARAM l) -> BOOL {
        wchar_t b[1024] = L"";
        SendMessageW(h, WM_GETTEXT, 1024, reinterpret_cast<LPARAM>(b));
        *reinterpret_cast<wstring*>(l) += b;
        *reinterpret_cast<wstring*>(l) += L"\n";
        return TRUE;
    }, reinterpret_cast<LPARAM>(&all));
    return all;
}

static bool Exists(const wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static void RemoveTree(const wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(p);
            else DeleteFileW(p.c_str());
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    RemoveDirectoryW(dir.c_str());
}

static bool SavePng(HBITMAP bm, const wstring& path) {
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(n, size, info);
    for (UINT i = 0; i < n; i++)
        if (!wcscmp(info[i].MimeType, L"image/png")) {
            Gdiplus::Bitmap b(bm, nullptr);
            return b.Save(path.c_str(), &info[i].Clsid) == Gdiplus::Ok;
        }
    return false;
}

static bool Shot(HWND w, const wstring& path) {
    Sleep(500);
    RECT r;
    GetWindowRect(w, &r);
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, r.right - r.left, r.bottom - r.top);
    HGDIOBJ old = SelectObject(dc, bm);
    bool ok = PrintWindow(w, dc, 2 /* PW_RENDERFULLCONTENT */) != 0;
    SelectObject(dc, old);
    ok = ok && SavePng(bm, path);
    DeleteObject(bm);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return ok;
}

static bool ShotIcon(const wstring& path) {
    HMODULE m = LoadLibraryExW(g_exe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) return false;
    HICON ic = static_cast<HICON>(LoadImageW(m, MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0));
    bool ok = false;
    if (ic) {
        HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
        HBITMAP bm = CreateCompatibleBitmap(screen, 256, 256);
        HGDIOBJ old = SelectObject(dc, bm);
        RECT r = { 0, 0, 256, 256 };
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        DrawIconEx(dc, 0, 0, ic, 256, 256, 0, nullptr, DI_NORMAL);
        SelectObject(dc, old);
        ok = SavePng(bm, path);
        DeleteObject(bm);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        DestroyIcon(ic);
    }
    FreeLibrary(m);
    return ok;
}

// EXE 內的圖示含 16–256 各尺寸，且為 src\logo.webp 的圖樣（上方橘色帶、下緣藍色框）
static void TestIcon() {
    HMODULE m = LoadLibraryExW(g_exe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) { Check(false, "load exe resources"); return; }
    std::vector<int> sizes;
    HRSRC res = FindResourceW(m, MAKEINTRESOURCEW(1), reinterpret_cast<LPCWSTR>(RT_GROUP_ICON));
    const HGLOBAL loaded = res ? LoadResource(m, res) : nullptr;
    const BYTE* group = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    if (group)
        for (int i = 0; i < group[4]; i++) sizes.push_back(group[6 + 14 * i] ? group[6 + 14 * i] : 256);
    Check(sizes == std::vector<int>{ 16, 20, 24, 32, 40, 48, 64, 128, 256 }, "icon holds sizes 16 to 256");
    HICON icon = static_cast<HICON>(LoadImageW(m, MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0));
    bool orange = false, blue = false;
    if (icon) {
        HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
        HBITMAP bm = CreateCompatibleBitmap(screen, 256, 256);
        HGDIOBJ old = SelectObject(dc, bm);
        DrawIconEx(dc, 0, 0, icon, 256, 256, 0, nullptr, DI_NORMAL);
        const COLORREF a = GetPixel(dc, 72, 64), b = GetPixel(dc, 128, 238);
        orange = GetRValue(a) > 200 && GetGValue(a) > 80 && GetGValue(a) < 200 && GetBValue(a) < 130;
        blue = GetBValue(b) > 130 && GetRValue(b) < 90;
        SelectObject(dc, old);
        DeleteObject(bm);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        DestroyIcon(icon);
    }
    Check(orange && blue, "icon shows the new logo");
    FreeLibrary(m);
}

static bool IsStamp(const wchar_t* s) {
    if (wcslen(s) != 15) return false;
    for (int i = 0; i < 15; i++)
        if (i == 8 ? s[i] != L'_' : (s[i] < L'0' || s[i] > L'9')) return false;
    return true;
}

static void TestVersion() {
    DWORD dummy = 0, size = GetFileVersionInfoSizeW(g_exe.c_str(), &dummy);
    std::vector<BYTE> data(size ? size : 1);
    bool ok = size && GetFileVersionInfoW(g_exe.c_str(), 0, size, data.data());
    for (const wchar_t* key : { L"\\StringFileInfo\\040404B0\\FileVersion", L"\\StringFileInfo\\040404B0\\ProductVersion" }) {
        void* p = nullptr;
        UINT len = 0;
        bool good = ok && VerQueryValueW(data.data(), key, &p, &len) && p && IsStamp(static_cast<wchar_t*>(p));
        if (good) printf("  version = %ls\n", static_cast<wchar_t*>(p));
        Check(good, "VERSIONINFO string is YYYYMMDD_HHMMSS");
    }
    void* owner = nullptr;
    UINT length = 0;
    Check(ok && VerQueryValueW(data.data(), L"\\StringFileInfo\\040404B0\\LegalCopyright", &owner, &length) && owner
          && !wcscmp(static_cast<wchar_t*>(owner), L"Copyright © 2026 office-calendar"), "VERSIONINFO copyright line");
}

static const wchar_t* const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static wstring RunValue(bool* present) {
    wchar_t b[2048] = L"";
    DWORD size = sizeof b;
    *present = RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"office-calendar", RRF_RT_REG_SZ, nullptr, b, &size) == ERROR_SUCCESS;
    return *present ? wstring(b) : wstring();
}

static wstring ViewText(HWND w) {
    wchar_t t[512] = L"";
    SendMessageW(GetDlgItem(w, ID_PV_VIEW), WM_GETTEXT, 512, reinterpret_cast<LPARAM>(t));
    return t;
}
static bool WaitView(HWND w, const wchar_t* part, DWORD ms) {
    ULONGLONG t0 = GetTickCount64();
    while (ViewText(w).find(part) == wstring::npos) {
        if (GetTickCount64() - t0 > ms) { printf("  preview text: %ls\n", ViewText(w).c_str()); return false; }
        Sleep(200);
    }
    return true;
}

// 選擇下拉項目並通知主視窗
static void Select(HWND w, int id, int index) {
    SendMessageW(GetDlgItem(w, id), CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(id, CBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, id)));
}

// 按下會開啟「開啟檔案」對話框的按鈕，填入路徑後確定
static void OpenFile(const Proc& p, HWND w, int button, const wstring& path) {
    PostMessageW(w, WM_COMMAND, button, 0);
    HWND dlg = FindTop(p.pid, L"#32770", 15000);
    HWND edit = nullptr;
    for (int i = 0; dlg && !edit && i < 50; i++) {
        Sleep(200);
        EnumChildWindows(dlg, [](HWND h, LPARAM l) -> BOOL {
            wchar_t c[64] = L"", pc[64] = L"", gc[64] = L"";
            GetClassNameW(h, c, 64);
            GetClassNameW(GetParent(h), pc, 64);
            GetClassNameW(GetParent(GetParent(h)), gc, 64);
            if (!wcscmp(c, L"Edit") && !wcscmp(pc, L"ComboBox") && !wcscmp(gc, L"ComboBoxEx32")) { *reinterpret_cast<HWND*>(l) = h; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&edit));
    }
    Check(edit != nullptr, "open-file dialog found");
    if (edit) {
        Sleep(500);
        SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(path.c_str()));
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
    }
}

static std::string ReadAll(const wstring& path) {
    std::string out;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return out;
    std::vector<char> b(65536);
    size_t n;
    while ((n = fread(b.data(), 1, b.size(), f)) > 0) out.append(b.data(), n);
    fclose(f);
    return out;
}

static bool Exists(const wstring& p);
static bool Enabled(HWND w, int id);
static void Close(HWND w);
static std::vector<wstring> Files(const wstring& dir);
static bool IsA4Png(const std::string& s);
static wstring CtlText(HWND w, int id);

static wstring Wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    wstring out(static_cast<size_t>(n), L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
    return out;
}

// 依標題尋找本行程顯示中的對話框
static HWND FindDialog(DWORD pid, const wchar_t* title, DWORD ms) {
    const ULONGLONG t0 = GetTickCount64();
    do {
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"#32770", title)) != nullptr;) {
            DWORD owner = 0;
            GetWindowThreadProcessId(h, &owner);
            if (owner == pid && IsWindowVisible(h)) return h;
        }
        Sleep(100);
    } while (GetTickCount64() - t0 < ms);
    return nullptr;
}

static void Answer(HWND dlg, int id) {
    PostMessageW(dlg, WM_COMMAND, id, 0);
    for (int i = 0; IsWindow(dlg) && IsWindowVisible(dlg) && i < 100; i++) Sleep(100);
}

static const wchar_t* DialogTitle(int button) {
    return button == ID_EXP_HTML ? L"匯出 HTML" : button == ID_EXP_PDF ? L"匯出 PDF" : L"匯出 PNG（產生 檔名_1.png 與 檔名_2.png）";
}

// 按下匯出按鈕，回傳另存新檔對話框與其檔名欄
static HWND SaveDialog(const Proc& p, HWND w, int button, HWND* edit) {
    PostMessageW(w, WM_COMMAND, button, 0);
    HWND dlg = FindDialog(p.pid, DialogTitle(button), 15000);
    *edit = nullptr;
    for (int i = 0; dlg && !*edit && i < 50; i++) {
        Sleep(200);
        EnumChildWindows(dlg, [](HWND h, LPARAM l) -> BOOL {
            wchar_t c[64] = L"", pc[64] = L"";
            GetClassNameW(h, c, 64);
            GetClassNameW(GetParent(h), pc, 64);
            if (!wcscmp(c, L"Edit") && !wcscmp(pc, L"ComboBox") && IsWindowVisible(h)) { *reinterpret_cast<HWND*>(l) = h; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(edit));
    }
    if (!*edit) Check(false, "save dialog found");
    Sleep(500);
    return dlg;
}

static wstring EditText(HWND edit) {
    wchar_t t[1024] = L"";
    SendMessageW(edit, WM_GETTEXT, 1024, reinterpret_cast<LPARAM>(t));
    return t;
}
static void Type(HWND edit, const wstring& text) { SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str())); }

// 在另存新檔輸入 name（完整路徑；空字串表示用預設值）後存檔或取消
static bool SaveAs(const Proc& p, HWND w, int button, const wstring& name, bool accept = true) {
    HWND edit = nullptr;
    HWND dlg = SaveDialog(p, w, button, &edit);
    if (!edit) return false;
    if (!name.empty()) Type(edit, name);
    Answer(dlg, accept ? IDOK : IDCANCEL);
    return true;
}

// 匯出到 folder，檔名用預設值
static bool PickExportFolder(const Proc& p, HWND w, int button, const wstring& folder) {
    CreateDirectoryW(folder.c_str(), nullptr);
    return SaveAs(p, w, button, folder + L"\\116年行事曆");
}

// 對話框內建的覆寫詢問（工作對話框）
static HWND NativePrompt(const Proc& p) { return FindDialog(p.pid, L"確認另存新檔", 10000); }
static void Click(HWND task, int id) {
    PostMessageW(task, TDM_CLICK_BUTTON, static_cast<WPARAM>(id), 0);
    for (int i = 0; IsWindow(task) && IsWindowVisible(task) && i < 100; i++) Sleep(100);
}

// 等結果訊息框出現，回傳其文字後關閉（完成框回答「否」，不開啟資料夾）
static wstring Result(const Proc& p, const wchar_t* title) {
    HWND box = FindDialog(p.pid, title, 180000);
    if (!box) return wstring();
    const wstring text = AllText(box);
    Answer(box, wcscmp(title, L"匯出完成") ? IDOK : IDNO);
    return text;
}

// 匯出到 folder（需沒有同名檔案）並等到完成訊息
static wstring Export(const Proc& p, HWND w, int button, const wstring& folder) {
    if (!PickExportFolder(p, w, button, folder)) return wstring();
    const wstring text = Result(p, L"匯出完成");
    Check(!text.empty(), "completion message shown");
    return text;
}

// 對話框關閉後主程式才開始匯出，等匯出按鈕停用
static bool WaitBusy(HWND w) {
    for (int i = 0; i < 200; i++) {
        if (!IsWindowEnabled(GetDlgItem(w, ID_EXP_PDF))) return true;
        Sleep(50);
    }
    return false;
}

static bool Has(const wstring& text, const wstring& part) { return text.find(part) != wstring::npos; }

static void WriteKeep(const wstring& path) {
    FILE* f = nullptr;
    if (!_wfopen_s(&f, path.c_str(), L"wb") && f) { fputs("keep", f); fclose(f); }
}

// 另存新檔的預設與自訂檔名、覆寫詢問、完成與失敗訊息
static void TestExportDialogs(const Proc& p, HWND w, const wstring& root, const wstring& xml) {
    const wstring dir = root + L"\\ask", html = dir + L"\\116年行事曆.html";
    CreateDirectoryW(dir.c_str(), nullptr);
    const wstring before = CtlText(w, ID_OUTDIR);
    const std::string saved = ReadAll(xml);

    Check(SaveAs(p, w, ID_EXP_HTML, dir + L"\\116年行事曆", false), "export button opens Save As");
    Sleep(1000);
    Check(CtlText(w, ID_OUTDIR) == before && ReadAll(xml) == saved && !Exists(html) && Enabled(w, ID_EXP_HTML)
          && !FindDialog(p.pid, L"匯出完成", 0), "cancelling Save As does nothing");

    const wstring done = Export(p, w, ID_EXP_HTML, dir);
    Check(Has(done, L"匯出完成") && Has(done, html) && Has(done, L"開啟資料夾"), "completion lists the file and offers the folder");
    Check(CtlText(w, ID_OUTDIR) == dir && Has(Wide(ReadAll(xml)), dir), "chosen folder shown and saved");
    Check(Has(CtlText(w, ID_STATUS), html), "status line kept");

    // 不輸入直接存檔：預設檔名、起始資料夾為目前的匯出資料夾，同名時由對話框詢問
    WriteKeep(html);
    HWND edit = nullptr;
    HWND dlg = SaveDialog(p, w, ID_EXP_HTML, &edit);
    printf("  default file name = %ls\n", EditText(edit).c_str());
    Check(Has(EditText(edit), L"116年行事曆"), "default file name");
    PostMessageW(dlg, WM_COMMAND, IDOK, 0);
    HWND ask = NativePrompt(p);
    Check(ask != nullptr, "same name in the current folder prompts");
    if (ask) Click(ask, IDNO);
    Sleep(500);
    Check(IsWindowVisible(dlg) && ReadAll(html) == "keep", "declining returns to Save As");
    Answer(dlg, IDCANCEL);
    Check(ReadAll(html) == "keep" && !FindDialog(p.pid, L"匯出完成", 0), "then cancel keeps the file");
    dlg = SaveDialog(p, w, ID_EXP_HTML, &edit);
    PostMessageW(dlg, WM_COMMAND, IDOK, 0);
    ask = NativePrompt(p);
    if (ask) Click(ask, IDYES);
    Check(ask && Has(Result(p, L"匯出完成"), html) && ReadAll(html) != "keep", "accepting overwrites the file");

    // 自訂檔名（中文、空格與多個句點）與另一個資料夾
    const wstring named = root + L"\\ask_named", custom = named + L"\\我的 行事曆 v1.2";
    CreateDirectoryW(named.c_str(), nullptr);
    SaveAs(p, w, ID_EXP_HTML, custom);
    Check(Has(Result(p, L"匯出完成"), custom + L".html") && Exists(custom + L".html") && Files(named).size() == 1
          && CtlText(w, ID_OUTDIR) == named, "custom name writes exactly that HTML file");
    SaveAs(p, w, ID_EXP_PDF, custom);
    Check(Has(Result(p, L"匯出完成"), custom + L".pdf") && ReadAll(custom + L".pdf").compare(0, 5, "%PDF-") == 0 && Files(named).size() == 2,
          "custom name writes exactly that PDF file");

    // 輸入其他副檔名：補上 .html，補上後的檔案已存在時自行詢問
    const wstring other = named + L"\\note.txt";
    WriteKeep(other + L".html");
    SaveAs(p, w, ID_EXP_HTML, other);
    ask = FindDialog(p.pid, L"確認覆寫", 15000);
    Check(ask && Has(AllText(ask), other + L".html"), "appended extension: existing file prompts");
    if (ask) Answer(ask, IDNO);
    Sleep(500);
    Check(ReadAll(other + L".html") == "keep" && !Exists(other) && Has(CtlText(w, ID_STATUS), L"已取消"), "appended extension: declining keeps the file");

    // PNG：寫出 _1、_2；單獨的同名 .png 不詢問也不更動
    const wstring pics = root + L"\\ask_png", stem = pics + L"\\年曆.2027", one = stem + L"_1.png", two = stem + L"_2.png";
    CreateDirectoryW(pics.c_str(), nullptr);
    WriteKeep(stem + L".png");
    SaveAs(p, w, ID_EXP_PNG, stem);
    const wstring png = Result(p, L"匯出完成");
    Check(Has(png, one) && Has(png, two) && IsA4Png(ReadAll(one)) && IsA4Png(ReadAll(two)) && ReadAll(stem + L".png") == "keep" && Files(pics).size() == 3,
          "PNG writes name_1 and name_2 and leaves name.png alone");

    WriteKeep(two);
    SaveAs(p, w, ID_EXP_HTML, dir + L"\\116年行事曆", false);   // 只為確認取消不改資料夾
    CreateDirectoryW((root + L"\\elsewhere").c_str(), nullptr);
    Export(p, w, ID_EXP_HTML, root + L"\\elsewhere");
    SaveAs(p, w, ID_EXP_PNG, stem + L".png");
    ask = FindDialog(p.pid, L"確認覆寫", 15000);
    Check(ask && Has(AllText(ask), one) && Has(AllText(ask), two), "existing PNG pages prompt");
    if (ask) Answer(ask, IDNO);
    Sleep(500);
    Check(ReadAll(two) == "keep" && CtlText(w, ID_OUTDIR) == root + L"\\elsewhere" && Enabled(w, ID_EXP_PNG), "declining keeps pages and folder");
    SaveAs(p, w, ID_EXP_PNG, stem);
    ask = FindDialog(p.pid, L"確認覆寫", 15000);
    if (ask) Answer(ask, IDYES);
    Check(ask && Has(Result(p, L"匯出完成"), two) && IsA4Png(ReadAll(two)) && CtlText(w, ID_OUTDIR) == pics, "accepting overwrites the pages");

    // 第二頁的檔名被資料夾占用：失敗訊息列出原因與已寫出的第一頁
    const wstring part = root + L"\\ask_fail", second = part + L"\\116年行事曆_2.png";
    CreateDirectoryW(part.c_str(), nullptr);
    CreateDirectoryW(second.c_str(), nullptr);
    PickExportFolder(p, w, ID_EXP_PNG, part);
    const wstring failed = Result(p, L"匯出失敗");
    Check(Has(failed, L"匯出失敗") && Has(failed, L"PNG 匯出失敗：") && Has(failed, second) && Has(failed, part + L"\\116年行事曆_1.png"),
          "failure message gives the reason and the partial result");
    Check(Enabled(w, ID_EXP_PNG) && Has(CtlText(w, ID_STATUS), L"PNG 匯出失敗"), "idle again after failure");
}

// 匯出中關閉程式、完成訊息開啟中關閉程式
static void TestCloseWhileExporting(const wstring& root) {
    for (int round = 0; round < 2; round++) {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (!w) { Check(false, "main window for close check"); return; }
        for (int i = 0; !IsWindowVisible(w) && i < 50; i++) Sleep(100);
        const wstring dir = root + (round ? L"\\close_box" : L"\\close_busy");
        PickExportFolder(p, w, ID_EXP_PDF, dir);
        if (round == 0) {
            const bool busy = WaitBusy(w);
            Close(w);
            bool box = false;
            while (!Exited(p, 50)) {
                if (FindDialog(p.pid, L"匯出完成", 0) || FindDialog(p.pid, L"匯出失敗", 0)) { box = true; break; }
            }
            Check(busy && !box && Exited(p, 90000) && Exists(dir + L"\\116年行事曆.pdf"), "closing during export finishes the file and shows no message");
        } else {
            const bool shown = FindDialog(p.pid, L"匯出完成", 180000) != nullptr;
            Close(w);
            Check(shown && Exited(p, 30000), "closing while the completion message is open exits");
        }
    }
}

// 800x560 的彩色測試底圖
static bool MakeImage(const wstring& path) {
    Gdiplus::Bitmap bmp(800, 560, PixelFormat24bppRGB);
    {
        Gdiplus::Graphics g(&bmp);
        Gdiplus::SolidBrush sky(Gdiplus::Color(255, 30, 120, 220)), sun(Gdiplus::Color(255, 250, 170, 0)), hill(Gdiplus::Color(255, 0, 130, 70));
        g.FillRectangle(&sky, 0, 0, 800, 560);
        g.FillEllipse(&sun, 500, 60, 220, 220);
        g.FillEllipse(&hill, -150, 330, 1100, 520);
    }
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(n, size, info);
    for (UINT i = 0; i < n; i++)
        if (!wcscmp(info[i].MimeType, L"image/png")) return bmp.Save(path.c_str(), &info[i].Clsid) == Gdiplus::Ok;
    return false;
}

static wstring CtlText(HWND w, int id) {
    wchar_t t[512] = L"";
    SendMessageW(GetDlgItem(w, id), WM_GETTEXT, 512, reinterpret_cast<LPARAM>(t));
    return t;
}

static void Tab(HWND w, int index) { SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, static_cast<WPARAM>(index), 0); }

// 目前頁籤下，ids 中的控制項是否全部可見（visible 為 false 時為全部隱藏）
static bool Shown(HWND w, std::initializer_list<int> ids, bool visible) {
    for (int id : ids)
        if ((IsWindowVisible(GetDlgItem(w, id)) != 0) != visible) { printf("  control %d\n", id); return false; }
    return true;
}

static std::vector<wstring> Files(const wstring& dir) {
    std::vector<wstring> names;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName); } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    return names;
}

// PNG 簽章與 A4 橫向 200 dpi 尺寸（寬 2339，高約 1654）
static bool IsA4Png(const std::string& s) {
    if (s.size() < 24 || s.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) != 0) return false;
    const auto be = [&s](size_t at) {
        unsigned v = 0;
        for (size_t i = at; i < at + 4; i++) v = v << 8 | static_cast<unsigned char>(s[i]);
        return v;
    };
    printf("  png %u x %u, %zu bytes\n", be(16), be(20), s.size());
    return be(16) >= 2337 && be(16) <= 2341 && be(20) >= 1650 && be(20) <= 1658;
}

static void Close(HWND w) { PostMessageW(w, WM_CLOSE, 0, 0); }

static std::vector<wstring> Rows(HWND w) {
    const HWND list = GetDlgItem(w, ID_WM_LIST);
    std::vector<wstring> rows;
    const LRESULT n = SendMessageW(list, LB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < n; i++) {
        wchar_t t[512] = L"";
        SendMessageW(list, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(t));
        rows.push_back(t);
    }
    return rows;
}

static void Pick(HWND w, int index) {
    SendMessageW(GetDlgItem(w, ID_WM_LIST), LB_SETCURSEL, static_cast<WPARAM>(index), 0);
    SendMessageW(w, WM_COMMAND, MAKEWPARAM(ID_WM_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, ID_WM_LIST)));
}

static bool Enabled(HWND w, int id) { return IsWindowEnabled(GetDlgItem(w, id)) != 0; }
// 上移、下移、移除、全部移除的啟用狀態
static bool Buttons(HWND w, bool up, bool down, bool remove, bool clear) {
    return Enabled(w, ID_WM_UP) == up && Enabled(w, ID_WM_DOWN) == down && Enabled(w, ID_WM_REMOVE) == remove && Enabled(w, ID_WM_CLEAR) == clear;
}

static void Command(HWND w, int id) { SendMessageW(w, WM_COMMAND, id, 0); }
static bool XmlOrder(const wstring& xml, std::initializer_list<const char*> names);

// 目前顯示的是否為縮圖檢視
static bool IsGrid(HWND w) {
    wchar_t name[64] = L"";
    GetClassNameW(GetDlgItem(w, ID_WM_LIST), name, 64);
    return !wcscmp(name, L"OfficeCalendar_Grid");
}
static RECT ItemRect(HWND w, int index) {
    RECT r = {};
    SendMessageW(GetDlgItem(w, ID_WM_LIST), LB_GETITEMRECT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&r));
    return r;
}
// 第 row 個項目沿排列方向（清單由上而下、縮圖由左而右）percent% 處的座標；outside 時移到控制項左側之外
static LPARAM ListPoint(HWND w, int row, int percent, bool outside = false) {
    const RECT r = ItemRect(w, row);
    int x = IsGrid(w) ? r.left + (r.right - r.left) * percent / 100 : 40;
    const int y = IsGrid(w) ? (r.top + r.bottom) / 2 : r.top + (r.bottom - r.top) * percent / 100;
    if (outside) x = -60;
    return MAKELPARAM(x, y);
}
// 拖曳中系統會另外送出實體游標位置的 WM_MOUSEMOVE（游標停在視窗上即可能發生），蓋掉送入的座標；
// 因此實體游標須與送入的座標一致
static void CursorTo(HWND w, LPARAM at) {
    POINT p = { static_cast<short>(LOWORD(at)), static_cast<short>(HIWORD(at)) };
    ClientToScreen(GetDlgItem(w, ID_WM_LIST), &p);
    SetCursorPos(p.x, p.y);
}
static void Mouse(HWND w, UINT message, LPARAM at) {
    CursorTo(w, at);
    SendMessageW(GetDlgItem(w, ID_WM_LIST), message, message == WM_LBUTTONUP ? 0 : MK_LBUTTON, at);
}
// 停在 at 不動 ms 毫秒（使用者移動滑鼠也拉回）
static void Hold(HWND w, LPARAM at, DWORD ms) {
    for (const ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(20)) CursorTo(w, at);
}
// 按住第 row 列拖到 to 後放開
static void DragRow(HWND w, int row, LPARAM to) {
    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, row, 50));
    Mouse(w, WM_MOUSEMOVE, to);
    Mouse(w, WM_LBUTTONUP, to);
}
static int ListSel(HWND w) { return static_cast<int>(SendMessageW(GetDlgItem(w, ID_WM_LIST), LB_GETCURSEL, 0, 0)); }

// 縮圖檢視的方向鍵與 Home／End
static void TestKeys(HWND w, const wstring& xml) {
    const auto key = [w](WPARAM k) { SendMessageW(GetDlgItem(w, ID_WM_LIST), WM_KEYDOWN, k, 0); return ListSel(w); };
    Pick(w, 0);
    const bool moved = key(VK_RIGHT) == 1 && key(VK_END) == 2 && Buttons(w, true, false, true, true) && key(VK_RIGHT) == 2
                       && key(VK_LEFT) == 1 && key(VK_HOME) == 0 && Buttons(w, false, true, true, true);
    Check(moved && XmlOrder(xml, { "m1.png", "m2.png", "m10.png" }), "thumbnail view keyboard navigation");
}

// 三張（m1、m2、m10）的滑鼠拖曳排序與各種取消；結束時順序與開始相同
static void TestDrag(const Proc& p, HWND w, const wstring& build, const wstring& root, const wstring& xml) {
    const std::initializer_list<const char*> start = { "m1.png", "m2.png", "m10.png" };
    DragRow(w, 0, ListPoint(w, 2, 80));
    Check(XmlOrder(xml, { "m2.png", "m10.png", "m1.png" }) && ListSel(w) == 2
          && Rows(w) == std::vector<wstring>{ L"1、4、7、10 月　m2.png", L"2、5、8、11 月　m10.png", L"3、6、9、12 月　m1.png" }, "drag first row to the end: months follow, stays selected");
    DragRow(w, 2, ListPoint(w, 0, 20));
    Check(XmlOrder(xml, start) && ListSel(w) == 0, "drag last row to the top");

    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, 1, 50));
    const LPARAM nudged = ListPoint(w, 1, 50) + 2;   // 右移 2 像素
    Mouse(w, WM_MOUSEMOVE, nudged);
    Mouse(w, WM_LBUTTONUP, nudged);
    Check(XmlOrder(xml, start) && ListSel(w) == 1 && Buttons(w, true, true, true, true), "movement below the drag threshold only selects");

    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, 0, 50));
    Mouse(w, WM_MOUSEMOVE, ListPoint(w, 2, 80));
    Check(Shot(w, build + (IsGrid(w) ? L"\\shot_wm_grid_drag.png" : L"\\shot_wm_drag.png")), "PrintWindow during drag (insertion line)");
    PostMessageW(GetDlgItem(w, ID_WM_LIST), WM_KEYDOWN, VK_ESCAPE, 0x00010001);   // 經訊息迴圈的 IsDialogMessage
    Sleep(300);
    Mouse(w, WM_LBUTTONUP, ListPoint(w, 2, 80));
    Check(XmlOrder(xml, start), "Esc cancels the drag");

    DragRow(w, 0, ListPoint(w, 2, 80, true));
    Check(XmlOrder(xml, start), "drop outside the list cancels");

    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, 0, 50));
    Mouse(w, WM_MOUSEMOVE, ListPoint(w, 2, 80));
    SendMessageW(GetDlgItem(w, ID_WM_LIST), WM_CANCELMODE, 0, 0);
    Mouse(w, WM_LBUTTONUP, ListPoint(w, 2, 80));
    Check(XmlOrder(xml, start), "losing capture cancels the drag");

    // 匯出進行中不可拖曳
    const wstring busy = root + (IsGrid(w) ? L"\\busy_grid" : L"\\busy");
    PickExportFolder(p, w, ID_EXP_PDF, busy);
    const bool running = WaitBusy(w) && !Enabled(w, ID_WM_IMPORT);
    DragRow(w, 0, ListPoint(w, 2, 80));
    Check(running && !Enabled(w, ID_WM_IMPORT) && XmlOrder(xml, start), "no drag while exporting");
    Check(!Result(p, L"匯出完成").empty(), "completion message after the drag attempt");
}

// 12 張時拖過清單下緣會自動捲動，放下後排到最後；再拖回原位
static void TestDragScroll(HWND w, const wstring& xml) {
    const HWND list = GetDlgItem(w, ID_WM_LIST);
    RECT before;
    GetWindowRect(w, &before);
    SetWindowPos(w, nullptr, 0, 0, 800, 600, SWP_NOMOVE | SWP_NOZORDER);
    SendMessageW(list, LB_SETTOPINDEX, 0, 0);
    RECT client;
    GetClientRect(list, &client);
    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, 0, 50));
    Mouse(w, WM_MOUSEMOVE, MAKELPARAM(40, client.bottom + 30));
    Hold(w, MAKELPARAM(40, client.bottom + 30), 2500);
    const int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
    printf("  list top index after auto-scroll = %d\n", top);
    Check(top > 0, "dragging past the bottom scrolls the list");
    const LPARAM last = ListPoint(w, 11, 80);
    Mouse(w, WM_MOUSEMOVE, last);
    Hold(w, last, 1000);
    Mouse(w, WM_LBUTTONUP, ListPoint(w, 11, 80));
    Check(XmlOrder(xml, { "2.png", "3.png", "4.png", "5.png", "6.png", "7.png", "8.png", "9.png", "10.png", "11.png", "12.png", "1.png" }) && ListSel(w) == 11,
          "drag to the end of 12 images");
    Mouse(w, WM_LBUTTONDOWN, ListPoint(w, 11, 50));
    Mouse(w, WM_MOUSEMOVE, MAKELPARAM(40, -30));
    Hold(w, MAKELPARAM(40, -30), 2500);
    Check(SendMessageW(list, LB_GETTOPINDEX, 0, 0) == 0, "dragging past the top scrolls back");
    Mouse(w, WM_MOUSEMOVE, ListPoint(w, 0, 20));
    Mouse(w, WM_LBUTTONUP, ListPoint(w, 0, 20));
    Check(XmlOrder(xml, { "1.png", "2.png", "3.png", "4.png", "5.png", "6.png", "7.png", "8.png", "9.png", "10.png", "11.png", "12.png" }) && ListSel(w) == 0,
          "drag back to the top restores the order");
    SetWindowPos(w, nullptr, 0, 0, before.right - before.left, before.bottom - before.top, SWP_NOMOVE | SWP_NOZORDER);
}

// XML 中底圖的檔名依序為 names
static bool XmlOrder(const wstring& xml, std::initializer_list<const char*> names) {
    const std::string s = ReadAll(xml);
    std::vector<std::string> found;
    for (size_t p = s.find("<image name=\""); p != std::string::npos; p = s.find("<image name=\"", p + 1))
        found.push_back(s.substr(p + 13, s.find('"', p + 13) - p - 13));
    return found == std::vector<std::string>(names.begin(), names.end());
}

// HTML 中第 1、2、… 個月樣式依序嵌入 files 的內容
static std::string Base64(const std::string& data) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t n = data.size() - i;
        unsigned v = static_cast<unsigned char>(data[i]) << 16;
        if (n > 1) v |= static_cast<unsigned>(static_cast<unsigned char>(data[i + 1])) << 8;
        if (n > 2) v |= static_cast<unsigned char>(data[i + 2]);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += n > 1 ? table[(v >> 6) & 63] : '=';
        out += n > 2 ? table[v & 63] : '=';
    }
    return out;
}
// 匯出的 HTML（6 個月一頁）中第 m 個月用 files 的第 (m-1) % n 張
static bool HtmlOrder(const std::string& html, const std::vector<wstring>& files) {
    for (size_t m = 0; m < 12; m++) {
        const std::string selector = "article:nth-of-type(" + std::to_string(m / 6 + 1) + ") section:nth-of-type(" + std::to_string(m % 6 + 1)
                                     + ") .grid:not(.wk)::before";
        const size_t at = html.find(selector), data = at == std::string::npos ? at : html.find("base64,", at);
        const std::string expected = "base64," + Base64(ReadAll(files[m % files.size()])) + "\"";
        if (data == std::string::npos || html.compare(data, expected.size(), expected) != 0) return false;
    }
    return true;
}

static bool SaveBitmapPng(Gdiplus::Bitmap& bmp, const wstring& path) {
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(n, size, info);
    for (UINT i = 0; i < n; i++)
        if (!wcscmp(info[i].MimeType, L"image/png")) return bmp.Save(path.c_str(), &info[i].Clsid) == Gdiplus::Ok;
    return false;
}

// 12 個月各自的底圖顏色（不與行事曆本身的色彩相近）
static const BYTE kColor[12][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 }, { 255, 0, 255 }, { 0, 255, 255 },
                                    { 255, 128, 0 }, { 128, 0, 255 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 128, 255 }, { 0, 0, 128 } };

static bool MakeSolid(const wstring& path, const BYTE (&c)[3]) {
    Gdiplus::Bitmap bmp(64, 64, PixelFormat24bppRGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.Clear(Gdiplus::Color(255, c[0], c[1], c[2]));
    }
    return SaveBitmapPng(bmp, path);
}

// 隨機雜訊圖：幾乎無法壓縮
static bool MakeNoise(const wstring& path, int side, unsigned seed) {
    Gdiplus::Bitmap bmp(side, side, PixelFormat24bppRGB);
    Gdiplus::BitmapData data;
    Gdiplus::Rect all(0, 0, side, side);
    if (bmp.LockBits(&all, Gdiplus::ImageLockModeWrite, PixelFormat24bppRGB, &data) != Gdiplus::Ok) return false;
    for (int y = 0; y < side; y++) {
        BYTE* row = static_cast<BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int x = 0; x < side * 3; x++) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            row[x] = static_cast<BYTE>(seed >> 8);
        }
    }
    bmp.UnlockBits(&data);
    return SaveBitmapPng(bmp, path);
}

// 擷取預覽區，標出每個像素是哪一張底圖的顏色（不透明度 60% 疊在白底上）；-1 表示都不是
static bool Colours(HWND w, std::vector<int>& solidHit, int& width, int& height) {
    Sleep(500);
    RECT wr, view;
    GetWindowRect(w, &wr);
    GetWindowRect(GetDlgItem(w, ID_PV_VIEW), &view);
    const int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    width = view.right - view.left;
    height = view.bottom - view.top;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = ww;
    bi.bmiHeader.biHeight = -wh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bm = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = bm != nullptr;
    if (ok) {
        HGDIOBJ old = SelectObject(dc, bm);
        ok = PrintWindow(w, dc, 2 /* PW_RENDERFULLCONTENT */) != 0;
        GdiFlush();
        const DWORD* px = static_cast<const DWORD*>(bits);
        solidHit.assign(static_cast<size_t>(width) * height, -1);
        std::vector<int> hit(static_cast<size_t>(width) * height, -1);
        for (int y = 0; ok && y < height; y++)
            for (int x = 0; x < width; x++) {
                const int sx = view.left - wr.left + x, sy = view.top - wr.top + y;
                if (sx < 0 || sy < 0 || sx >= ww || sy >= wh) continue;
                const DWORD v = px[static_cast<size_t>(sy) * ww + sx];
                const int rgb[3] = { static_cast<int>(v >> 16 & 255), static_cast<int>(v >> 8 & 255), static_cast<int>(v & 255) };
                for (int i = 0; i < 12; i++) {
                    bool match = true;
                    for (int k = 0; k < 3; k++) match = match && abs(rgb[k] - (kColor[i][k] * 6 + 255 * 4) / 10) <= 14;
                    if (match) hit[static_cast<size_t>(y) * width + x] = i;
                }
            }
        // 只計 3x3 全為同色的像素，排除色塊邊緣反鋸齒產生的混色
        for (int y = 1; ok && y + 1 < height; y++)
            for (int x = 1; x + 1 < width; x++) {
                const int i = hit[static_cast<size_t>(y) * width + x];
                bool solid = i >= 0;
                for (int dy = -1; solid && dy <= 1; dy++)
                    for (int dx = -1; solid && dx <= 1; dx++) solid = hit[static_cast<size_t>(y + dy) * width + (x + dx)] == i;
                if (solid) solidHit[static_cast<size_t>(y) * width + x] = i;
            }
        SelectObject(dc, old);
        DeleteObject(bm);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return ok;
}

// 一頁 per 個月、第一個月為 first（0 起）：第 m 個月的格子只出現第 m % images 張圖的顏色
static bool MonthColours(HWND w, int per, int first, int images) {
    std::vector<int> hit;
    int width = 0, height = 0;
    if (!Colours(w, hit, width, height)) return false;
    const int cols = per == 1 ? 1 : per == 12 ? 4 : 3, rows = per == 12 ? 3 : per == 6 ? 2 : 1;
    // 全部色塊的外框依版面均分成各月的區域（各月格線等大等距，不會跨區）
    RECT box = { width, height, 0, 0 };
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            if (hit[static_cast<size_t>(y) * width + x] >= 0) {
                box.left = std::min<LONG>(box.left, x);
                box.top = std::min<LONG>(box.top, y);
                box.right = std::max<LONG>(box.right, x + 1);
                box.bottom = std::max<LONG>(box.bottom, y + 1);
            }
    if (box.right <= box.left) return false;
    std::vector<std::array<int, 12>> counts(static_cast<size_t>(per), std::array<int, 12>{});
    for (int y = box.top; y < box.bottom; y++)
        for (int x = box.left; x < box.right; x++) {
            const int i = hit[static_cast<size_t>(y) * width + x];
            if (i < 0) continue;
            const int col = (x - box.left) * cols / (box.right - box.left), row = (y - box.top) * rows / (box.bottom - box.top);
            counts[static_cast<size_t>(row * cols + col)][static_cast<size_t>(i)]++;
        }
    const int kEnough = 30;
    bool ok = true;
    for (int at = 0; at < per; at++)
        for (int i = 0; i < 12; i++) {
            const bool expected = i == (first + at) % images;
            if ((counts[static_cast<size_t>(at)][static_cast<size_t>(i)] >= kEnough) != expected) {
                printf("  month %d, image %d: %d pixels, expected %s\n", first + at + 1, i + 1, counts[static_cast<size_t>(at)][static_cast<size_t>(i)], expected ? "some" : "none");
                ok = false;
            }
        }
    return ok;
}

// 目前版面逐頁檢查後回到第一頁
static void CheckLayout(HWND w, const wstring& build, int mode, int images) {
    const int per = mode == 0 ? 1 : mode == 1 ? 3 : mode == 2 ? 6 : 12;
    const wchar_t* const marker[4] = { L"2027 1 月", L"第 1 季", L"上半年", L"全年" };
    Select(w, ID_PV_MODE, mode);
    Check(WaitView(w, marker[mode], 180000), "layout ready for colour check");
    bool ok = true;
    for (int first = 0; first < 12; first += per) {
        ok = MonthColours(w, per, first, images) && ok;
        if (first == 0) Shot(w, build + L"\\shot_months" + std::to_wstring(per) + L"_" + std::to_wstring(images) + L".png");
        if (first + per < 12) Command(w, ID_PV_NEXT);
    }
    for (int first = per; first < 12; first += per) Command(w, ID_PV_PREV);
    printf("  layout %d with %d images\n", per, images);
    Check(ok, "each month shows its own image colour");
}

static bool Inside(HWND w, int id);
static void ShotPages(HWND w, const wstring& build, const wstring& suffix);
struct Arrangement { int cols = 0, tile = 0, tall = 0; bool inside = true, centred = false; };
// 縮圖檢視目前的排列
static Arrangement Tiles(HWND w) {
    Sleep(400);
    Arrangement out;
    RECT client = {};
    GetClientRect(GetDlgItem(w, ID_WM_LIST), &client);
    const int n = static_cast<int>(Rows(w).size());
    int left = 1 << 30, right = 0;
    for (int i = 0; i < n; i++) {
        const RECT r = ItemRect(w, i);
        if (r.top == ItemRect(w, 0).top) out.cols++;
        if (!i) { out.tile = r.right - r.left; out.tall = r.bottom - r.top; }
        out.inside = out.inside && r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom;
        left = std::min<int>(left, r.left);
        right = std::max<int>(right, r.right);
    }
    const int gap = left - (client.right - right);
    out.centred = gap <= 30 && gap >= -30;   // 容許捲軸寬度
    printf("  tiles: %d images, %d columns, %d x %d in %ld x %ld\n", n, out.cols, out.tile, out.tall, client.right, client.bottom);
    return out;
}

static void Resize(HWND w, int width, int height) {
    ShowWindow(w, SW_RESTORE);
    SetWindowPos(w, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER);
}

// 底圖區的控制項在視窗內且下拉選單不蓋住說明文字與按鈕
static bool AreaClean(HWND w) {
    RECT view, name, clear, list;
    GetWindowRect(GetDlgItem(w, ID_WM_VIEW), &view);
    GetWindowRect(GetDlgItem(w, ID_WM_NAME), &name);
    GetWindowRect(GetDlgItem(w, ID_WM_CLEAR), &clear);
    GetWindowRect(GetDlgItem(w, ID_WM_LIST), &list);
    RECT overlap;
    bool ok = !IntersectRect(&overlap, &view, &name) && !IntersectRect(&overlap, &view, &clear) && !IntersectRect(&overlap, &clear, &list);
    for (int id : { ID_WM_VIEW, ID_WM_NAME, ID_WM_CLEAR, ID_WM_FIT, ID_WM_LIST, ID_DATAPATH }) ok = ok && Inside(w, id);
    return ok;
}

// 縮圖隨視窗大小縮放並重新排列；1、4、12 張各取最小與最大化畫面
static void TestReflow(const Proc& p, HWND w, const wstring& build, const wstring& dir) {
    RECT before;
    GetWindowRect(w, &before);
    Tab(w, kTabImport);
    for (const int n : { 1, 4, 12 }) {
        Command(w, ID_WM_CLEAR);
        std::wstring files;
        for (int i = 0; i < n; i++) files += L"\"" + dir + L"\\" + std::to_wstring(i + 1) + L".png\" ";
        OpenFile(p, w, ID_WM_IMPORT, files);
        for (int i = 0; i < 100 && static_cast<int>(Rows(w).size()) != n; i++) Sleep(200);
        Resize(w, 400, 400);   // 受最小尺寸限制
        const Arrangement atMin = Tiles(w);
        const bool cleanMin = AreaClean(w);
        Shot(w, build + L"\\shot_tiles" + std::to_wstring(n) + L"_min.png");
        ShowWindow(w, SW_MAXIMIZE);
        const Arrangement atMax = Tiles(w);
        Shot(w, build + L"\\shot_tiles" + std::to_wstring(n) + L"_max.png");
        Check(atMax.tile > atMin.tile && atMax.tall > atMin.tall, "tiles grow when the window is maximized");
        Check(atMax.inside && atMax.centred && atMin.centred, "maximized: every tile visible in a centred grid");
        Check(cleanMin && AreaClean(w), "watermark area has no overlap or clipping");
        if (n == 4) ShotPages(w, build, L"_max");   // 其他頁籤的最大化畫面
        if (n == 12) {
            Check(atMin.cols == 6 && !atMin.inside && atMax.cols >= 4 && atMax.tall >= 2 * atMin.tall, "12 images: columns reflow and scroll at minimum size");
            Resize(w, 700, 1000);
            const Arrangement narrow = Tiles(w);
            Check(narrow.cols != atMax.cols && narrow.inside, "column count follows the window shape");
            // 重新排列後的鍵盤與拖曳
            Pick(w, 0);
            SendMessageW(GetDlgItem(w, ID_WM_LIST), WM_KEYDOWN, VK_DOWN, 0);
            Check(ListSel(w) == narrow.cols, "down arrow follows the new column count");
            SendMessageW(GetDlgItem(w, ID_WM_LIST), WM_KEYDOWN, VK_UP, 0);
            Check(ListSel(w) == 0, "up arrow returns");
            DragRow(w, 0, ListPoint(w, 11, 80));
            Check(Rows(w).size() == 12 && Rows(w)[11] == L"12 月　1.png" && ListSel(w) == 11, "drag works after reflow");
            DragRow(w, 11, ListPoint(w, 0, 20));
            Check(Rows(w)[0] == L"1 月　1.png", "drag back after reflow");
            Pick(w, 11);
            Resize(w, 400, 400);
            const RECT last = ItemRect(w, 11);
            RECT client = {};
            GetClientRect(GetDlgItem(w, ID_WM_LIST), &client);
            Check(last.top >= 0 && last.bottom <= client.bottom, "selection stays visible after shrinking");
        }
    }
    Command(w, ID_WM_CLEAR);
    Resize(w, before.right - before.left, before.bottom - before.top);
}

// 張數限制與月份標示（只送訊息，不依賴滑鼠）
static void TestCounts(const Proc& p, HWND w, const wstring& build, const wstring& dir) {
    Tab(w, kTabImport);
    Command(w, ID_WM_CLEAR);
    const auto import = [&](int from, int n) {
        std::wstring files;
        for (int i = from; i < from + n; i++) files += L"\"" + dir + L"\\" + std::to_wstring(i) + L".png\" ";
        const size_t want = Rows(w).size() + static_cast<size_t>(n);
        OpenFile(p, w, ID_WM_IMPORT, files);
        for (int i = 0; i < 25 && Rows(w).size() != want; i++) Sleep(200);
    };
    const auto rejected = [&](int n, const wchar_t* counts) {
        const std::vector<wstring> before = Rows(w);
        std::wstring files;
        for (int i = 1; i <= n; i++) files += L"\"" + dir + L"\\" + std::to_wstring(i) + L".png\" ";
        OpenFile(p, w, ID_WM_IMPORT, files);
        Sleep(1000);
        HWND box = FindTop(p.pid, L"#32770", 10000);
        const bool told = box && AllText(box).find(counts) != wstring::npos && AllText(box).find(L"1、2、3、4、6 或 12") != wstring::npos;
        if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
        Sleep(500);
        return told && Rows(w) == before;
    };
    Check(rejected(5, L"目前 0 張，本次選取 5 張，合計 5 張"), "5 images rejected, nothing imported");
    import(1, 2);
    Check(Rows(w) == std::vector<wstring>{ L"奇數月　1.png", L"偶數月　2.png" }, "2 images: odd and even months");
    Check(rejected(3, L"目前 2 張，本次選取 3 張，合計 5 張"), "2 + 3 rejected");
    import(3, 2);
    Check(Rows(w) == std::vector<wstring>{ L"1、5、9 月　1.png", L"2、6、10 月　2.png", L"3、7、11 月　3.png", L"4、8、12 月　4.png" }
          && CtlText(w, ID_WM_NAME) == L"4 張，依序重覆填滿 12 個月", "2 + 2 accepted: 4 images");
    Check(rejected(1, L"目前 4 張，本次選取 1 張，合計 5 張"), "4 + 1 rejected");
    import(5, 2);
    Check(Rows(w).size() == 6 && Rows(w)[0] == L"1、7 月　1.png" && Rows(w)[5] == L"6、12 月　6.png", "6 images: two months each");
    Pick(w, 5);
    Command(w, ID_WM_REMOVE);
    Check(Rows(w).size() == 5 && Rows(w)[0] == L"1、6、11 月　1.png" && Rows(w)[1] == L"2、7、12 月　2.png" && Rows(w)[4] == L"5、10 月　5.png"
          && CtlText(w, ID_WM_NAME) == L"注意：目前 5 張，請調整為 1、2、3、4、6、12 張", "removing to 5 is allowed with a warning");
    Check(Shot(w, build + L"\\shot_counts5.png"), "PrintWindow warning for 5 images");
    import(6, 1);
    Check(Rows(w).size() == 6 && CtlText(w, ID_WM_NAME) == L"6 張，依序重覆填滿 12 個月", "adding one to 5 is accepted");
    Command(w, ID_WM_CLEAR);
    import(1, 3);
    RECT before;
    GetWindowRect(w, &before);
    Resize(w, 400, 400);
    Shot(w, build + L"\\shot_counts3_min.png");
    Command(w, ID_WM_CLEAR);
    Resize(w, before.right - before.left, before.bottom - before.top);
}

// 12 張純色圖檔：匯入後在四種版面逐月檢查；只匯入 3 張時依序重覆填滿 12 個月
static void TestMonthColours(const wstring& root, const wstring& build, const wstring& csv) {
    const wstring dir = root + L"\\colour";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring all, three;
    for (int i = 0; i < 12; i++) {
        const wstring file = dir + L"\\" + std::to_wstring(i + 1) + L".png";
        Check(MakeSolid(file, kColor[i]), "solid image created");
        all += L"\"" + file + L"\" ";
        if (i < 3) three += L"\"" + file + L"\" ";
    }
    Proc p = Launch(L"");
    HWND w = FindTop(p.pid, kClass, 15000);
    if (!w) { Check(false, "main window for colour check"); return; }
    for (int i = 0; !IsWindowVisible(w) && i < 50; i++) Sleep(100);
    WaitView(w, L"行事曆預覽 2027", 90000);
    Command(w, ID_WM_CLEAR);
    Select(w, ID_WM_OPACITY, 11);   // 60%
    Select(w, ID_WM_FIT, 1);
    TestReflow(p, w, build, dir);
    TestCounts(p, w, build, dir);
    const int count[2] = { 3, 12 };
    for (int round = 0; round < 2; round++) {
        Command(w, ID_WM_CLEAR);
        Tab(w, kTabImport);
        OpenFile(p, w, ID_WM_IMPORT, round == 0 ? three : all);
        for (int i = 0; i < 100 && static_cast<int>(Rows(w).size()) != count[round]; i++) Sleep(200);
        Check(static_cast<int>(Rows(w).size()) == count[round] && CtlText(w, ID_WM_NAME) == (round == 0 ? L"3 張，依序重覆填滿 12 個月" : L"12 張，依序重覆填滿 12 個月"),
              "solid images imported");
        if (round == 1) {
            const std::vector<wstring> rows = Rows(w);
            Check(rows.size() == 12 && rows[1] == L"2 月　2.png" && rows[9] == L"10 月　10.png" && rows[11] == L"12 月　12.png", "12 images in natural order");
            Pick(w, 0);
            Shot(w, build + L"\\shot_import_12.png");
            RECT before;
            GetWindowRect(w, &before);
            SetWindowPos(w, nullptr, 0, 0, 800, 600, SWP_NOMOVE | SWP_NOZORDER);
            Shot(w, build + L"\\shot_import_12_800x600.png");
            SetWindowPos(w, nullptr, 0, 0, 1060, 900, SWP_NOMOVE | SWP_NOZORDER);
            Shot(w, build + L"\\shot_import_12_large.png");
            SetWindowPos(w, nullptr, 0, 0, before.right - before.left, before.bottom - before.top, SWP_NOMOVE | SWP_NOZORDER);
            // 十三張（已有十二張再加一張）拒絕且清單不變
            OpenFile(p, w, ID_WM_IMPORT, dir + L"\\1.png");
            Sleep(1000);
            HWND box = FindTop(p.pid, L"#32770", 10000);
            Check(box && AllText(box).find(L"目前 12 張，本次選取 1 張，合計 13 張") != wstring::npos, "13th image rejected with counts");
            if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
            Sleep(500);
            Check(Rows(w).size() == 12, "rejected import keeps 12");
            TestDragScroll(w, dir + L"\\..\\測試 程式\\日曆測試.xml");
            Select(w, ID_WM_VIEW, 1);
            Check(!IsGrid(w) && Rows(w).size() == 12, "list view of 12 images");
            TestDragScroll(w, dir + L"\\..\\測試 程式\\日曆測試.xml");
            Select(w, ID_WM_VIEW, 0);
        }
        Tab(w, kTabPreview);
        for (int mode = 0; mode < 4; mode++) CheckLayout(w, build, mode, count[round]);
    }
    Command(w, ID_WM_CLEAR);
    Check(Rows(w).empty() && CtlText(w, ID_WM_NAME) == L"未設定底圖" && XmlOrder(dir + L"\\..\\測試 程式\\日曆測試.xml", {}), "clear all");
    Select(w, ID_PV_MODE, 2);
    WaitView(w, L"上半年", 90000);
    Close(w);
    Check(Exited(p, 90000), "colour run exits");

    // 命令列：兩張依序套用；13 張拒絕
    const wstring two = root + L"\\cli_two", many = root + L"\\cli_13";
    Proc ok = Launch(L"--export \"" + csv + L"\" \"" + two + L"\" --watermark \"" + dir + L"\\2.png\" --watermark \"" + dir + L"\\1.png\"");
    DWORD code = 99;
    Check(Exited(ok, 180000) && GetExitCodeProcess(ok.h, &code) && code == 0, "command line with two watermarks exits 0");
    Check(HtmlOrder(ReadAll(two + L"\\116年行事曆.html"), { dir + L"\\2.png", dir + L"\\1.png" }), "command line keeps argument order");
    std::wstring args = L"--export \"" + csv + L"\" \"" + many + L"\"";
    for (int i = 0; i < 13; i++) args += L" --watermark \"" + dir + L"\\1.png\"";
    Proc bad = Launch(args);
    code = 99;
    Check(Exited(bad, 60000) && GetExitCodeProcess(bad.h, &code) && code == 2 && !Exists(many), "command line with 13 watermarks exits 2");
    args = L"--export \"" + csv + L"\" \"" + many + L"\"";
    for (int i = 0; i < 5; i++) args += L" --watermark \"" + dir + L"\\1.png\"";
    Proc five = Launch(args);
    code = 99;
    Check(Exited(five, 60000) && GetExitCodeProcess(five.h, &code) && code == 2 && !Exists(many), "command line with 5 watermarks exits 2");
}

// 接近合計上限的 12 張大型雜訊圖：匯出必須成功且 PDF 含圖片
static void TestStress(const wstring& root, const wstring& csv) {
    const wstring dir = root + L"\\noise", out = root + L"\\noise_out";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring args = L"--export \"" + csv + L"\" \"" + out + L"\"";
    unsigned long long total = 0;
    for (int i = 0; i < 12; i++) {
        const wstring file = dir + L"\\" + std::to_wstring(i + 1) + L".png";
        MakeNoise(file, 1320, 0x9E3779B9u + i * 7919u);
        total += ReadAll(file).size();
        args += L" --watermark \"" + file + L"\"";
    }
    printf("  noise images total %llu bytes (limit %u)\n", total, 60u * 1024 * 1024);
    Check(total > 58u * 1024 * 1024 && total <= 60u * 1024 * 1024, "noise images near the total limit");
    const ULONGLONG t0 = GetTickCount64();
    Proc p = Launch(args);
    DWORD code = 99;
    Check(Exited(p, 300000) && GetExitCodeProcess(p.h, &code) && code == 0, "large export exits 0");
    printf("  large export took %llu ms\n", GetTickCount64() - t0);
    const std::string pdf = ReadAll(out + L"\\116年行事曆.pdf");
    size_t images = 0;
    for (size_t at = pdf.find("/Subtype /Image"); at != std::string::npos; at = pdf.find("/Subtype /Image", at + 1)) images++;
    printf("  pdf %zu bytes, %zu image objects\n", pdf.size(), images);
    Check(pdf.compare(0, 5, "%PDF-") == 0 && images >= 12 && pdf.size() > 10u * 1024 * 1024, "large PDF contains the images");
    Check(IsA4Png(ReadAll(out + L"\\116年行事曆_1.png")) && IsA4Png(ReadAll(out + L"\\116年行事曆_2.png")), "large PNG pages written");
}

// 擷取視窗中由 at（螢幕座標）往下的一排像素
static std::vector<COLORREF> Sample(HWND w, POINT at) {
    Sleep(400);
    RECT r;
    GetWindowRect(w, &r);
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, r.right - r.left, r.bottom - r.top);
    HGDIOBJ old = SelectObject(dc, bm);
    std::vector<COLORREF> pixels;
    if (PrintWindow(w, dc, 2 /* PW_RENDERFULLCONTENT */))
        for (int i = 0; i < 10; i++) pixels.push_back(GetPixel(dc, at.x - r.left, at.y - r.top + i));
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return pixels;
}

static bool AllDiffer(const std::vector<COLORREF> (&s)[4]) {
    for (int i = 0; i < 4; i++)
        for (int j = i + 1; j < 4; j++)
            if (s[i].empty() || s[i] == s[j]) { printf("  states %d and %d look the same\n", i, j); return false; }
    return true;
}

static void Hover(int x, int y) {
    SetCursorPos(x - 1, y);
    Sleep(100);
    SetCursorPos(x, y);
}

// 按鈕、下拉選單與頁籤的一般／懸停／按下／停用外觀；結束後還原游標與頁籤
static void TestStates(const Proc& p, HWND w, const wstring& build) {
    POINT cursor = {};
    GetCursorPos(&cursor);
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(w);
    const int dpi = static_cast<int>(GetDpiForWindow(w));
    const auto s = [dpi](int v) { return MulDiv(v, dpi, 96); };
    RECT wr;
    GetWindowRect(w, &wr);
    const auto away = [&wr]() { Hover(wr.right - 40, wr.bottom - 60); };

    for (int kind = 0; kind < 3; kind++) {
        const char* const what[3] = { "button: four states look different", "combo: four states look different", "tab: four states look different" };
        const wchar_t* const file[3] = { L"button", L"combo", L"tab" };
        const HWND c = GetDlgItem(w, kind == 0 ? ID_IMPORT : kind == 1 ? ID_YEAR : ID_TAB);
        RECT r;
        GetWindowRect(c, &r);
        const POINT at = { r.left + (kind == 2 ? s(120) * kTabExport + s(16) : s(12)), r.top + (kind == 2 ? s(4) : 0) };
        const POINT mouse = { at.x, at.y + s(12) };
        POINT client = mouse;
        ScreenToClient(c, &client);
        const wstring name = build + L"\\shot_state_" + file[kind];
        std::vector<COLORREF> px[4];
        away();
        px[0] = Sample(w, at);
        // 使用者同時移動滑鼠時取不到懸停外觀，重試到外觀改變（最多約 15 秒）
        for (int i = 0; i < 30; i++) {
            Hover(mouse.x, mouse.y);
            px[1] = Sample(w, at);
            if (px[1] != px[0]) break;
            away();
        }
        Shot(w, name + L"_hover.png");
        if (kind == 0) SendMessageW(c, BM_SETSTATE, TRUE, 0);
        else if (kind == 1) SendMessageW(c, CB_SHOWDROPDOWN, TRUE, 0);
        else PostMessageW(c, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(client.x, client.y));
        px[2] = Sample(w, at);
        Shot(w, name + L"_pressed.png");
        if (kind == 0) SendMessageW(c, BM_SETSTATE, FALSE, 0);
        else if (kind == 1) {
            HWND list = FindTop(p.pid, L"ComboLBox", 5000);
            Check(list && Shot(list, build + L"\\shot_dropdown.png"), "PrintWindow dropdown list");
            SendMessageW(c, CB_SHOWDROPDOWN, FALSE, 0);
        } else {
            PostMessageW(c, WM_LBUTTONUP, 0, MAKELPARAM(client.x, client.y));
            Sleep(200);
            Tab(w, kTabImport);
        }
        away();
        EnableWindow(c, FALSE);
        px[3] = Sample(w, at);
        Shot(w, name + L"_disabled.png");
        EnableWindow(c, TRUE);
        Check(AllDiffer(px), what[kind]);
    }
    SetWindowPos(w, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetCursorPos(cursor.x, cursor.y);
}

static void ShotPages(HWND w, const wstring& build, const wstring& suffix) {
    const wchar_t* const name[5] = { L"import", L"preview", L"export", L"notes", L"about" };
    for (int i = 0; i < 5; i++) {
        Tab(w, i);
        Check(Shot(w, build + L"\\shot_" + name[i] + suffix + L".png"), "PrintWindow page at another size");
    }
    Tab(w, kTabImport);
}

// 版權頁右下角（用戶區右緣往內 28–118、上緣往下 460–572，96 DPI）有標誌的藍色
static bool LogoDrawn(HWND w) {
    Sleep(500);
    RECT wr, client;
    GetWindowRect(w, &wr);
    GetClientRect(w, &client);
    POINT origin = { 0, 0 };
    ClientToScreen(w, &origin);
    const int dpi = static_cast<int>(GetDpiForWindow(w));
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, wr.right - wr.left, wr.bottom - wr.top);
    HGDIOBJ old = SelectObject(dc, bm);
    int blue = 0;
    if (PrintWindow(w, dc, 2 /* PW_RENDERFULLCONTENT */))
        for (int y = MulDiv(490, dpi, 96); y < MulDiv(574, dpi, 96); y++)
            for (int x = client.right - MulDiv(118, dpi, 96); x < client.right - MulDiv(28, dpi, 96); x++) {
                const COLORREF c = GetPixel(dc, origin.x - wr.left + x, origin.y - wr.top + y);
                if (GetBValue(c) > 180 && GetRValue(c) < 100) blue++;
            }
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    printf("  logo blue pixels = %d\n", blue);
    return blue > 100;
}

// 控制項完整位於視窗用戶區內
static bool Inside(HWND w, int id) {
    RECT client, r;
    GetClientRect(w, &client);
    GetWindowRect(GetDlgItem(w, id), &r);
    MapWindowPoints(HWND_DESKTOP, w, reinterpret_cast<POINT*>(&r), 2);
    return r.left >= 0 && r.top >= 0 && r.right <= client.right && r.bottom <= client.bottom;
}

// 頁籤上每一行內文都在視窗內，且以介面字型量得的寬度不超過控制項
static bool TextFits(HWND w, int tab, int first, int last) {
    Tab(w, tab);
    const int dpi = static_cast<int>(GetDpiForWindow(w));
    RECT probe = {};
    GetWindowRect(GetDlgItem(w, ID_NOTE_FIRST), &probe);
    const int scale = probe.bottom - probe.top;   // 行高 24（96 DPI）；模擬 DPI 時以控制項實際高度換算
    HDC dc = GetDC(nullptr);
    HFONT font = CreateFontW(-MulDiv(14, scale, 24), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    HGDIOBJ old = SelectObject(dc, font);
    bool ok = scale > 0 && dpi > 0;
    for (int id = first; id <= last; id++) {
        wstring text = CtlText(w, id);
        for (size_t at; (at = text.find(L'<')) != wstring::npos;) text.erase(at, text.find(L'>', at) - at + 1);   // 連結標記不顯示
        SIZE size = {};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        RECT r = {};
        GetWindowRect(GetDlgItem(w, id), &r);
        if (id == ID_ABOUT_WRAP) {   // 自動換行：比較換行後的高度
            RECT wrapped = { 0, 0, r.right - r.left, 0 };
            DrawTextW(dc, text.c_str(), -1, &wrapped, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
            size = { wrapped.right, wrapped.bottom };
        }
        const bool fits = !text.empty() && IsWindowVisible(GetDlgItem(w, id)) && Inside(w, id) && size.cx <= r.right - r.left
                          && size.cy <= r.bottom - r.top + 1;
        if (!fits) printf("  note %d: text %ld px, control %ld px\n", id, size.cx, r.right - r.left);
        ok = ok && fits;
    }
    SelectObject(dc, old);
    DeleteObject(font);
    ReleaseDC(nullptr, dc);
    Tab(w, kTabImport);
    return ok;
}

// 一行放不下時，第二行必須真的畫出來（控制項下半部有深色像素）
static bool WrapDrawn(HWND w) {
    Tab(w, kTabAbout);
    Sleep(300);
    const HWND c = GetDlgItem(w, ID_ABOUT_WRAP);
    RECT wr, r;
    GetWindowRect(w, &wr);
    GetWindowRect(c, &r);
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, wr.right - wr.left, wr.bottom - wr.top);
    HGDIOBJ old = SelectObject(dc, bm);
    // 寬視窗（96 DPI 下 860 以上）一行即可放下，第二行本來就是空的
    if (r.right - r.left >= MulDiv(860, static_cast<int>(GetDpiForWindow(w)), 96)) {
        SelectObject(dc, old);
        DeleteObject(bm);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        Tab(w, kTabImport);
        return true;
    }
    int ink = 0;
    if (PrintWindow(w, dc, 2 /* PW_RENDERFULLCONTENT */))
        for (int y = (r.top + r.bottom) / 2; y < r.bottom; y++)
            for (int x = r.left; x < r.right; x++) {
                const COLORREF p = GetPixel(dc, x - wr.left, y - wr.top);
                if (GetRValue(p) < 128 && GetGValue(p) < 128) ink++;
            }
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    Tab(w, kTabImport);
    if (!ink) printf("  wrapped line not drawn (control %ld px wide)\n", r.right - r.left);
    return ink > 0;
}

// 版權頁各行由上而下不重疊，且最後一行在狀態列之上
static bool AboutStacked(HWND w) {
    Tab(w, kTabAbout);
    bool ok = true;
    RECT prev = {}, r = {}, status = {};
    for (int id : { 187, 188, 189, 190, 191, 192, 193, 194, 195, ID_AUTHOR, ID_LICENSE, ID_LINK_SITE, ID_LINK_PROJECT }) {
        GetWindowRect(GetDlgItem(w, id), &r);
        if (r.top < prev.bottom) { printf("  about %d overlaps the line above by %ld px\n", id, prev.bottom - r.top); ok = false; }
        prev = r;
    }
    GetWindowRect(GetDlgItem(w, ID_STATUS), &status);
    ok = ok && prev.bottom <= status.top;
    Tab(w, kTabImport);
    return ok;
}

static bool NotesFit(HWND w) { return TextFits(w, kTabNotes, ID_NOTE_FIRST, ID_NOTE_LAST); }
static bool AboutFits(HWND w) {
    return TextFits(w, kTabAbout, ID_ABOUT_FIRST, ID_ABOUT_LAST) && TextFits(w, kTabAbout, ID_AUTHOR, ID_LINK_PROJECT) && AboutStacked(w) && WrapDrawn(w);
}

// 縮小視窗與改用 144 DPI（150%）時的版面
static void TestSizes(HWND w, const wstring& build) {
    RECT before;
    GetWindowRect(w, &before);
    const int width = before.right - before.left, height = before.bottom - before.top;
    SetWindowPos(w, nullptr, 0, 0, 800, 600, SWP_NOMOVE | SWP_NOZORDER);
    Check(NotesFit(w) && AboutFits(w), "800x600: notes and copyright readable without clipping");
    ShotPages(w, build, L"_800x600");
    SetWindowPos(w, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER);

    const UINT dpi = GetDpiForWindow(w);
    RECT work = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT suggested = { work.left, work.top, work.left + std::min<LONG>(1590, work.right - work.left), work.top + std::min<LONG>(1350, work.bottom - work.top) };
    DWORD_PTR result = 0;
    Check(SendMessageTimeoutW(w, WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&suggested), SMTO_ABORTIFHUNG, 10000, &result) != 0,
          "WM_DPICHANGED 144 delivered");
    RECT button = {}, now = {};
    GetWindowRect(GetDlgItem(w, ID_IMPORT), &button);
    GetWindowRect(w, &now);
    Check(EqualRect(&now, &suggested) && button.right - button.left == 180 && button.bottom - button.top == 54, "144 DPI: window and controls rescaled");
    Check(NotesFit(w) && AboutFits(w), "144 DPI: notes and copyright readable without clipping");
    ShotPages(w, build, L"_dpi144");
    RECT restore = before;
    SendMessageTimeoutW(w, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), reinterpret_cast<LPARAM>(&restore), SMTO_ABORTIFHUNG, 10000, &result);
    GetWindowRect(GetDlgItem(w, ID_IMPORT), &button);
    Check(button.right - button.left == MulDiv(120, static_cast<int>(dpi), 96), "DPI restored");
}

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    // 與主程式一致，座標以實際像素表示
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc != 4) { printf("usage: gui_test <exe> <buildDir> <csv>\n"); return 2; }
    const wstring built = argv[1];
    wstring build = argv[2], csv = argv[3];
    wstring root = build + L"\\guitest_data", data = root + L"\\office-calendar", out = root + L"\\out";
    // 一律用暫存資料夾中的複本（中文路徑、不同主檔名），不碰 build 內執行檔旁的資料檔
    const wstring appDir = root + L"\\測試 程式", xml = appDir + L"\\日曆測試.xml";
    g_exe = appDir + L"\\日曆測試.exe";
    if (FindWindowW(kClass, nullptr)) { printf("FAIL: office-calendar is already running\n"); return 1; }
    RemoveTree(root);
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(appDir.c_str(), nullptr);
    if (!CopyFileW(built.c_str(), g_exe.c_str(), FALSE)) { printf("FAIL: cannot copy exe\n"); return 1; }
    SetEnvironmentVariableW(L"APPDATA", root.c_str());
    Gdiplus::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &in, nullptr);

    bool hadRun = false;
    wstring oldRun = RunValue(&hadRun);

    TestVersion();
    TestIcon();
    Check(ShotIcon(build + L"\\shot_icon.png"), "EXE icon rendered to PNG");

    // 舊版資料不轉入（沒有 XML 時為空白），損毀的資料檔保留
    {
        const wstring legacy[3] = { data + L"\\csv\\2027.csv", data + L"\\settings.ini", data + L"\\watermark.img" };
        CreateDirectoryW(data.c_str(), nullptr);
        CreateDirectoryW((data + L"\\csv").c_str(), nullptr);
        CopyFileW(csv.c_str(), legacy[0].c_str(), FALSE);
        WritePrivateProfileStringW(L"main", L"year", L"2027", legacy[1].c_str());
        WritePrivateProfileStringW(L"main", L"wmName", L"old.png", legacy[1].c_str());
        CopyFileW(csv.c_str(), legacy[2].c_str(), FALSE);
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (w) {
            Check(WaitView(w, L"尚未匯入 CSV", 30000), "legacy files ignored: preview is empty");
            Check(SendMessageW(GetDlgItem(w, ID_YEAR), CB_GETCOUNT, 0, 0) == 0 && CtlText(w, ID_TOTALS).find(L"尚未匯入") != wstring::npos, "no year and no totals");
            Check(CtlText(w, ID_WM_NAME) == L"未設定底圖" && Rows(w).empty(), "no watermark");
            Close(w);
        } else Check(false, "main window with legacy files");
        Check(Exited(p, 90000), "empty run exits");
        const std::string saved = ReadAll(xml);
        Check(!saved.empty() && saved.find("<calendar year=") == std::string::npos && saved.find("old.png") == std::string::npos, "new XML holds no data");
        Check(Exists(legacy[0]) && Exists(legacy[1]) && Exists(legacy[2]), "legacy files left alone");
        DeleteFileW(xml.c_str());

        FILE* f = nullptr;
        if (!_wfopen_s(&f, xml.c_str(), L"wb") && f) { fputs("<officeCalendar version=\"1\"><broken", f); fclose(f); }
        p = Launch(L"");
        w = FindTop(p.pid, kClass, 15000);
        HWND box = FindTop(p.pid, L"#32770", 15000);
        Check(box && AllText(box).find(L"損毀") != wstring::npos, "corrupt XML reported");
        if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
        Sleep(500);
        if (w) Close(w);
        Check(Exited(p, 30000), "corrupt run exits");
        Check(ReadAll(xml + L".bad") == "<officeCalendar version=\"1\"><broken", "corrupt XML preserved as .bad");
        DeleteFileW((xml + L".bad").c_str());
        DeleteFileW(xml.c_str());
        for (const wstring& f2 : legacy) DeleteFileW(f2.c_str());
    }

    // 匯入 CSV（透過實際的開檔對話框）
    {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        for (int i = 0; w && !IsWindowVisible(w) && i < 50; i++) Sleep(100);   // 視窗可能仍在 WM_CREATE
        Check(w && IsWindowVisible(w), "main window shown");
        if (w) {
            Check(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(w), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != 0, "window is per-monitor DPI aware (v2)");
            printf("  dpi = %u\n", GetDpiForWindow(w));
            OpenFile(p, w, ID_IMPORT, csv);
            Sleep(1500);
            Check(ReadAll(xml).find("<calendar year=\"2027\">") != std::string::npos, "CSV imported into XML");
            Check(CtlText(w, ID_DATAPATH).find(xml) != wstring::npos, "data file path shown");
            Check(SendMessageW(GetDlgItem(w, ID_TAB), TCM_GETCURSEL, 0, 0) == kTabImport, "import tab is first and selected on start");
            Check(WaitView(w, L"行事曆預覽 2027 上半年", 60000), "preview rendered in the window after import");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabPreview, 0);
            Check(Shot(w, build + L"\\shot_preview1.png"), "PrintWindow preview tab (first half)");
            PostMessageW(w, WM_COMMAND, ID_PV_NEXT, 0);
            Check(WaitView(w, L"下半年", 5000), "6 months: next goes to second half");
            Check(Shot(w, build + L"\\shot_preview2.png"), "PrintWindow preview tab (second half)");
            RECT before;
            GetWindowRect(w, &before);
            SetWindowPos(w, nullptr, 0, 0, 800, 600, SWP_NOMOVE | SWP_NOZORDER);
            Check(Shot(w, build + L"\\shot_preview_small.png"), "PrintWindow preview tab after resize");
            SetWindowPos(w, nullptr, 0, 0, before.right - before.left, before.bottom - before.top, SWP_NOMOVE | SWP_NOZORDER);
            PostMessageW(w, WM_COMMAND, ID_PV_PREV, 0);
            Check(WaitView(w, L"上半年", 5000), "6 months: previous returns to first half");

            // 1／3／12 個月版面與前後頁
            Select(w, ID_PV_MODE, 0);
            Check(WaitView(w, L"行事曆預覽 2027 1 月", 90000), "1-month layout");
            Check(Shot(w, build + L"\\shot_view1.png"), "PrintWindow 1-month view");
            PostMessageW(w, WM_COMMAND, ID_PV_NEXT, 0);
            Check(WaitView(w, L"2027 2 月", 5000), "1 month: next");
            Check(Shot(w, build + L"\\shot_view1_feb.png"), "PrintWindow February");
            PostMessageW(w, WM_COMMAND, ID_PV_PREV, 0);
            Check(WaitView(w, L"2027 1 月", 5000) && !IsWindowEnabled(GetDlgItem(w, ID_PV_PREV)), "1 month: previous stops at January");
            Select(w, ID_PV_MODE, 1);
            Check(WaitView(w, L"第 1 季", 90000), "3-month layout");
            Check(Shot(w, build + L"\\shot_view3.png"), "PrintWindow 3-month view");
            PostMessageW(w, WM_COMMAND, ID_PV_NEXT, 0);
            Check(WaitView(w, L"第 2 季", 5000), "3 months: next quarter");
            Select(w, ID_PV_MODE, 3);
            Check(WaitView(w, L"全年", 90000), "12-month layout");
            Check(!IsWindowEnabled(GetDlgItem(w, ID_PV_PREV)) && !IsWindowEnabled(GetDlgItem(w, ID_PV_NEXT)), "12 months: no navigation");
            Check(Shot(w, build + L"\\shot_view12.png"), "PrintWindow 12-month view");
            Check(ReadAll(xml).find("previewMonths=\"12\"") != std::string::npos, "view choice saved in XML");
            Select(w, ID_PV_MODE, 2);
            Check(WaitView(w, L"上半年", 90000), "back to 6-month layout");
            Check(SendMessageW(GetDlgItem(w, ID_TAB), TCM_GETITEMCOUNT, 0, 0) == 5, "five tabs: import, preview, export, notes, copyright");
            const std::initializer_list<int> importIds = { ID_YEAR, ID_IMPORT, ID_TOTALS, ID_WM_IMPORT, ID_WM_REMOVE, ID_WM_NAME, ID_WM_OPACITY, ID_WM_FIT, ID_DATAPATH,
                                                              ID_WM_LIST, ID_WM_UP, ID_WM_DOWN, ID_WM_CLEAR };
            const std::initializer_list<int> exportIds = { ID_EXP_YEAR, ID_OUTDIR, ID_EXP_PNG, ID_EXP_HTML, ID_EXP_PDF, ID_PREVIEW };
            const std::initializer_list<int> viewIds = { ID_PV_MODE, ID_PV_PREV, ID_PV_NEXT, ID_PV_VIEW };
            Tab(w, kTabImport);
            Check(Shown(w, importIds, true) && Shown(w, exportIds, false) && Shown(w, viewIds, false), "import tab shows only import controls");
            Check(Shot(w, build + L"\\shot_import.png"), "PrintWindow import tab");
            TestStates(p, w, build);
            TestSizes(w, build);
            Tab(w, kTabExport);
            Check(Shown(w, exportIds, true) && Shown(w, importIds, false) && Shown(w, viewIds, false), "export tab shows only export controls");
            Check(CtlText(w, ID_EXP_YEAR).find(L"116 年（2027）") != wstring::npos, "export tab shows selected year");
            Check(Shot(w, build + L"\\shot_export.png"), "PrintWindow export tab");
            Tab(w, kTabPreview);
            Check(Shown(w, viewIds, true) && Shown(w, importIds, false) && Shown(w, exportIds, false), "preview tab shows only preview controls");
            {
                Tab(w, kTabNotes);
                const std::initializer_list<int> noteIds = { 180, 181, 182, 183, 184, 185, 186 };
                Check(Shown(w, noteIds, true) && Shown(w, importIds, false) && Shown(w, exportIds, false) && Shown(w, viewIds, false), "notes tab shows only notes");
                wstring text;
                for (int id : noteIds) text += CtlText(w, id) + L"\n";
                bool all = true;
                for (const wchar_t* part : { L"WEBP 需系統解碼器", L"依檔案內容判斷", L"20 MB", L"5,000 萬", L"16,384", L"0、1、2、3、4、6 或 12", L"60 MB", L"1.4:1", L"1400×1000",
                                             L"透明背景", L"節日的紅色格", L"拉伸填滿", L"不裁切" })
                    all = all && text.find(part) != wstring::npos;
                Check(all && NotesFit(w), "notes tab lists the image requirements");
                Tab(w, kTabNotes);
                Check(Shot(w, build + L"\\shot_notes.png"), "PrintWindow notes tab");
                const std::initializer_list<int> aboutIds = { 187, 188, 189, 190, 191, 192, 193, 194, 195, ID_AUTHOR, ID_LINK_SITE, ID_LICENSE, ID_LINK_PROJECT, ID_ABOUT_LOGO, ID_ABOUT_NAME, ID_ABOUT_VERSION, ID_ABOUT_COPY };
                Tab(w, kTabAbout);
                Check(Shown(w, aboutIds, true) && Shown(w, noteIds, false) && Shown(w, importIds, false), "copyright tab shows only copyright");
                wstring about = CtlText(w, ID_ABOUT_NAME) + CtlText(w, ID_ABOUT_VERSION) + CtlText(w, ID_ABOUT_COPY);
                for (int id = ID_ABOUT_FIRST; id <= ID_ABOUT_LAST; id++) about += CtlText(w, id);
                bool listed = true;
                for (const wchar_t* part : { L"辦公日曆表產生器", L"版本 20", L"Copyright © 2026 office-calendar", L"未使用第三方函式庫",
                                             L"Microsoft Edge", L"中華民國政府行政機關辦公日曆表", L"版權屬中華民國政府", L"行政院人事行政總處", L"行政院人事行政總處 2026 年「中華民國政府行政機關辦公日曆表」（116 年版）",
                                             L"此開放資料依政府資料開放授權條款（Open Government Data License）進行公眾釋出，使用者於遵守本條款各項規定之前提下，得利用之。",
                                             L"政府資料開放授權條款：", L"data.gov.tw/license", L"data.gov.tw/dataset/14718", L"下載 CSV 後匯入", L"官方公告" })
                    listed = listed && about.find(part) != wstring::npos;
                Check(listed && AboutFits(w), "copyright tab content");
                Tab(w, kTabAbout);
                Check(CtlText(w, ID_AUTHOR) == L"嘸用" && CtlText(w, ID_LICENSE) == L"本程式採用 MIT License（不含政府資料與 bob.tw 標誌）"
                      && Has(CtlText(w, ID_LINK_SITE), L"歡迎推廣 <a href=\"https://web.ija.one\">https://web.ija.one</a>")
                      && Has(CtlText(w, ID_LINK_PROJECT), L"<a href=\"https://github.com/mybobtw\">"), "author, license and project address");
                wchar_t linkClass[32] = L"";
                GetClassNameW(GetDlgItem(w, ID_LINK_SITE), linkClass, 32);
                Check(!wcscmp(linkClass, L"SysLink") && (GetWindowLongW(GetDlgItem(w, ID_LINK_SITE), GWL_STYLE) & WS_TABSTOP)
                      && (GetWindowLongW(GetDlgItem(w, ID_LINK_PROJECT), GWL_STYLE) & WS_TABSTOP), "links are keyboard reachable");
                GetClassNameW(GetDlgItem(w, ID_LINK_DATA), linkClass, 32);
                Check(!wcscmp(linkClass, L"SysLink") && (GetWindowLongW(GetDlgItem(w, ID_LINK_DATA), GWL_STYLE) & WS_TABSTOP)
                      && Has(CtlText(w, ID_LINK_DATA), L"<a href=\"https://data.gov.tw/dataset/14718\">https://data.gov.tw/dataset/14718</a>"), "data source address is a keyboard reachable link");
                GetClassNameW(GetDlgItem(w, ID_LINK_TERMS), linkClass, 32);
                Check(!wcscmp(linkClass, L"SysLink") && (GetWindowLongW(GetDlgItem(w, ID_LINK_TERMS), GWL_STYLE) & WS_TABSTOP)
                      && Has(CtlText(w, ID_LINK_TERMS), L"<a href=\"https://data.gov.tw/license\">https://data.gov.tw/license</a>"), "license terms address is a keyboard reachable link");
                Check(LogoDrawn(w), "bob.tw logo drawn at the lower right");
                Tab(w, kTabAbout);
                Check(Shot(w, build + L"\\shot_about.png"), "PrintWindow copyright tab");
                Tab(w, kTabImport);
                Check(Shown(w, noteIds, false) && Shown(w, aboutIds, false), "notes and copyright hidden on import tab");
            }

            // 無底圖的 PNG 匯出：只產生兩個檔案
            Tab(w, kTabExport);
            const wstring pngOut = root + L"\\png";
            Export(p, w, ID_EXP_PNG, pngOut);
            const std::string plain1 = ReadAll(pngOut + L"\\116年行事曆_1.png"), plain2 = ReadAll(pngOut + L"\\116年行事曆_2.png");
            Check(IsA4Png(plain1) && IsA4Png(plain2), "export PNG button creates two A4 200-dpi PNGs");
            Check(plain1 != plain2, "PNG pages differ");
            Check(Files(pngOut).size() == 2, "PNG export leaves only the two files");

            // 底圖：壞檔拒絕、匯入、調整、預覽、匯出
            Tab(w, kTabImport);
            const wstring image = root + L"\\wm.png";
            Check(MakeImage(image), "test image created");
            OpenFile(p, w, ID_WM_IMPORT, csv);
            Sleep(1000);
            HWND box = FindTop(p.pid, L"#32770", 10000);
            Check(box && AllText(box).find(L"無法解碼") != wstring::npos, "non-image file rejected with message");
            if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
            Sleep(500);
            Check(ReadAll(xml).find("<image") == std::string::npos && Rows(w).empty() && Buttons(w, false, false, false, false), "rejected image not stored");
            OpenFile(p, w, ID_WM_IMPORT, image);
            Sleep(1500);
            Check(XmlOrder(xml, { "wm.png" }), "watermark stored in XML");
            Sleep(500);
            Check(CtlText(w, ID_WM_NAME) == L"1 張，套用全部月份" && Rows(w) == std::vector<wstring>{ L"全部月份　wm.png" }, "single watermark listed for all months");
            SendMessageW(GetDlgItem(w, ID_WM_OPACITY), CB_SETCURSEL, 5, 0);   // 30%
            SendMessageW(w, WM_COMMAND, MAKEWPARAM(ID_WM_OPACITY, CBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, ID_WM_OPACITY)));
            Check(CtlText(w, ID_WM_FIT) == L"置中", "fit mode defaults to contain");
            SendMessageW(GetDlgItem(w, ID_WM_FIT), CB_SETCURSEL, 1, 0);      // 拉伸填滿
            SendMessageW(w, WM_COMMAND, MAKEWPARAM(ID_WM_FIT, CBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, ID_WM_FIT)));
            Check(Shot(w, build + L"\\shot_wm_settings.png"), "PrintWindow import tab with watermark");
            const wstring wmOut = root + L"\\wmout";
            Export(p, w, ID_EXP_HTML, wmOut);
            std::string html = ReadAll(wmOut + L"\\116年行事曆.html");
            Check(html.find("data:image/png;base64,") != std::string::npos && html.find("opacity: 0.30;") != std::string::npos
                  && html.find("center / 100% 100%") != std::string::npos, "export HTML button embeds watermark settings");
            Export(p, w, ID_EXP_PDF, wmOut);
            Check(ReadAll(wmOut + L"\\116年行事曆.pdf").compare(0, 5, "%PDF-") == 0, "export PDF button creates PDF");
            const wstring pngWm = root + L"\\pngwm";
            Tab(w, kTabExport);
            Export(p, w, ID_EXP_PNG, pngWm);
            const std::string marked1 = ReadAll(pngWm + L"\\116年行事曆_1.png"), marked2 = ReadAll(pngWm + L"\\116年行事曆_2.png");
            Check(IsA4Png(marked1) && IsA4Png(marked2) && marked1 != marked2 && Files(pngWm).size() == 2, "PNG export with watermark creates two files");
            Check(marked1 != ReadAll(root + L"\\png\\116年行事曆_1.png") && marked2 != ReadAll(root + L"\\png\\116年行事曆_2.png"), "watermark changes both PNG pages");
            // 多選匯入、排序、移除
            {
                Tab(w, kTabImport);
                Pick(w, 0);
                Check(Buttons(w, false, false, true, true), "one image: only remove buttons enabled");
                Command(w, ID_WM_REMOVE);
                Check(Rows(w).empty() && XmlOrder(xml, {}), "remove selected image");
                const wstring multi = root + L"\\multi";
                CreateDirectoryW(multi.c_str(), nullptr);
                const wstring m1 = multi + L"\\m1.png", m2 = multi + L"\\m2.png", m10 = multi + L"\\m10.png";
                Check(MakeSolid(m1, kColor[0]) && MakeSolid(m2, kColor[1]) && MakeSolid(m10, kColor[2]), "multi images created");
                // 其中一個不是圖檔：整批不加入
                const wstring broken = multi + L"\\zz.png";
                CopyFileW(csv.c_str(), broken.c_str(), FALSE);
                OpenFile(p, w, ID_WM_IMPORT, L"\"" + m1 + L"\" \"" + broken + L"\"");
                Sleep(1000);
                HWND fail = FindTop(p.pid, L"#32770", 10000);
                Check(fail && AllText(fail).find(L"zz.png") != wstring::npos && AllText(fail).find(L"無法解碼") != wstring::npos, "batch failure names the file");
                if (fail) { PostMessageW(fail, WM_COMMAND, IDOK, 0); PostMessageW(fail, WM_COMMAND, IDCANCEL, 0); }
                Sleep(500);
                Check(Rows(w).empty() && XmlOrder(xml, {}), "failed batch adds nothing");
                OpenFile(p, w, ID_WM_IMPORT, L"\"" + m10 + L"\" \"" + m2 + L"\" \"" + m1 + L"\"");
                for (int i = 0; i < 50 && Rows(w).size() != 3; i++) Sleep(200);
                Check(Rows(w) == std::vector<wstring>{ L"1、4、7、10 月　m1.png", L"2、5、8、11 月　m2.png", L"3、6、9、12 月　m10.png" }, "multi-import sorted by file name");
                Check(XmlOrder(xml, { "m1.png", "m2.png", "m10.png" }) && CtlText(w, ID_WM_NAME) == L"3 張，依序重覆填滿 12 個月", "multi-import saved");
                Pick(w, 0);
                Check(Buttons(w, false, true, true, true), "first row: cannot move up");
                Pick(w, 2);
                Check(Buttons(w, true, false, true, true), "last row: cannot move down");
                Command(w, ID_WM_UP);
                Check(XmlOrder(xml, { "m1.png", "m10.png", "m2.png" }) && SendMessageW(GetDlgItem(w, ID_WM_LIST), LB_GETCURSEL, 0, 0) == 1
                      && Buttons(w, true, true, true, true), "move up keeps selection");
                Command(w, ID_WM_DOWN);
                Command(w, ID_WM_UP);
                Check(Rows(w) == std::vector<wstring>{ L"1、4、7、10 月　m1.png", L"2、5、8、11 月　m10.png", L"3、6、9、12 月　m2.png" }, "move down and up");
                Command(w, ID_WM_DOWN);   // 回到 m1、m2、m10
                Check(IsGrid(w) && CtlText(w, ID_WM_VIEW) == L"縮圖", "thumbnail view is the default");
                TestDrag(p, w, build, root, xml);
                TestKeys(w, xml);
                Pick(w, 1);
                Select(w, ID_WM_VIEW, 1);
                Check(!IsGrid(w) && ListSel(w) == 1 && Rows(w).size() == 3 && Buttons(w, true, true, true, true)
                      && ReadAll(xml).find("wmView=\"list\"") != std::string::npos, "switch to list view keeps selection and is saved");
                TestDrag(p, w, build, root, xml);
                Select(w, ID_WM_VIEW, 0);
                Check(IsGrid(w) && ReadAll(xml).find("wmView=\"grid\"") != std::string::npos, "switch back to thumbnails");
                Pick(w, 2);
                Command(w, ID_WM_UP);
                Check(Shot(w, build + L"\\shot_wm_list.png"), "PrintWindow image list");
                Pick(w, 0);
                Command(w, ID_WM_REMOVE);
                Check(XmlOrder(xml, { "m10.png", "m2.png" }), "remove first image");
                Tab(w, kTabExport);
                const wstring order = root + L"\\order";
                Export(p, w, ID_EXP_HTML, order);
                Check(HtmlOrder(ReadAll(order + L"\\116年行事曆.html"), { m10, m2 }), "exported HTML follows list order");
                // 還原為單張，供後續重新啟動檢查
                Tab(w, kTabImport);
                Command(w, ID_WM_CLEAR);
                Check(Rows(w).empty() && Buttons(w, false, false, false, false) && XmlOrder(xml, {}), "remove all");
                OpenFile(p, w, ID_WM_IMPORT, image);
                for (int i = 0; i < 50 && Rows(w).size() != 1; i++) Sleep(200);
                Check(XmlOrder(xml, { "wm.png" }), "single image re-imported");
            }
            Tab(w, kTabPreview);
            Check(WaitView(w, L"行事曆預覽 2027", 90000), "preview refreshed with watermark");
            Check(Shot(w, build + L"\\shot_wm_preview.png"), "PrintWindow preview with watermark");
            Select(w, ID_PV_MODE, 3);
            Check(WaitView(w, L"全年", 90000), "12-month layout with watermark");
            Shot(w, build + L"\\shot_wm_view12.png");
            Select(w, ID_PV_MODE, 0);
            Check(WaitView(w, L"2027 1 月", 90000), "1-month layout with watermark");
            Shot(w, build + L"\\shot_wm_view1.png");
            Select(w, ID_PV_MODE, 1);
            Check(WaitView(w, L"第 1 季", 90000), "3-month layout selected before restart");
            Close(w);
        }
        Check(Exited(p, 60000), "closing the window exits");
    }

    // 匯入的年度、底圖與預覽樣態重新啟動後仍在；舊版的 --tray 參數無作用
    {
        Proc p = Launch(L"--tray");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (w) {
            for (int i = 0; !IsWindowVisible(w) && i < 50; i++) Sleep(100);
            Check(IsWindowVisible(w) != 0, "leftover --tray argument is harmless");
            wchar_t text[128] = L"";
            SendMessageW(GetDlgItem(w, ID_YEAR), WM_GETTEXT, 128, reinterpret_cast<LPARAM>(text));
            Check(wcsstr(text, L"116") && wcsstr(text, L"2027"), "imported year persists after restart");
            Check(WaitView(w, L"行事曆預覽 2027", 60000), "preview rendered on startup");
            Check(CtlText(w, ID_PV_MODE) == L"3 個月" && ViewText(w).find(L"第 1 季") != wstring::npos, "view choice persists after restart");
            Select(w, ID_PV_MODE, 2);
            Check(Rows(w) == std::vector<wstring>{ L"全部月份　wm.png" } && CtlText(w, ID_WM_OPACITY) == L"30%" && CtlText(w, ID_WM_FIT) == L"拉伸填滿", "watermark settings persist after restart");

            // 重複執行：提醒、喚醒原視窗、不碰資料檔；命令列匯出不受影響
            {
                const auto stamp = [&xml]() {
                    WIN32_FILE_ATTRIBUTE_DATA info = {};
                    GetFileAttributesExW(xml.c_str(), GetFileExInfoStandard, &info);
                    return static_cast<unsigned long long>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime;
                };
                WaitView(w, L"行事曆預覽 2027", 90000);
                Sleep(500);
                const unsigned long long before = stamp();
                const std::string content = ReadAll(xml);
                ShowWindow(w, SW_MINIMIZE);
                Proc second = Launch(L"");
                HWND box = FindTop(second.pid, L"#32770", 15000);
                Check(box && AllText(box).find(L"已在執行中") != wstring::npos, "second launch shows already-running reminder");
                Check(IsIconic(w) != 0, "existing window waits for OK");
                if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
                DWORD code = 99;
                Check(Exited(second, 15000) && GetExitCodeProcess(second.h, &code) && code == 0, "second instance exits after OK");
                for (int i = 0; IsIconic(w) && i < 50; i++) Sleep(100);
                Check(!IsIconic(w) && IsWindowVisible(w), "existing window restored");
                Check(stamp() == before && ReadAll(xml) == content, "second launch does not touch XML");
                const wstring cli = root + L"\\cli_running";
                Proc command = Launch(L"--export \"" + csv + L"\" \"" + cli + L"\"");
                code = 99;
                Check(Exited(command, 180000) && GetExitCodeProcess(command.h, &code) && code == 0, "command-line export works while the window is open");
            }
            Close(w);
        } else Check(false, "main window on restart");
        Check(Exited(p, 60000), "second run exits");
    }

    // 移除底圖後輸出回到原樣
    {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (w) {
            WaitView(w, L"行事曆預覽 2027", 90000);
            Pick(w, 0);
            PostMessageW(w, WM_COMMAND, ID_WM_REMOVE, 0);
            Sleep(1000);
            Check(XmlOrder(xml, {}) && CtlText(w, ID_WM_NAME) == L"未設定底圖", "remove watermark");
            const wstring clean = root + L"\\clean";
            Export(p, w, ID_EXP_HTML, clean);
            const std::string html = ReadAll(clean + L"\\116年行事曆.html");
            const std::string golden = ReadAll(csv.substr(0, csv.rfind(L'.')) + L".html");
            Check(!golden.empty() && html == golden, "without watermark HTML is byte-identical to golden");
            Check(WaitView(w, L"行事曆預覽 2027", 90000), "preview refreshed after removal");
            Tab(w, kTabExport);
            TestExportDialogs(p, w, root, xml);
            Close(w);
        } else Check(false, "main window for removal");
        Check(Exited(p, 90000), "process exits after removal");
    }

    TestCloseWhileExporting(root);

    // 命令列匯出
    {
        const wstring cli = root + L"\\cli", noEdge = root + L"\\cli_noedge";
        Proc p = Launch(L"--export \"" + csv + L"\" \"" + cli + L"\"");
        DWORD code = 99;
        Check(Exited(p, 180000) && GetExitCodeProcess(p.h, &code) && code == 0, "command-line export exits 0");
        Check(Files(cli).size() == 4 && ReadAll(cli + L"\\116年行事曆.pdf").compare(0, 5, "%PDF-") == 0 && Exists(cli + L"\\116年行事曆.html")
              && IsA4Png(ReadAll(cli + L"\\116年行事曆_1.png")) && IsA4Png(ReadAll(cli + L"\\116年行事曆_2.png")), "command line writes HTML, PDF and two PNGs");
        p = Launch(L"--edge C:\\no-such-folder\\msedge.exe --export \"" + csv + L"\" \"" + noEdge + L"\"");
        code = 99;
        Check(Exited(p, 60000) && GetExitCodeProcess(p.h, &code) && code == 3, "command line without Edge exits 3");
        Check(Files(noEdge).size() == 1 && Exists(noEdge + L"\\116年行事曆.html"), "command line without Edge writes HTML only");
    }

    TestMonthColours(root, build, csv);
    TestStress(root, csv);

    // 缺少 Edge 的提示
    {
        Proc p = Launch(L"--edge C:\\no-such-folder\\msedge.exe");
        HWND w = FindTop(p.pid, kClass, 15000);
        HWND dlg = FindTop(p.pid, L"#32770", 15000);
        Check(dlg && AllText(dlg).find(L"winget install Microsoft.Edge") != wstring::npos, "missing-Edge popup with winget command");
        if (dlg) {
            Shot(dlg, build + L"\\shot_noedge.png");
            PostMessageW(dlg, WM_COMMAND, IDOK, 0);
            PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
        }
        Sleep(500);
        if (w) {
            Check(WaitView(w, L"winget install Microsoft.Edge", 10000), "preview explains missing Edge");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabPreview, 0);
            Shot(w, build + L"\\shot_preview_noedge.png");
            Close(w);
        }
        Check(Exited(p, 10000), "process exits");
    }

    for (HANDLE h : g_procs) {
        if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0) TerminateProcess(h, 1);
        CloseHandle(h);
    }
    bool present = false;
    Check(RunValue(&present) == oldRun && present == hadRun, "HKCU Run value never touched");
    Gdiplus::GdiplusShutdown(token);
    printf("guitest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
