// 匯出相關實作
#include "export.h"
#include "preview.h"
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "advapi32.lib")

namespace oc {

std::wstring Win32Message(unsigned long code) {
    wchar_t* p = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<LPWSTR>(&p), 0, nullptr);
    std::wstring s = p ? p : L"";
    if (p) LocalFree(p);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
    return s + L"（錯誤碼 " + std::to_wstring(code) + L"）";
}

bool FileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadFileAll(const std::wstring& path, std::string& out, std::wstring& err, size_t maxBytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = L"無法開啟檔案：" + Win32Message(GetLastError()); return false; }
    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(h, &size) || static_cast<unsigned long long>(size.QuadPart) > maxBytes) { CloseHandle(h); err = L"檔案過大或無法讀取"; return false; }
    out.assign(static_cast<size_t>(size.QuadPart), '\0');
    DWORD got = 0;
    bool ok = out.empty() || (ReadFile(h, &out[0], static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    DWORD e = GetLastError();
    CloseHandle(h);
    if (!ok) err = L"讀取檔案失敗：" + Win32Message(e);
    return ok;
}

static std::wstring ReplaceError(const std::wstring& path, DWORD e) {
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED || e == ERROR_USER_MAPPED_FILE)
        return L"無法覆寫「" + path + L"」：檔案使用中或沒有權限，請先關閉開啟該檔案的程式（例如 PDF 檢視器）再試";
    return L"無法寫入「" + path + L"」：" + Win32Message(e);
}

bool AtomicWrite(const std::wstring& path, const std::string& bytes, std::wstring& err) {
    std::wstring tmp = path + L".tmp" + std::to_wstring(GetCurrentProcessId());
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = ReplaceError(path, GetLastError()); return false; }
    DWORD put = 0;
    bool ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) && put == bytes.size() && FlushFileBuffers(h);
    DWORD e = GetLastError();
    CloseHandle(h);
    if (ok) {
        ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (!ok) e = GetLastError();
    }
    if (!ok) { DeleteFileW(tmp.c_str()); err = ReplaceError(path, e); }
    return ok;
}

static std::wstring EnvVar(const wchar_t* name) {
    wchar_t b[1024];
    DWORD n = GetEnvironmentVariableW(name, b, 1024);
    return (n > 0 && n < 1024) ? std::wstring(b, n) : std::wstring();
}

std::wstring DataDir() {
    std::wstring base = EnvVar(L"APPDATA");
    if (base.empty()) return std::wstring();
    std::wstring dir = base + L"\\office-calendar";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool LoadCalendar(const std::wstring& csvPath, Calendar& cal, std::wstring& err) {
    std::string bytes;
    return ReadFileAll(csvPath, bytes, err) && ParseCsv(bytes, cal, err);
}

// ================= Edge 與 PDF =================
static std::wstring AppPath(HKEY root) {
    wchar_t b[1024];
    DWORD size = sizeof b;
    if (RegGetValueW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\msedge.exe", nullptr,
                     RRF_RT_REG_SZ, nullptr, b, &size) != ERROR_SUCCESS) return std::wstring();
    std::wstring s = b;
    if (s.size() > 2 && s.front() == L'"' && s.back() == L'"') s = s.substr(1, s.size() - 2);
    return s;
}

std::wstring FindEdge(const std::wstring& overridePath) {
    if (!overridePath.empty()) return FileExists(overridePath) ? overridePath : std::wstring();
    for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER }) {
        std::wstring p = AppPath(root);
        if (!p.empty() && FileExists(p)) return p;
    }
    for (const wchar_t* v : { L"ProgramFiles(x86)", L"ProgramFiles" }) {
        std::wstring base = EnvVar(v);
        if (base.empty()) continue;
        std::wstring p = base + L"\\Microsoft\\Edge\\Application\\msedge.exe";
        if (FileExists(p)) return p;
    }
    return std::wstring();
}

// 遞迴刪除暫存資料夾（不跟隨重新剖析點）
static void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            std::wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(p.c_str());
                else RemoveTree(p);
            } else {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p.c_str());
            }
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    RemoveDirectoryW(dir.c_str());
}

// 檔案已寫完（沒有其他程式開著寫入）且開頭為 %PDF-
static bool IsFinishedPdf(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char head[5] = {};
    DWORD got = 0;
    bool ok = ReadFile(h, head, 5, &got, nullptr) && got == 5 && memcmp(head, "%PDF-", 5) == 0;
    CloseHandle(h);
    return ok;
}

