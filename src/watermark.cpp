// 底圖實作
#include "watermark.h"
#include "export.h"
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace oc {

namespace {

const UINT kMaxSide = 16384;
const unsigned long long kMaxPixels = 50ull * 1000 * 1000;

// 成功時回傳 MIME，失敗回傳空字串並設定 err
std::string Decode(const std::string& bytes, std::wstring& err) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    err = L"無法解碼這個圖檔（支援 PNG、JPG、BMP、GIF，系統有解碼器時含 WEBP）";
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return std::string();
    if (FAILED(factory->CreateStream(&stream))) return std::string();
    if (FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data())), static_cast<DWORD>(bytes.size())))) return std::string();
    if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) return std::string();

    GUID container = {};
    if (FAILED(decoder->GetContainerFormat(&container))) return std::string();
    const char* mime = nullptr;
    if (container == GUID_ContainerFormatPng) mime = "image/png";
    else if (container == GUID_ContainerFormatJpeg) mime = "image/jpeg";
    else if (container == GUID_ContainerFormatBmp) mime = "image/bmp";
    else if (container == GUID_ContainerFormatGif) mime = "image/gif";
    else if (container == GUID_ContainerFormatWebp) mime = "image/webp";
    else return std::string();

    UINT w = 0, h = 0;
    if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h) return std::string();
    if (w > kMaxSide || h > kMaxSide || static_cast<unsigned long long>(w) * h > kMaxPixels) {
        err = L"圖片尺寸過大（上限 5000 萬像素、單邊 16384）";
        return std::string();
    }
    if (FAILED(factory->CreateFormatConverter(&converter))) return std::string();
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return std::string();
    // 分段解完整張圖，確認內容沒有損毀
    const UINT rows = 64, stride = w * 4;
    std::vector<BYTE> buffer(static_cast<size_t>(stride) * rows);
    for (UINT y = 0; y < h; y += rows) {
        WICRect rc = { 0, static_cast<INT>(y), static_cast<INT>(w), static_cast<INT>(h - y < rows ? h - y : rows) };
        if (FAILED(converter->CopyPixels(&rc, stride, static_cast<UINT>(buffer.size()), buffer.data()))) return std::string();
    }
    err.clear();
    return mime;
}

}  // namespace

bool LoadImageFile(const std::wstring& path, Watermark& out, std::wstring& err) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) { err = L"找不到圖檔：" + path; return false; }
    if (info.nFileSizeHigh || info.nFileSizeLow > kMaxImageBytes) { err = L"圖檔超過 20 MB"; return false; }
    std::string bytes;
    if (!ReadFileAll(path, bytes, err, kMaxImageBytes)) return false;
    return CheckImage(bytes, out, err);
}

bool CheckImage(const std::string& bytes, Watermark& out, std::wstring& err) {
    if (bytes.empty()) { err = L"圖檔是空的"; return false; }
    if (bytes.size() > kMaxImageBytes) { err = L"圖檔超過 20 MB"; return false; }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::string mime = Decode(bytes, err);
    if (SUCCEEDED(com)) CoUninitialize();
    if (mime.empty()) return false;
    out.bytes = bytes;
    out.mime = mime;
    return true;
}

std::string Base64(const std::string& data) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t n = data.size() - i;
        unsigned v = static_cast<unsigned char>(data[i]) << 16;
        if (n > 1) v |= static_cast<unsigned>(static_cast<unsigned char>(data[i + 1])) << 8;
        if (n > 2) v |= static_cast<unsigned char>(data[i + 2]);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += n > 1 ? table[(v >> 6) & 63] : '=';
        out += n > 2 ? table[v & 63] : '=';
    }
    return out;
}

void ApplyWatermark(std::string& html, const Watermark& wm) {
    const size_t head = html.find("</head>");
    if (head == std::string::npos) return;
    const int opacity = wm.opacity < kOpacityMin ? kOpacityMin : wm.opacity > kOpacityMax ? kOpacityMax : wm.opacity;
    const std::string alpha = std::string("0.") + (opacity < 10 ? "0" : "") + std::to_string(opacity);
    // 只畫在各月份的日期格線內（不含星期列）並留內距，整張圖完整顯示、不裁切；圖檔在 CSS 中只嵌入一次
    std::string css = "<style>\r\n"
        ".grid:not(.wk) { position: relative; z-index: 0; }\r\n"
        ".grid:not(.wk)::before { content: \"\"; position: absolute; inset: 4px 6px; z-index: -1; pointer-events: none; "
        "-webkit-print-color-adjust: exact; print-color-adjust: exact; opacity: " + alpha + "; "
        "background: url(\"data:" + wm.mime + ";base64," + Base64(wm.bytes) + "\") center / "
        + (wm.stretch ? "100% 100%" : "contain") + " no-repeat; }\r\n"
        // 日期後方墊半透明白底並加深灰字，確保底圖上仍清楚易讀
        ".grid div:not(.off):not(.named) { background: rgba(255, 255, 255, .5); }\r\n"
        ".grid div:not(.named) small { color: #37474f; }\r\n"
        "</style>";
    html.insert(head, css);
}

}  // namespace oc
