// GUI 整合測試：實際啟動 EXE 操作介面。
// 用法：gui_test <exe 完整路徑> <build 資料夾完整路徑> <2027.csv 完整路徑>
// APPDATA 會指向 build 下的測試資料夾；開機自動啟動會寫入真正的 HKCU Run 值，結束前移除（原有值會還原）。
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
#include "../sched.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "version.lib")

using std::wstring;

// 需與 src/main.cpp 一致
static const wchar_t* const kClass = L"OfficeCalendar_Main";
static const int ID_TAB = 100, ID_YEAR = 110, ID_IMPORT = 111, ID_SC_AUTO = 139, ID_TRAY_EXIT = 952, ID_PV_SECOND = 161, ID_PV_VIEW = 162;
static const int kTabCalendar = 0, kTabPreview = 1, kTabSchedule = 2;
static const UINT WM_APP_SHOW_ = WM_APP + 3;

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
static bool WaitFile(const wstring& p, DWORD ms) {
    ULONGLONG t0 = GetTickCount64();
    while (!Exists(p)) {
        if (GetTickCount64() - t0 > ms) return false;
        Sleep(200);
    }
    return true;
}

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

static void Close(HWND w) { PostMessageW(w, WM_CLOSE, 0, 0); }

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 4) { printf("usage: gui_test <exe> <buildDir> <csv>\n"); return 2; }
    g_exe = argv[1];
    wstring build = argv[2], csv = argv[3];
    wstring root = build + L"\\guitest_data", data = root + L"\\office-calendar", out = root + L"\\out";
    if (FindWindowW(kClass, nullptr)) { printf("FAIL: office-calendar is already running\n"); return 1; }
    RemoveTree(root);
    CreateDirectoryW(root.c_str(), nullptr);
    SetEnvironmentVariableW(L"APPDATA", root.c_str());
    Gdiplus::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &in, nullptr);

    bool hadRun = false;
    wstring oldRun = RunValue(&hadRun);
    if (hadRun) RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"office-calendar");

    TestVersion();
    Check(ShotIcon(build + L"\\shot_icon.png"), "EXE icon rendered to PNG");

    // 匯入 CSV（透過實際的開檔對話框）
    {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        for (int i = 0; w && !IsWindowVisible(w) && i < 50; i++) Sleep(100);   // 視窗可能仍在 WM_CREATE
        Check(w && IsWindowVisible(w), "main window shown");
        if (w) {
            PostMessageW(w, WM_COMMAND, ID_IMPORT, 0);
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
                SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(csv.c_str()));
                PostMessageW(dlg, WM_COMMAND, IDOK, 0);
            }
            Check(WaitFile(data + L"\\csv\\2027.csv", 10000), "CSV imported into data folder");
            Check(SendMessageW(GetDlgItem(w, ID_TAB), TCM_GETCURSEL, 0, 0) == kTabCalendar, "calendar tab is first and selected on start");
            Check(WaitView(w, L"行事曆預覽 2027 上半年", 60000), "preview rendered in the window after import");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabPreview, 0);
            Check(Shot(w, build + L"\\shot_preview1.png"), "PrintWindow preview tab (first half)");
            PostMessageW(w, WM_COMMAND, ID_PV_SECOND, 0);
            Check(WaitView(w, L"下半年", 5000), "second-half button switches page");
            Check(Shot(w, build + L"\\shot_preview2.png"), "PrintWindow preview tab (second half)");
            RECT before;
            GetWindowRect(w, &before);
            SetWindowPos(w, nullptr, 0, 0, 800, 600, SWP_NOMOVE | SWP_NOZORDER);
            Check(Shot(w, build + L"\\shot_preview_small.png"), "PrintWindow preview tab after resize");
            SetWindowPos(w, nullptr, 0, 0, before.right - before.left, before.bottom - before.top, SWP_NOMOVE | SWP_NOZORDER);
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabCalendar, 0);
            Check(Shot(w, build + L"\\shot_main.png"), "PrintWindow calendar tab");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabSchedule, 0);
            Check(Shot(w, build + L"\\shot_schedule.png"), "PrintWindow schedule tab");
            Close(w);
        }
        Check(Exited(p, 10000), "close exits when schedule is off");
    }

    // 匯入的年度重新啟動後仍在；開機自動啟動
    {
        Proc p = Launch(L"");
        HWND w = FindTop(p.pid, kClass, 15000);
        if (w) {
            wchar_t text[128] = L"";
            SendMessageW(GetDlgItem(w, ID_YEAR), WM_GETTEXT, 128, reinterpret_cast<LPARAM>(text));
            Check(wcsstr(text, L"116") && wcsstr(text, L"2027"), "imported year persists after restart");
            Check(WaitView(w, L"行事曆預覽 2027", 60000), "preview rendered on startup");

            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabSchedule, 0);
            SetForegroundWindow(w);
            SendMessageW(GetDlgItem(w, ID_SC_AUTO), BM_CLICK, 0, 0);
            Sleep(300);
            bool present = false;
            wstring v = RunValue(&present);
            Check(present && v == L"\"" + g_exe + L"\" --tray", "autostart writes HKCU Run value");
            SendMessageW(GetDlgItem(w, ID_SC_AUTO), BM_CLICK, 0, 0);
            Sleep(300);
            RunValue(&present);
            Check(!present, "autostart removes HKCU Run value");
            Close(w);
        } else Check(false, "main window on restart");
        Check(Exited(p, 10000), "second run exits");
    }

    // --tray 與排程（約 1 分鐘後）
    {
        CreateDirectoryW(out.c_str(), nullptr);
        wstring ini = data + L"\\settings.ini";
        oc::Sched s;
        int64_t now = oc::LocalNowTicks();
        SYSTEMTIME at = oc::TicksToSystemTime(now + 60LL * 10000000LL);
        s.hh = at.wHour;
        s.mm = at.wMinute;
        auto set = [&ini](const wchar_t* k, const wstring& v) { WritePrivateProfileStringW(L"main", k, v.c_str(), ini.c_str()); };
        set(L"outDir", out);
        set(L"year", L"2027");
        set(L"schedEnabled", L"1");
        set(L"weekly", L"0");
        set(L"hour", std::to_wstring(s.hh));
        set(L"minute", std::to_wstring(s.mm));
        set(L"lastSlot", std::to_wstring(oc::LatestSlot(s, now)));

        Proc p = Launch(L"--tray");
        HWND w = FindTop(p.pid, kClass, 15000);
        Check(w && !IsWindowVisible(w), "--tray keeps the window hidden");
        wstring html = out + L"\\116年行事曆.html", pdf = out + L"\\116年行事曆.pdf";
        Check(!Exists(html), "nothing exported before the scheduled time");
        Check(WaitFile(html, 120000), "scheduled HTML created");
        Check(WaitFile(pdf, 90000), "scheduled PDF created");
        Sleep(1500);
        wchar_t result[1024] = L"";
        GetPrivateProfileStringW(L"main", L"lastResult", L"", result, 1024, ini.c_str());
        Check(wcsncmp(result, L"成功", 2) == 0, "last result recorded as success");
        if (w) {
            Check(!IsWindowVisible(w), "window still hidden after scheduled export");
            PostMessageW(w, WM_APP_SHOW_, 0, 0);
            Sleep(500);
            Check(IsWindowVisible(w) != 0, "tray 'show' makes the window visible");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabSchedule, 0);
            Shot(w, build + L"\\shot_schedule_after.png");
            Close(w);
            Sleep(1000);
            Check(!IsWindowVisible(w) && !Exited(p, 0), "close hides to tray when schedule is on");
            PostMessageW(w, WM_COMMAND, ID_TRAY_EXIT, 0);
        }
        Check(Exited(p, 10000), "tray exit ends the process");
        set(L"schedEnabled", L"0");
    }

    // 缺少 Edge 的提示
    for (int tray = 0; tray < 2; tray++) {
        Proc p = Launch(wstring(tray ? L"--tray " : L"") + L"--edge C:\\no-such-folder\\msedge.exe");
        HWND w = FindTop(p.pid, kClass, 15000);
        HWND dlg = FindTop(p.pid, L"#32770", 15000);
        Check(dlg && AllText(dlg).find(L"winget install Microsoft.Edge") != wstring::npos,
              tray ? "missing-Edge popup with winget command (--tray)" : "missing-Edge popup with winget command");
        if (dlg) {
            if (!tray) Shot(dlg, build + L"\\shot_noedge.png");
            PostMessageW(dlg, WM_COMMAND, IDOK, 0);
            PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
        }
        Sleep(500);
        if (w && tray) Check(!IsWindowVisible(w), "--tray window stays hidden with popup");
        if (w && !tray) {
            Check(WaitView(w, L"winget install Microsoft.Edge", 10000), "preview explains missing Edge");
            SendMessageW(GetDlgItem(w, ID_TAB), TCM_SETCURFOCUS, kTabPreview, 0);
            Shot(w, build + L"\\shot_preview_noedge.png");
        }
        if (w) Close(w);
        Check(Exited(p, 10000), "process exits");
    }

    for (HANDLE h : g_procs) {
        if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0) TerminateProcess(h, 1);
        CloseHandle(h);
    }
    bool present = false;
    if (hadRun) RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"office-calendar", REG_SZ, oldRun.c_str(),
                                static_cast<DWORD>((oldRun.size() + 1) * sizeof(wchar_t)));
    RunValue(&present);
    Check(present == hadRun, "HKCU Run restored to original state");
    Gdiplus::GdiplusShutdown(token);
    printf("guitest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