static bool RunEdge(const std::wstring& edge, const std::wstring& tmp, std::wstring& err) {
    std::wstring page = tmp + L"\\in.html", out = tmp + L"\\out.pdf";
    wchar_t url[4096];
    DWORD n = 4096;
    if (FAILED(UrlCreateFromPathW(page.c_str(), url, &n, 0))) { err = L"無法建立檔案網址"; return false; }
    std::wstring cmd = L"\"" + edge + L"\" --headless --disable-gpu --no-first-run --disable-extensions"
                       L" --disable-background-networking --disable-component-update --disable-sync --no-pdf-header-footer"
                       L" \"--user-data-dir=" + tmp + L"\\profile\" \"--print-to-pdf=" + out + L"\" \"" + url + L"\"";

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) { err = L"無法建立工作物件：" + Win32Message(GetLastError()); return false; }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    bool ok = SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li) != 0
              && CreateProcessW(edge.c_str(), buf.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, tmp.c_str(), &si, &pi) != 0;
    if (ok) {
        if (!AssignProcessToJobObject(job, pi.hProcess)) {
            ok = false;
            err = L"無法控管 Edge 行程：" + Win32Message(GetLastError());
            TerminateProcess(pi.hProcess, 1);
        } else {
            ResumeThread(pi.hThread);
            WaitForSingleObject(pi.hProcess, 60000);
            bool done = false;
            for (int i = 0; i < 100 && !done; i++) {      // 啟動程式可能先結束，再輪詢 10 秒
                done = IsFinishedPdf(out);
                if (!done) Sleep(100);
            }
            if (!done) { ok = false; err = L"Edge 沒有產生 PDF（逾時或失敗）"; }
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        err = L"無法啟動 Edge：" + Win32Message(GetLastError());
    }
    CloseHandle(job);   // 結束所有殘留的 Edge 子行程
    return ok;
}

