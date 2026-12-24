// 程式內預覽實作（C++/WinRT，Windows SDK 內建，無第三方函式庫）
#include "preview.h"
// 本專案以 C++17 編譯，C++/WinRT 標頭會引用 <experimental/coroutine>
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
#pragma warning(push, 0)
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>
#pragma warning(pop)
#include <string.h>
#include <mutex>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")

namespace oc {

namespace {

void Render(const std::string& pdf, unsigned width, bool png, std::vector<std::string>& pages) {
    using namespace winrt;
    using namespace winrt::Windows::Data::Pdf;
    using namespace winrt::Windows::Storage::Streams;

    InMemoryRandomAccessStream input;
    DataWriter writer(input);
    const uint8_t* p = reinterpret_cast<const uint8_t*>(pdf.data());
    writer.WriteBytes(array_view<const uint8_t>(p, p + pdf.size()));
    writer.StoreAsync().get();
    writer.DetachStream();
    input.Seek(0);

    PdfDocument doc = PdfDocument::LoadFromStreamAsync(input).get();
    for (uint32_t i = 0; i < doc.PageCount(); i++) {
        PdfPage page = doc.GetPage(i);
        InMemoryRandomAccessStream output;
        PdfPageRenderOptions options;
        options.DestinationWidth(width);
        using winrt::Windows::Graphics::Imaging::BitmapEncoder;
        options.BitmapEncoderId(png ? BitmapEncoder::PngEncoderId() : BitmapEncoder::BmpEncoderId());
        page.RenderToStreamAsync(output, options).get();

        const uint32_t size = static_cast<uint32_t>(output.Size());
        DataReader reader(output.GetInputStreamAt(0));
        reader.LoadAsync(size).get();
        std::string bytes(size, '\0');
        uint8_t* q = reinterpret_cast<uint8_t*>(&bytes[0]);
        reader.ReadBytes(array_view<uint8_t>(q, q + size));
        pages.push_back(std::move(bytes));
    }
}

}  // namespace

bool RenderPdfPages(const std::string& pdf, unsigned width, unsigned count, std::vector<std::string>& pages, std::wstring& err, bool png) {
    // 預覽與匯出可能同時進行，清除工廠快取時不可有另一個轉換在執行
    static std::mutex mx;
    std::lock_guard<std::mutex> lock(mx);
    pages.clear();
    bool ok = false;
    try {
        winrt::init_apartment();
    } catch (const winrt::hresult_error& e) {
        err = e.message().c_str();
        return false;
    }
    try {
        Render(pdf, width, png, pages);
        ok = pages.size() == count;
        if (!ok) err = L"PDF 頁數不符";
    } catch (const winrt::hresult_error& e) {
        err = e.message().c_str();
    }
    winrt::clear_factory_cache();
    winrt::uninit_apartment();
    return ok;
}

bool DrawBmp(HDC dc, const std::string& bmp, const RECT& area) {
    BITMAPFILEHEADER file;
    BITMAPINFOHEADER info;
    if (bmp.size() < sizeof file + sizeof info) return false;
    memcpy(&file, bmp.data(), sizeof file);
    memcpy(&info, bmp.data() + sizeof file, sizeof info);
    const int w = info.biWidth, h = info.biHeight < 0 ? -info.biHeight : info.biHeight;
    if (file.bfType != 0x4D42 || w <= 0 || h <= 0 || w > 8192 || h > 8192 || (info.biBitCount != 24 && info.biBitCount != 32)) return false;
    const size_t stride = (static_cast<size_t>(w) * info.biBitCount + 31) / 32 * 4;
    if (file.bfOffBits > bmp.size() || bmp.size() - file.bfOffBits < stride * static_cast<size_t>(h)) return false;

    const int aw = area.right - area.left, ah = area.bottom - area.top;
    if (aw <= 0 || ah <= 0) return false;
    int dw = aw, dh = MulDiv(aw, h, w);
    if (dh > ah) { dh = ah; dw = MulDiv(ah, w, h); }
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    return StretchDIBits(dc, area.left + (aw - dw) / 2, area.top + (ah - dh) / 2, dw, dh, 0, 0, w, h,
                         bmp.data() + file.bfOffBits, reinterpret_cast<const BITMAPINFO*>(bmp.data() + sizeof file),
                         DIB_RGB_COLORS, SRCCOPY) > 0;
}

}  // namespace oc
