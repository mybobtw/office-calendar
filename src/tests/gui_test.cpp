// GUI 整合測試：實際啟動 EXE 操作介面。
// 用法：gui_test <exe 完整路徑> <build 資料夾完整路徑> <2027.csv 完整路徑>
// APPDATA 會指向 build 下的測試資料夾。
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
static const int ID_OUTDIR = 112, ID_EXP_HTML = 114, ID_EXP_PDF = 115;
static const int ID_WM_IMPORT = 170, ID_WM_REMOVE = 171, ID_WM_NAME = 172, ID_WM_OPACITY = 173, ID_WM_FIT = 174, ID_DATAPATH = 175;
static const int kTabCalendar = 0, kTabPreview = 1;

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

// 等匯出結束（匯入底圖鈕在背景匯出時會停用）
static void WaitIdle(HWND w) {
    Sleep(500);
    for (int i = 0; i < 600 && !IsWindowEnabled(GetDlgItem(w, ID_WM_IMPORT)); i++) Sleep(200);
}

static void Close(HWND w) { PostMessageW(w, WM_CLOSE, 0, 0); }

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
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
    Check(ShotIcon(build + L"\\shot_icon.png"), "EXE icon rendered to PNG");

    // 舊版資料自動轉入，損毀的資料檔保留
    {
        CreateDirectoryW(data.c_str(), nullptr);
        CreateDirectoryW((data + L"\\csv").c_str(), nullptr);
        CopyFileW(csv.c_str(), (data + L"\\csv\\2027.csv").c_str(), FALSE);
        WritePrivateProfileStringW(L"main", L"year", L"2027", (data + L"\\settings.ini").c_str());
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (w) {
            Check(WaitView(w, L"行事曆預覽 2027", 90000), "legacy settings.ini/csv migrated and shown");
            Close(w);
        } else Check(false, "main window for migration");
        Check(Exited(p, 90000), "migration run exits");
        Check(ReadAll(xml).find("<calendar year=\"2027\">") != std::string::npos, "XML named after exe holds the year");
        Check(Exists(data + L"\\csv\\2027.csv") && Exists(data + L"\\settings.ini"), "legacy files kept");

        DeleteFileW((data + L"\\csv\\2027.csv").c_str());
        DeleteFileW((data + L"\\settings.ini").c_str());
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
    }

    // 匯入 CSV（透過實際的開檔對話框）
    {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        for (int i = 0; w && !IsWindowVisible(w) && i < 50; i++) Sleep(100);   // 視窗可能仍在 WM_CREATE
        Check(w && IsWindowVisible(w), "main window shown");
        if (w) {
            OpenFile(p, w, ID_IMPORT, csv);
            Sleep(1500);
            Check(ReadAll(xml).find("<calendar year=\"2027\">") != std::string::npos, "CSV imported into XML");
            Check(CtlText(w, ID_DATAPATH).find(xml) != wstring::npos, "data file path shown");
            Check(SendMessageW(GetDlgItem(w, ID_TAB), TCM_GETCURSEL, 0, 0) == kTabCalendar, "calendar tab is first and selected on start");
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
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabCalendar, 0);
            Check(Shot(w, build + L"\\shot_main.png"), "PrintWindow calendar tab");
            Check(SendMessageW(GetDlgItem(w, ID_TAB), TCM_GETITEMCOUNT, 0, 0) == 2, "only calendar and preview tabs");

            // 底圖：壞檔拒絕、匯入、調整、預覽、匯出
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabCalendar, 0);
            const wstring image = root + L"\\wm.png";
            Check(MakeImage(image), "test image created");
            OpenFile(p, w, ID_WM_IMPORT, csv);
            Sleep(1000);
            HWND box = FindTop(p.pid, L"#32770", 10000);
            Check(box && AllText(box).find(L"無法解碼") != wstring::npos, "non-image file rejected with message");
            if (box) { PostMessageW(box, WM_COMMAND, IDOK, 0); PostMessageW(box, WM_COMMAND, IDCANCEL, 0); }
            Sleep(500);
            Check(ReadAll(xml).find("name=\"\"") != std::string::npos, "rejected image not stored");
            OpenFile(p, w, ID_WM_IMPORT, image);
            Sleep(1500);
            Check(ReadAll(xml).find("name=\"wm.png\"") != std::string::npos, "watermark stored in XML");
            Sleep(500);
            Check(CtlText(w, ID_WM_NAME) == L"wm.png", "watermark file name shown");
            SendMessageW(GetDlgItem(w, ID_WM_OPACITY), CB_SETCURSEL, 5, 0);   // 30%
            SendMessageW(w, WM_COMMAND, MAKEWPARAM(ID_WM_OPACITY, CBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, ID_WM_OPACITY)));
            SendMessageW(GetDlgItem(w, ID_WM_FIT), CB_SETCURSEL, 1, 0);      // 置中
            SendMessageW(w, WM_COMMAND, MAKEWPARAM(ID_WM_FIT, CBN_SELCHANGE), reinterpret_cast<LPARAM>(GetDlgItem(w, ID_WM_FIT)));
            Check(Shot(w, build + L"\\shot_wm_settings.png"), "PrintWindow calendar tab with watermark");
            const wstring wmOut = root + L"\\wmout";
            SendMessageW(GetDlgItem(w, ID_OUTDIR), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(wmOut.c_str()));
            PostMessageW(w, WM_COMMAND, ID_EXP_HTML, 0);
            WaitIdle(w);
            std::string html = ReadAll(wmOut + L"\\116年行事曆.html");
            Check(html.find("data:image/png;base64,") != std::string::npos && html.find("opacity: 0.30;") != std::string::npos
                  && html.find("center / contain") != std::string::npos, "export HTML button embeds watermark settings");
            PostMessageW(w, WM_COMMAND, ID_EXP_PDF, 0);
            WaitIdle(w);
            Check(ReadAll(wmOut + L"\\116年行事曆.pdf").compare(0, 5, "%PDF-") == 0, "export PDF button creates PDF");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabPreview, 0);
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
            Check(CtlText(w, ID_WM_NAME) == L"wm.png" && CtlText(w, ID_WM_OPACITY) == L"30%" && CtlText(w, ID_WM_FIT) == L"置中", "watermark settings persist after restart");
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
            PostMessageW(w, WM_COMMAND, ID_WM_REMOVE, 0);
            Sleep(1000);
            Check(ReadAll(xml).find("name=\"wm.png\"") == std::string::npos && CtlText(w, ID_WM_NAME) == L"（未設定底圖）", "remove watermark");
            const wstring clean = root + L"\\clean";
            SendMessageW(GetDlgItem(w, ID_OUTDIR), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(clean.c_str()));
            PostMessageW(w, WM_COMMAND, ID_EXP_HTML, 0);
            WaitIdle(w);
            const std::string html = ReadAll(clean + L"\\116年行事曆.html");
            const std::string golden = ReadAll(csv.substr(0, csv.rfind(L'.')) + L".html");
            Check(!golden.empty() && html == golden, "without watermark HTML is byte-identical to golden");
            Check(WaitView(w, L"行事曆預覽 2027", 90000), "preview refreshed after removal");
            Close(w);
        } else Check(false, "main window for removal");
        Check(Exited(p, 90000), "process exits after removal");
    }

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
