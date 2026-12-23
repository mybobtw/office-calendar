// 建置工具：解析 book.svg，以 GDI+ 繪製多尺寸圖示並寫成 app.ico
// 用法：make_ico <book.svg> <app.ico> <預覽資料夾>
// 僅支援絕對座標的 M/H/V/C/Z 路徑指令，其他一律失敗。
#include <windows.h>
#include <objidl.h>
#include <algorithm>
using std::min;
using std::max;
#pragma warning(push)
#pragma warning(disable: 4458 6385 6386 6387 6101 28251 28252 28253)
#include <gdiplus.h>
#pragma warning(pop)
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")

struct Cmd { char op; float v[6]; };
struct Shape { std::vector<Cmd> cmds; std::string fill, stroke; };

static std::string Attr(const std::string& tag, const char* name) {
    std::string key = std::string(" ") + name + "=\"";
    size_t a = tag.find(key);
    if (a == std::string::npos) return std::string();
    a += key.size();
    size_t b = tag.find('"', a);
    return b == std::string::npos ? std::string() : tag.substr(a, b - a);
}

static bool ParsePath(const std::string& d, std::vector<Cmd>& out) {
    const char* p = d.c_str();
    char op = 0;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (!*p) break;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
            op = *p++;
            if (op == 'Z') { out.push_back({ 'Z', {} }); op = 0; continue; }
        }
        int n = op == 'M' ? 2 : op == 'H' || op == 'V' ? 1 : op == 'C' ? 6 : 0;
        if (!n) { fprintf(stderr, "unsupported path command: %c\n", op ? op : *p); return false; }
        Cmd c = { op, {} };
        for (int i = 0; i < n; i++) {
            while (*p == ' ' || *p == ',') p++;
            char* end = nullptr;
            c.v[i] = strtof(p, &end);
            if (end == p) { fprintf(stderr, "bad number in path\n"); return false; }
            p = end;
        }
        out.push_back(c);
        if (op == 'M') op = 0;   // 不支援 M 之後的隱含直線
    }
    return !out.empty();
}

static Gdiplus::Color ParseColor(const std::string& s) {
    unsigned v = static_cast<unsigned>(strtoul(s.c_str() + 1, nullptr, 16));
    if (s.size() == 4) v = ((v >> 8) * 0x11) << 16 | (((v >> 4) & 15) * 0x11) << 8 | (v & 15) * 0x11;
    return Gdiplus::Color(255, static_cast<BYTE>(v >> 16), static_cast<BYTE>(v >> 8), static_cast<BYTE>(v));
}

static void Build(const Shape& s, Gdiplus::GraphicsPath& path) {
    Gdiplus::PointF cur(0, 0), start(0, 0);
    for (const Cmd& c : s.cmds) {
        Gdiplus::PointF next = cur;
        switch (c.op) {
        case 'M': path.StartFigure(); next = start = Gdiplus::PointF(c.v[0], c.v[1]); break;
        case 'H': next.X = c.v[0]; path.AddLine(cur, next); break;
        case 'V': next.Y = c.v[0]; path.AddLine(cur, next); break;
        case 'C':
            next = Gdiplus::PointF(c.v[4], c.v[5]);
            path.AddBezier(cur, Gdiplus::PointF(c.v[0], c.v[1]), Gdiplus::PointF(c.v[2], c.v[3]), next);
            break;
        case 'Z': path.CloseFigure(); next = start; break;
        }
        cur = next;
    }
}

static bool PngEncoder(CLSID& id) {
    UINT n = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&n, &size);
    std::vector<BYTE> buf(size);
    Gdiplus::ImageCodecInfo* info = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(n, size, info);
    for (UINT i = 0; i < n; i++)
        if (!wcscmp(info[i].MimeType, L"image/png")) { id = info[i].Clsid; return true; }
    return false;
}

