// 年曆底圖（浮水印）：以 Windows 內建 WIC 驗證圖檔，並加到 HTML
#pragma once
#include <string>
#include <vector>

struct HBITMAP__;

namespace oc {

const size_t kMaxImageBytes = 20 * 1024 * 1024;        // 單張上限
const size_t kMaxTotalImageBytes = 60 * 1024 * 1024;   // 全部合計上限
const size_t kMaxImages = 12;
const int kOpacityMin = 5, kOpacityMax = 60, kOpacityDefault = 15;

struct WmImage {
    std::wstring name;            // 原始檔名
    std::string bytes;            // 原始圖檔內容
    std::string mime;             // 依內容判定
};

struct Watermark {
    std::vector<WmImage> images;  // 依月份順序；第 m 個月用第 (m-1) % 張數 張，重覆填滿 12 個月
    int opacity = kOpacityDefault;
    bool stretch = false;         // false 置中（維持比例）、true 拉伸填滿；兩者都完整顯示整張圖
};

// 可匯入的張數：12 的因數，或 0（不加底圖）
inline bool AllowedCount(size_t n) { return n == 0 || (n <= kMaxImages && kMaxImages % n == 0); }
// 第 index 張（0 起）在共 count 張時涵蓋的月份，例如「奇數月」「1、5、9 月」
std::wstring MonthsLabel(size_t index, size_t count);
// 讀取並實際解碼圖檔（PNG/JPEG/BMP/GIF，系統有解碼器時含 WEBP）；失敗時 out 不變
bool LoadImageFile(const std::wstring& path, WmImage& out, std::wstring& err);
// 驗證 image.bytes 並填入 image.mime
bool CheckImage(WmImage& image, std::wstring& err);
// 讀取圖檔並加到清單末端，檢查張數與合計大小；失敗時清單不變
bool AddImage(std::vector<WmImage>& images, const std::wstring& path, std::wstring& err);
// 解碼並等比例縮放到 maxW×maxH 內，回傳預乘 alpha 的 32 位元 DIB（呼叫端刪除）；失敗回傳空指標
HBITMAP__* MakeThumbnail(const std::string& bytes, unsigned maxW, unsigned maxH);
std::string Base64(const std::string& data);
// 在 </head> 前插入底圖樣式（資料內嵌於檔案）；monthsPerPage 須與版面一致
void ApplyWatermark(std::string& html, const Watermark& wm, int monthsPerPage = 6);

}  // namespace oc
