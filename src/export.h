// 檔案寫入、CSV 保存、尋找 Edge、匯出 HTML／PDF／PNG
#pragma once
#include <string>
#include <vector>
#include "calendar.h"

namespace oc {

enum ExportCode { kExportOk = 0, kExportBadCsv = 2, kExportPdfFail = 3, kExportHtmlFail = 4, kExportPngFail = 5 };

std::wstring Win32Message(unsigned long code);
bool FileExists(const std::wstring& path);
bool ReadFileAll(const std::wstring& path, std::string& out, std::wstring& err, size_t maxBytes = 16 * 1024 * 1024);
bool AtomicWrite(const std::wstring& path, const std::string& bytes, std::wstring& err);

std::wstring DataDir();                                   // %APPDATA%\office-calendar（自動建立）
bool LoadCalendar(const std::wstring& csvPath, Calendar& cal, std::wstring& err);

std::wstring FindEdge(const std::wstring& overridePath);  // 找不到回傳空字串
bool ExportPdf(const std::wstring& edge, const std::string& html, const std::wstring& pdfPath, std::wstring& err);

// 一次匯出的逐項結果
struct ExportReport {
    std::vector<std::wstring> written;   // 已寫出的檔案完整路徑
    std::vector<std::wstring> failed;    // 各格式的失敗原因
    std::wstring warning;
};

// 檔名主體指不含副檔名的完整路徑
std::wstring DefaultName(int year);   // <民國年>年行事曆
// outDir 下的預設檔名主體；outDir 無效時回傳 false
bool DefaultStem(int year, const std::wstring& outDir, std::wstring& stem);
// ExportAll 會寫出的檔案完整路徑
std::vector<std::wstring> ExportTargets(const std::wstring& stem, bool html, bool pdf, bool png);

// 將行事曆匯出為 stem 加上副檔名，回傳 ExportCode；message 為結果說明。
// PNG 為兩個檔案（_1、_2）；PDF 失敗或找不到 Edge 回傳 kExportPdfFail，只有 PNG 失敗回傳 kExportPngFail。
int ExportAll(const Calendar& cal, const std::wstring& stem, bool html, bool pdf, bool png,
              const std::wstring& edgeOverride, std::wstring& message, const Watermark* wm = nullptr, ExportReport* report = nullptr);

}  // namespace oc
