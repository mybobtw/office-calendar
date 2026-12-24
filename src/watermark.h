// 年曆底圖（浮水印）：以 Windows 內建 WIC 驗證圖檔，並加到 HTML
#pragma once
#include <string>

namespace oc {

const size_t kMaxImageBytes = 20 * 1024 * 1024;
const int kOpacityMin = 5, kOpacityMax = 60, kOpacityDefault = 15;

struct Watermark {
    std::string bytes;            // 原始圖檔內容
    std::string mime;             // 依內容判定
    int opacity = kOpacityDefault;
    bool stretch = false;         // false 置中（維持比例）、true 拉伸填滿；兩者都完整顯示整張圖
};

// 讀取並實際解碼圖檔（PNG/JPEG/BMP/GIF，系統有解碼器時含 WEBP）
bool LoadImageFile(const std::wstring& path, Watermark& out, std::wstring& err);
// 驗證記憶體中的圖檔內容
bool CheckImage(const std::string& bytes, Watermark& out, std::wstring& err);
std::string Base64(const std::string& data);
// 在 </head> 前插入底圖樣式（資料內嵌於檔案）
void ApplyWatermark(std::string& html, const Watermark& wm);

}  // namespace oc
