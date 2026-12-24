// 建置工具：以 Windows 內建 WIC 讀取標誌圖檔（src\logo.webp），產生多尺寸圖示 app.ico
// 用法：make_ico <圖檔> <app.ico> <預覽資料夾>
// 維持長寬比，不足的部分以透明補成正方形；縮小時使用高品質三次插值。
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

// 讀取圖檔並置中放到透明正方形（預乘 alpha，避免縮小時邊緣雜色）
static bool LoadSquare(IWICImagingFactory* factory, const wchar_t* path, std::vector<BYTE>& pixels, UINT& side) {
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT w = 0, h = 0;
    if (FAILED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))
        || FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
        || FAILED(converter->GetSize(&w, &h)) || !w || !h || w > 4096 || h > 4096) return false;
    std::vector<BYTE> source(static_cast<size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(source.size()), source.data()))) return false;
    side = w > h ? w : h;
    pixels.assign(static_cast<size_t>(side) * side * 4, 0);
    const size_t left = (side - w) / 2, top = (side - h) / 2;
    for (UINT y = 0; y < h; y++)
        memcpy(&pixels[((top + y) * side + left) * 4], &source[static_cast<size_t>(y) * w * 4], static_cast<size_t>(w) * 4);
    return true;
}

// 縮成 size x size 並編成 PNG
static bool Render(IWICImagingFactory* factory, std::vector<BYTE>& square, UINT side, UINT size, std::vector<BYTE>& out) {
    ComPtr<IWICBitmap> source;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(factory->CreateBitmapFromMemory(side, side, GUID_WICPixelFormat32bppPBGRA, side * 4, static_cast<UINT>(square.size()), square.data(), &source))
        || FAILED(factory->CreateBitmapScaler(&scaler))
        || FAILED(scaler->Initialize(source.Get(), size, size, WICBitmapInterpolationModeHighQualityCubic))
        || FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
        || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))
        || FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        || FAILED(encoder->CreateNewFrame(&frame, nullptr))
        || FAILED(frame->Initialize(nullptr))
        || FAILED(frame->SetSize(size, size))
        || FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat32bppBGRA
        || FAILED(frame->WriteSource(converter.Get(), nullptr))
        || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;
    STATSTG stat = {};
    LARGE_INTEGER zero = {};
    ULONG got = 0;
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
    out.resize(stat.cbSize.LowPart);
    return SUCCEEDED(stream->Read(out.data(), stat.cbSize.LowPart, &got)) && got == stat.cbSize.LowPart;
}

static bool WriteAll(const std::wstring& path, const std::vector<BYTE>& bytes) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
    const bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    fclose(f);
    return ok;
}

static void Put16(std::vector<BYTE>& v, unsigned x) { v.push_back(static_cast<BYTE>(x)); v.push_back(static_cast<BYTE>(x >> 8)); }
static void Put32(std::vector<BYTE>& v, unsigned x) { Put16(v, x & 0xFFFF); Put16(v, x >> 16); }

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) { fprintf(stderr, "usage: make_ico <image> <ico> <previewDir>\n"); return 2; }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return 1;
    std::vector<BYTE> square;
    UINT side = 0;
    if (!LoadSquare(factory.Get(), argv[1], square, side)) { fprintf(stderr, "cannot decode image (WEBP needs the system codec)\n"); return 1; }

    const UINT sizes[] = { 16, 20, 24, 32, 40, 48, 64, 128, 256 };
    const int count = static_cast<int>(sizeof sizes / sizeof sizes[0]);
    std::vector<std::vector<BYTE>> images(count);
    for (int i = 0; i < count; i++) {
        const std::wstring preview = std::wstring(argv[3]) + L"\\icon_" + std::to_wstring(sizes[i]) + L".png";
        if (!Render(factory.Get(), square, side, sizes[i], images[i]) || !WriteAll(preview, images[i])) { fprintf(stderr, "render failed\n"); return 1; }
    }

    std::vector<BYTE> ico;
    Put16(ico, 0); Put16(ico, 1); Put16(ico, count);
    unsigned offset = 6 + 16 * count;
    for (int i = 0; i < count; i++) {
        const BYTE dim = static_cast<BYTE>(sizes[i] >= 256 ? 0 : sizes[i]);
        ico.push_back(dim); ico.push_back(dim); ico.push_back(0); ico.push_back(0);
        Put16(ico, 1); Put16(ico, 32);
        Put32(ico, static_cast<unsigned>(images[i].size()));
        Put32(ico, offset);
        offset += static_cast<unsigned>(images[i].size());
    }
    for (const auto& img : images) ico.insert(ico.end(), img.begin(), img.end());
    if (!WriteAll(argv[2], ico)) { fprintf(stderr, "cannot write ico\n"); return 1; }
    printf("icon written: %zu bytes, %d sizes\n", ico.size(), count);
    return 0;
}
