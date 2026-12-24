// 資料與設定儲存：與執行檔同主檔名的 UTF-8 XML（XmlLite）
#pragma once
#include <map>
#include <string>
#include <vector>
#include "calendar.h"
#include "watermark.h"

namespace oc {

struct Settings {
    std::wstring outDir;
    int year = 0;
    int wmOpacity = kOpacityDefault;
    bool wmStretch = false;
    bool wmList = false;          // 底圖以清單顯示；預設為縮圖
    int previewMonths = 6;        // 預覽一頁的月數：1、3、6、12
};

inline bool ValidPreviewMonths(int n) { return n == 1 || n == 3 || n == 6 || n == 12; }

struct AppData {
    Settings settings;
    std::map<int, Calendar> calendars;   // 西元年 → 已匯入資料
    std::vector<WmImage> wmImages;       // 底圖（依月份順序）；mime 於使用前驗證時填入
};

enum class LoadState {
    Loaded,      // 讀取既有 XML
    New,         // 沒有任何資料
    Corrupt,     // XML 損毀，已改名保留
    Unreadable   // 無法讀取或無法改名：本次不得寫入
};

bool ToXml(const AppData& data, std::string& out, std::wstring& err);
bool FromXml(const std::string& xml, AppData& data, std::wstring& err);

// 執行檔資料夾\<主檔名>.xml；資料夾無法寫入時改用 fallbackDir\<主檔名>.xml
std::wstring ChooseDataPath(const std::wstring& exePath, const std::wstring& fallbackDir, bool& fallback);
// 讀取；XML 不存在時為空白資料。message 非空時應告知使用者
LoadState LoadData(const std::wstring& path, AppData& data, std::wstring& message);
bool SaveData(const std::wstring& path, const AppData& data, std::wstring& err);

}  // namespace oc
