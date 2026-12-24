// 介面外觀：DPI 縮放、字型、色彩、雙緩衝、圓角面板與自繪控制項
#pragma once
#include <windows.h>
#include <vector>

namespace ui {

const COLORREF kBg = RGB(243, 246, 250), kCard = RGB(255, 255, 255), kLine = RGB(221, 227, 234),
               kText = RGB(31, 58, 95), kAccent = RGB(0, 120, 215),
               kDisabledFace = RGB(214, 219, 224), kDisabledText = RGB(120, 128, 136);
const COLORREF kTabColor[5] = { RGB(194, 24, 91), RGB(46, 125, 50), RGB(31, 58, 95), RGB(123, 31, 162), RGB(176, 76, 0) };

void Startup();    // 啟動 GDI+
void Shutdown();

// 以 96 DPI 為基準的尺寸換算成目前 DPI
int S(int v);
// 重建字型，並替 top 底下使用舊字型的控制項換上新字型
void SetDpi(int dpi, HWND top);
HFONT BaseFont();       // 14
HFONT HeadingFont();    // 16 粗體
HFONT KeyFont();        // 18 粗體
HFONT TitleFont();      // 20 粗體
HFONT BoldFont();       // 14 粗體：按鈕與頁籤文字

// 雙緩衝：在 dc() 上以 (0, 0) 起算繪製，解構時貼回 target 的 (x, y)
class Buffer {
public:
    Buffer(HDC target, int x, int y, int w, int h);
    ~Buffer();
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    HDC dc() const { return dc_; }

private:
    HDC target_, dc_;
    HBITMAP bm_;
    HGDIOBJ old_;
    int x_, y_, w_, h_;
};

// 反鋸齒圓角面板；radius 與 width 為實際像素，line 為 CLR_INVALID 時不畫框線
void Panel(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF line = CLR_INVALID, int width = 1);

// 將 PNG 資源（RCDATA）以高品質縮放畫到 r
void DrawPng(HDC dc, HINSTANCE inst, int id, const RECT& r);

enum class Kind { Text, Button, Combo, Tab };
// 接手控制項的繪製；color 為按鈕底色
void Subclass(HWND h, Kind kind, COLORREF color = 0);
// 處理主視窗的 WM_DRAWITEM（按鈕、下拉欄位、下拉項目與清單項目）
void DrawItem(const DRAWITEMSTRUCT* d);
void MeasureItem(MEASUREITEMSTRUCT* m);
// 依目前 DPI 設定下拉選單的欄位與項目高度，height 為欄位總高（96 DPI）
void SizeCombo(HWND combo, int height);
// 自繪清單方塊：追蹤滑鼠所在項目、按下與放開時重畫，並可用滑鼠拖曳項目排序。
// 放開時若順序有變，傳送 dropMessage（wParam 原索引、lParam 新索引）給上層視窗，清單內容由上層更新。
void TrackList(HWND list, UINT dropMessage);
// 縮圖格狀清單：支援與清單方塊相同的 LB_ 訊息與 LBN_SELCHANGE，拖曳排序同 TrackList。
// 項目文字為「月份　檔名」。視窗類別需先以 RegisterGrid 註冊。
extern const wchar_t* const kGridClass;
void RegisterGrid(HINSTANCE inst);
// 設定各項目的縮圖（預乘 alpha 的 32 位元 DIB，由呼叫端擁有）；須在加入項目之後呼叫
void SetThumbnails(HWND grid, const std::vector<HBITMAP>& images);
// 鎖定時不可拖曳，進行中的拖曳取消
void LockDrag(bool locked);

}  // namespace ui