static bool Render(const std::vector<Shape>& shapes, int size, const CLSID& png, std::vector<BYTE>& out, const std::wstring& preview) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        float scale = static_cast<float>(size) / 48.0f;
        g.ScaleTransform(scale, scale);
        for (const Shape& s : shapes) {
            Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
            Build(s, path);
            if (!s.fill.empty()) { Gdiplus::SolidBrush b(ParseColor(s.fill)); g.FillPath(&b, &path); }
            Gdiplus::Pen pen(ParseColor(s.stroke), 4.0f);
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            g.DrawPath(&pen, &path);
        }
    }
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st))) return false;
    bool ok = bmp.Save(st, &png) == Gdiplus::Ok && bmp.Save(preview.c_str(), &png) == Gdiplus::Ok;
    STATSTG stat = {};
    if (ok && SUCCEEDED(st->Stat(&stat, STATFLAG_NONAME))) {
        out.resize(stat.cbSize.LowPart);
        LARGE_INTEGER zero = {};
        ULONG got = 0;
        st->Seek(zero, STREAM_SEEK_SET, nullptr);
        ok = SUCCEEDED(st->Read(out.data(), stat.cbSize.LowPart, &got)) && got == stat.cbSize.LowPart;
    }
    st->Release();
    return ok;
}

static void Put16(std::vector<BYTE>& v, unsigned x) { v.push_back(static_cast<BYTE>(x)); v.push_back(static_cast<BYTE>(x >> 8)); }
static void Put32(std::vector<BYTE>& v, unsigned x) { Put16(v, x & 0xFFFF); Put16(v, x >> 16); }

int wmain(int argc, wchar_t** argv) {
    if (argc != 4) { fprintf(stderr, "usage: make_ico <svg> <ico> <previewDir>\n"); return 2; }
    FILE* f = nullptr;
    if (_wfopen_s(&f, argv[1], L"rb") || !f) { fprintf(stderr, "cannot open svg\n"); return 1; }
    std::string svg;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) svg.append(b, n);
    fclose(f);

    std::vector<Shape> shapes;
    for (size_t a = svg.find("<path "); a != std::string::npos; a = svg.find("<path ", a + 1)) {
        std::string tag = svg.substr(a, svg.find('>', a) - a);
        Shape s;
        s.fill = Attr(tag, "fill");
        s.stroke = Attr(tag, "stroke");
        if (s.stroke.empty() || s.stroke[0] != '#' || (!s.fill.empty() && s.fill[0] != '#') || !ParsePath(Attr(tag, "d"), s.cmds)) {
            fprintf(stderr, "unsupported path\n");
            return 1;
        }
        shapes.push_back(s);
    }
    if (shapes.empty()) { fprintf(stderr, "no path found\n"); return 1; }

    Gdiplus::GdiplusStartupInput in;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &in, nullptr) != Gdiplus::Ok) return 1;
    CLSID png;
    if (!PngEncoder(png)) return 1;

    const int sizes[] = { 16, 20, 24, 32, 40, 48, 64, 128, 256 };
    const int count = static_cast<int>(sizeof sizes / sizeof sizes[0]);
    std::vector<std::vector<BYTE>> images(count);
    for (int i = 0; i < count; i++) {
        std::wstring preview = std::wstring(argv[3]) + L"\\icon_" + std::to_wstring(sizes[i]) + L".png";
        if (!Render(shapes, sizes[i], png, images[i], preview)) { fprintf(stderr, "render failed\n"); return 1; }
    }
    Gdiplus::GdiplusShutdown(token);

    std::vector<BYTE> ico;
    Put16(ico, 0); Put16(ico, 1); Put16(ico, count);
    unsigned offset = 6 + 16 * count;
    for (int i = 0; i < count; i++) {
        BYTE dim = static_cast<BYTE>(sizes[i] >= 256 ? 0 : sizes[i]);
        ico.push_back(dim); ico.push_back(dim); ico.push_back(0); ico.push_back(0);
        Put16(ico, 1); Put16(ico, 32);
        Put32(ico, static_cast<unsigned>(images[i].size()));
        Put32(ico, offset);
        offset += static_cast<unsigned>(images[i].size());
    }
    for (auto& img : images) ico.insert(ico.end(), img.begin(), img.end());
    if (_wfopen_s(&f, argv[2], L"wb") || !f) { fprintf(stderr, "cannot write ico\n"); return 1; }
    bool ok = fwrite(ico.data(), 1, ico.size(), f) == ico.size();
    fclose(f);
    printf("icon written: %zu bytes, %d sizes\n", ico.size(), count);
    return ok ? 0 : 1;
}