bool ExportPdf(const std::wstring& edge, const std::string& html, const std::wstring& pdfPath, std::wstring& err) {
    static volatile LONG counter = 0;
    wchar_t base[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, base);
    if (!n || n > MAX_PATH) { err = L"無法取得暫存資料夾"; return false; }
    std::wstring tmp = std::wstring(base) + L"office-calendar_" + std::to_wstring(GetCurrentProcessId()) + L"_"
                       + std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(InterlockedIncrement(&counter));
    if (!CreateDirectoryW(tmp.c_str(), nullptr)) { err = L"無法建立暫存資料夾：" + Win32Message(GetLastError()); return false; }

    bool ok = AtomicWrite(tmp + L"\\in.html", html, err) && RunEdge(edge, tmp, err);
    if (ok) {
        // 先複製到目標資料夾的暫存檔，成功後才取代原檔
        std::wstring part = pdfPath + L".tmp" + std::to_wstring(GetCurrentProcessId());
        ok = CopyFileW((tmp + L"\\out.pdf").c_str(), part.c_str(), FALSE) != 0;
        if (ok) ok = MoveFileExW(part.c_str(), pdfPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (!ok) {
            DWORD e = GetLastError();
            DeleteFileW(part.c_str());
            err = ReplaceError(pdfPath, e);
        }
    }
    for (int i = 0; i < 20; i++) {
        RemoveTree(tmp);
        if (GetFileAttributesW(tmp.c_str()) == INVALID_FILE_ATTRIBUTES) break;
        Sleep(200);
    }
    return ok;
}

static std::wstring TempFile(const wchar_t* suffix) {
    static volatile LONG counter = 0;
    wchar_t base[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, base);
    if (!n || n > MAX_PATH) return std::wstring();
    return std::wstring(base) + L"office-calendar_png_" + std::to_wstring(GetCurrentProcessId()) + L"_"
           + std::to_wstring(InterlockedIncrement(&counter)) + suffix;
}

// 由 PDF 兩頁轉出 <stem>_1.png、<stem>_2.png（A4 橫向 200 dpi）；兩頁都轉成功才寫檔
static bool WritePngs(const std::wstring& pdfPath, const std::wstring& stem, std::vector<std::wstring>& written, std::wstring& err) {
    std::string pdf;
    std::vector<std::string> pages;
    if (!ReadFileAll(pdfPath, pdf, err, 256 * 1024 * 1024) || !RenderPdfPages(pdf, 2339, 2, pages, err, true)) return false;
    for (size_t i = 0; i < pages.size(); i++) {
        const std::wstring path = stem + L"_" + std::to_wstring(i + 1) + L".png";
        if (!AtomicWrite(path, pages[i], err)) return false;
        written.push_back(path);
    }
    return true;
}

// 匯出資料夾的完整路徑（結尾不含反斜線）與檔名主體
static bool ExportStem(int year, const std::wstring& outDir, std::wstring& dir, std::wstring& stem) {
    dir.assign(32768, L'\0');
    DWORD n = GetFullPathNameW(outDir.c_str(), static_cast<DWORD>(dir.size()), &dir[0], nullptr);
    if (!n || n >= dir.size()) return false;
    dir.resize(n);
    while (!dir.empty() && dir.back() == L'\\') dir.pop_back();
    stem = dir + L"\\" + std::to_wstring(year - 1911) + L"年行事曆";
    return true;
}

std::vector<std::wstring> ExportTargets(int year, const std::wstring& outDir, bool html, bool pdf, bool png) {
    std::vector<std::wstring> paths;
    std::wstring dir, stem;
    if (!ExportStem(year, outDir, dir, stem)) return paths;
    if (html) paths.push_back(stem + L".html");
    if (pdf) paths.push_back(stem + L".pdf");
    if (png) {
        paths.push_back(stem + L"_1.png");
        paths.push_back(stem + L"_2.png");
    }
    return paths;
}

int ExportAll(const Calendar& cal, const std::wstring& outDir, bool html, bool pdf, bool png,
              const std::wstring& edgeOverride, std::wstring& message, const Watermark* wm, ExportReport* report) {
    ExportReport local;
    ExportReport& out = report ? *report : local;
    std::string page;
    std::wstring warning, err;
    if (!RenderHtml(cal, page, warning, err, wm)) { message = err; return kExportHtmlFail; }

    std::wstring dir, stem;
    if (!ExportStem(cal.year, outDir, dir, stem)) { message = L"匯出資料夾路徑無效"; return kExportHtmlFail; }
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    out.warning = warning;

    message.clear();
    if (html) {
        if (!AtomicWrite(stem + L".html", page, err)) {
            message = L"HTML 匯出失敗：" + err;
            out.failed.push_back(message);
            return kExportHtmlFail;
        }
        out.written.push_back(stem + L".html");
        message = L"已匯出 " + stem + L".html";
    }
    int code = kExportOk;
    const auto append = [&message](const std::wstring& text) {
        if (!message.empty()) message += L"；";
        message += text;
    };
    if (pdf || png) {
        const std::wstring edge = FindEdge(edgeOverride);
        if (edge.empty()) {
            const wchar_t* formats = pdf && png ? L"PDF、PNG" : pdf ? L"PDF" : L"PNG";
            out.failed.push_back(std::wstring(formats) + L" 匯出失敗：找不到 Microsoft Edge，請執行 winget install Microsoft.Edge");
            append(out.failed.back());
            code = kExportPdfFail;
        } else {
            bool havePdf = false;
            if (pdf) {
                havePdf = ExportPdf(edge, page, stem + L".pdf", err);
                if (!havePdf) code = kExportPdfFail;
                if (havePdf) out.written.push_back(stem + L".pdf");
                else out.failed.push_back(L"PDF 匯出失敗：" + err);
                append(havePdf ? L"已匯出 " + stem + L".pdf" : out.failed.back());
            }
            if (png) {
                // 有剛匯出的 PDF 就直接轉換，否則先產生暫存 PDF
                const std::wstring temp = havePdf ? std::wstring() : TempFile(L".pdf");
                const std::wstring source = havePdf ? stem + L".pdf" : temp;
                const bool ok = (havePdf || ExportPdf(edge, page, temp, err)) && WritePngs(source, stem, out.written, err);
                if (!temp.empty()) DeleteFileW(temp.c_str());
                if (!ok) out.failed.push_back(L"PNG 匯出失敗：" + err);
                append(ok ? L"已匯出 " + stem + L"_1.png、_2.png" : out.failed.back());
                if (!ok && code == kExportOk) code = kExportPngFail;
            }
        }
    }
    if (!warning.empty()) message += L"（" + warning + L"）";
    return code;
}

}  // namespace oc
