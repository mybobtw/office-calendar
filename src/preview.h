// 程式內預覽：以 Windows 內建的 Windows.Data.Pdf 將 PDF 頁面轉成點陣圖並繪製
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace oc {

// 將 PDF 各頁轉為 BMP（png 為 true 時為 PNG）檔案內容（寬度 width 像素），頁數須等於 count。
// 須在未初始化為 STA 的執行緒呼叫；同一時間只執行一個。
bool RenderPdfPages(const std::string& pdf, unsigned width, unsigned count, std::vector<std::string>& pages, std::wstring& err, bool png = false);
// 在 area 內依原比例置中繪製 BMP
bool DrawBmp(HDC dc, const std::string& bmp, const RECT& area);

}  // namespace oc
