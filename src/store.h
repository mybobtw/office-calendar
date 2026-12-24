// 資料與設定儲存：與執行檔同主檔名的 UTF-8 XML（XmlLite）
#pragma once
#include <map>
#include <string>
#include "calendar.h"
#include "watermark.h"

namespace oc {

struct Settings {
    std::wstring outDir;
    int year = 0;
    std::wstring wmName;          // 底圖原始檔名；空字串表示未設定
    int wmOpacity = kOpacityDefault;
    bool wmStretch = false;
    int previewMonths = 6;        // 預覽一頁的月數：1、3、6、12
};

inline bool ValidPreviewMonths(int n) { return n == 1 || n == 3 || n == 6 || n == 12; }

struct AppData {
    Settings settings;
    std::map<int, Calendar> calendars;   // 西元年 → 已匯入資料
    std::string wmBytes;                 // 底圖原始內容
};

enum class LoadState {
    Loaded,      // 讀取既有 XML
    New,         // 沒有任何資料
    Migrated,    // 由舊版 settings.ini／csv 轉入
    Corrupt,     // XML 損毀，已改名保留
    Unreadable   // 無法讀取或無法改名：本次不得寫入
};

bool ToXml(const AppData& data, std::string& out, std::wstring& err);
bool FromXml(const std::string& xml, AppData& data, std::wstring& err);

// 執行檔資料夾\<主檔名>.xml；資料夾無法寫入時改用 fallbackDir\<主檔名>.xml
std::wstring ChooseDataPath(const std::wstring& exePath, const std::wstring& fallbackDir, bool& fallback);
// 讀取；XML 不存在時由 legacyDir 的舊資料轉入（舊檔保留）。message 非空時應告知使用者
LoadState LoadData(const std::wstring& path, const std::wstring& legacyDir, AppData& data, std::wstring& message);
bool SaveData(const std::wstring& path, const AppData& data, std::wstring& err);

}  // namespace oc
