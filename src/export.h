// 檔案寫入、CSV 保存、尋找 Edge、匯出 HTML／PDF
#pragma once
#include <string>
#include <vector>
#include "calendar.h"

namespace oc {

enum ExportCode { kExportOk = 0, kExportBadCsv = 2, kExportPdfFail = 3, kExportHtmlFail = 4 };

std::wstring Win32Message(unsigned long code);
bool FileExists(const std::wstring& path);
bool ReadFileAll(const std::wstring& path, std::string& out, std::wstring& err);
bool AtomicWrite(const std::wstring& path, const std::string& bytes, std::wstring& err);

std::wstring DataDir();                                   // %APPDATA%\office-calendar（自動建立）
std::wstring StoredCsvPath(int year);                     // csv\<year>.csv
std::vector<int> StoredYears();
bool LoadCalendar(const std::wstring& csvPath, Calendar& cal, std::wstring& err);

std::wstring FindEdge(const std::wstring& overridePath);  // 找不到回傳空字串
bool ExportPdf(const std::wstring& edge, const std::string& html, const std::wstring& pdfPath, std::wstring& err);

// 將行事曆匯出到 outDir，回傳 ExportCode；message 為結果說明
int ExportAll(const Calendar& cal, const std::wstring& outDir, bool html, bool pdf,
              const std::wstring& edgeOverride, std::wstring& message);

}  // namespace oc
