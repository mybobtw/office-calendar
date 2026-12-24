// 核心邏輯測試。用法：calendar_test <src\tests\data 資料夾>
#include <windows.h>
#include <objbase.h>
#include <psapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <stdio.h>
#include <string>
#include <vector>
#include "../calendar.h"
#include "../export.h"
#include "../store.h"
#include "../watermark.h"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, what) do { if (cond) g_pass++; else { g_fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

static std::vector<std::wstring> Labels(int y, int m, int d) {
    std::vector<std::vector<std::wstring>> all;
    double margin = 0;
    std::wstring err;
    if (!oc::SubLabels(y, all, margin, err)) return {};
    size_t i = static_cast<size_t>(d - 1);
    for (int k = 1; k < m; k++) i += static_cast<size_t>(oc::DaysInMonth(y, k));
    return all[i];
}
static bool Has(int y, int m, int d, const std::wstring& label) {
    for (auto& s : Labels(y, m, d))
        if (s == label) return true;
    return false;
}
// 該年是否恰有指定的閏月（只看閏月初一的標籤前綴）
static bool HasLeapMonth(int y, const std::wstring& prefix) {
    std::vector<std::vector<std::wstring>> all;
    double margin = 0;
    std::wstring err;
    if (!oc::SubLabels(y, all, margin, err)) return false;
    for (auto& day : all)
        for (auto& s : day)
            if (s.compare(0, prefix.size(), prefix) == 0) return true;
    return false;
}

// 產生整年的 CSV；edit 可改寫指定列
static std::string MakeCsv(int year, int skipDay = -1, const std::string& extra = "", const std::string& header = "西元日期,星期,是否放假,備註") {
    std::string s = header + "\r\n";
    int n = 0;
    for (int m = 1; m <= 12; m++)
        for (int d = 1; d <= oc::DaysInMonth(year, m); d++, n++) {
            if (n == skipDay) continue;
            char b[64];
            sprintf_s(b, "%04d%02d%02d,x,0,\r\n", year, m, d);
            s += b;
        }
    return s + extra;
}
static bool Rejected(const std::string& csv, const wchar_t* part) {
    oc::Calendar c;
    std::wstring err;
    if (oc::ParseCsv(csv, c, err)) return false;
    if (err.find(part) == std::wstring::npos) {
        printf("unexpected message: %s\n", oc::Utf8(err).c_str());
        return false;
    }
    return true;
}

// 以 WIC 產生 8x8 測試圖檔
static bool WriteImage(const std::wstring& path, const GUID& container) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICBitmap> bitmap;
    BYTE pixels[8 * 8 * 3];
    for (int i = 0; i < static_cast<int>(sizeof pixels); i++) pixels[i] = static_cast<BYTE>(i);
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
        && SUCCEEDED(factory->CreateStream(&stream))
        && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))
        && SUCCEEDED(factory->CreateEncoder(container, nullptr, &encoder))
        && SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr))
        && SUCCEEDED(frame->Initialize(nullptr))
        && SUCCEEDED(factory->CreateBitmapFromMemory(8, 8, GUID_WICPixelFormat24bppBGR, 24, sizeof pixels, pixels, &bitmap))
        && SUCCEEDED(frame->WriteSource(bitmap.Get(), nullptr))
        && SUCCEEDED(frame->Commit())
        && SUCCEEDED(encoder->Commit());
}

static size_t Count(const std::string& s, const std::string& part) {
    size_t n = 0;
    for (size_t p = s.find(part); p != std::string::npos; p = s.find(part, p + 1)) n++;
    return n;
}

// n 張內容互不相同的假圖（只供 CSS 與儲存測試，不解碼）
static oc::Watermark Fake(size_t n) {
    oc::Watermark wm;
    for (size_t i = 0; i < n; i++)
        wm.images.push_back({ std::to_wstring(i + 1) + L".png", "image-" + std::to_string(i + 1) + ";", "image/png" });
    return wm;
}

// 第 month 個月（1 起）在 per 個月一頁的版面中套用的圖（base64）；沒有規則時回傳空字串
static std::string MonthData(const std::string& html, size_t month, size_t per) {
    const std::string selector = "article:nth-of-type(" + std::to_string((month - 1) / per + 1) + ") section:nth-of-type("
                                 + std::to_string((month - 1) % per + 1) + ") .grid:not(.wk)::before";
    size_t at = html.find(selector);
    if (at == std::string::npos) return std::string();
    at = html.find("base64,", at);
    return at == std::string::npos ? std::string() : html.substr(at + 7, html.find('"', at) - at - 7);
}

// 多張底圖：第 m 個月用第 (m-1) % n 張，每張圖只嵌入一次
static void TestMonths(const oc::Calendar& cal) {
    std::wstring err, warning;
    for (size_t count = 0; count <= 13; count++)
        CHECK(oc::AllowedCount(count) == (count == 0 || count == 1 || count == 2 || count == 3 || count == 4 || count == 6 || count == 12), "allowed counts");
    CHECK(oc::MonthsLabel(0, 1) == L"全部月份" && oc::MonthsLabel(0, 2) == L"奇數月" && oc::MonthsLabel(1, 2) == L"偶數月"
          && oc::MonthsLabel(0, 3) == L"1、4、7、10 月" && oc::MonthsLabel(3, 4) == L"4、8、12 月" && oc::MonthsLabel(5, 6) == L"6、12 月"
          && oc::MonthsLabel(11, 12) == L"12 月" && oc::MonthsLabel(0, 5) == L"1、6、11 月" && oc::MonthsLabel(2, 5) == L"3、8 月", "month labels");
    for (size_t count = 1; count <= 12; count++)
        for (int per : { 1, 3, 6, 12 }) {
            const oc::Watermark wm = Fake(count);
            std::string html;
            CHECK(oc::RenderHtml(cal, html, warning, err, &wm, per), "render with images");
            if (count == 1) {
                CHECK(Count(html, "nth-of-type") == 0 && Count(html, "background-image") == 0
                      && Count(html, "url(\"data:image/png;base64," + oc::Base64(wm.images[0].bytes) + "\") center / contain no-repeat;") == 1,
                      "single image applies to every month");
                continue;
            }
            bool mapped = true;
            for (size_t month = 1; month <= 12; month++)
                if (MonthData(html, month, static_cast<size_t>(per)) != oc::Base64(wm.images[(month - 1) % count].bytes)) mapped = false;
            CHECK(mapped, "month m holds image (m-1) % n");
            bool once = true;
            for (const oc::WmImage& image : wm.images) once = once && Count(html, oc::Base64(image.bytes)) == 1;
            CHECK(once && Count(html, "background-image") == count && Count(html, "url(") == count
                  && Count(html, "nth-of-type") == 24, "each image embedded once, all 12 months covered");
        }
}

// 張數與合計大小上限（以補零放大的 PNG 模擬大圖）
static void TestLimits(const std::string& png, const std::wstring& base) {
    std::wstring err;
    const std::wstring tiny = base + L".small", big = base + L".big";
    std::string large = png;
    large.resize(oc::kMaxImageBytes, '\0');
    CHECK(oc::AtomicWrite(tiny, png, err) && oc::AtomicWrite(big, large, err), "write limit images");

    std::vector<oc::WmImage> images;
    for (int i = 0; i < 12; i++) CHECK(oc::AddImage(images, tiny, err), "add image");
    CHECK(images.size() == 12 && images[0].mime == "image/png" && images[0].name == tiny.substr(tiny.find_last_of(L'\\') + 1), "12 images with name and MIME");
    CHECK(!oc::AddImage(images, tiny, err) && err == L"底圖最多 12 張" && images.size() == 12, "13th image rejected");

    images.clear();
    for (int i = 0; i < 3; i++) CHECK(oc::AddImage(images, big, err), "add 20 MB image up to total limit");
    CHECK(!oc::AddImage(images, tiny, err) && err == L"底圖合計超過 60 MB" && images.size() == 3, "over total rejected");

    oc::WmImage kept = { L"keep", "k", "m" };
    CHECK(!oc::LoadImageFile(base + L".none", kept, err) && kept.name == L"keep" && kept.bytes == "k" && kept.mime == "m", "failed load leaves target");
    DeleteFileW(tiny.c_str());
    DeleteFileW(big.c_str());
}

static void TestWatermark(const oc::Calendar& cal, const std::string& golden) {
    wchar_t temp[MAX_PATH + 1];
    GetTempPathW(MAX_PATH + 1, temp);
    const std::wstring base = std::wstring(temp) + L"office-calendar_test_" + std::to_wstring(GetCurrentProcessId());
    std::wstring err, warning;
    struct { GUID container; const char* mime; } kinds[] = {
        { GUID_ContainerFormatPng, "image/png" }, { GUID_ContainerFormatJpeg, "image/jpeg" },
        { GUID_ContainerFormatBmp, "image/bmp" }, { GUID_ContainerFormatGif, "image/gif" } };
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "COM");
    std::string png;
    for (auto& k : kinds) {
        oc::WmImage wm;
        const std::wstring path = base + L".img";   // 副檔名不影響判定
        CHECK(WriteImage(path, k.container), "write test image");
        CHECK(oc::LoadImageFile(path, wm, err) && wm.mime == k.mime, "decode image and detect MIME");
        if (wm.mime == "image/png") png = wm.bytes;
        DeleteFileW(path.c_str());
    }
    TestLimits(png, base);
    CoUninitialize();

    oc::WmImage wm;
    const std::wstring path = base + L".bad";
    CHECK(!oc::LoadImageFile(path, wm, err), "missing image rejected");
    CHECK(oc::AtomicWrite(path, "not an image", err) && !oc::LoadImageFile(path, wm, err) && err.find(L"無法解碼") != std::wstring::npos, "text file rejected");
    CHECK(oc::AtomicWrite(path, png.substr(0, 40), err) && !oc::LoadImageFile(path, wm, err), "truncated PNG rejected");
    CHECK(oc::AtomicWrite(path, std::string(oc::kMaxImageBytes + 1, 'x'), err) && !oc::LoadImageFile(path, wm, err) && err.find(L"20 MB") != std::wstring::npos, "oversize rejected");
    const unsigned char webp[] = { 'R','I','F','F', 0x1A,0,0,0, 'W','E','B','P','V','P','8','L', 0x0D,0,0,0, 0x2F,0,0,0,0x10,0x07,0x10,0x11,0x11,0x88,0x88,0xFE,0x07,0 };
    CHECK(oc::AtomicWrite(path, std::string(reinterpret_cast<const char*>(webp), sizeof webp), err), "write webp");
    if (oc::LoadImageFile(path, wm, err)) { CHECK(wm.mime == "image/webp", "webp MIME"); printf("webp: decoded by system codec\n"); }
    else printf("webp: no system codec, rejected\n");
    DeleteFileW(path.c_str());

    CHECK(oc::Base64("") == "" && oc::Base64("f") == "Zg==" && oc::Base64("fo") == "Zm8=" && oc::Base64("foo") == "Zm9v" && oc::Base64("foobar") == "Zm9vYmFy", "base64");

    std::string plain, marked;
    CHECK(oc::RenderHtml(cal, plain, warning, err, nullptr) && plain == golden, "no watermark keeps golden bytes");
    oc::Watermark mark;
    CHECK(oc::RenderHtml(cal, marked, warning, err, &mark) && marked == golden, "empty image list keeps golden bytes");
    mark.images.push_back({ L"a.png", png, "image/png" });
    CHECK(oc::RenderHtml(cal, marked, warning, err, &mark) && marked.find("data:image/png;base64," + oc::Base64(png)) != std::string::npos, "data URI embedded");
    CHECK(marked.find("opacity: 0.15;") != std::string::npos && marked.find("center / contain") != std::string::npos
          && marked.find("inset: 4px 6px;") != std::string::npos, "default opacity, contain, inner margin");
    mark.opacity = 5; mark.stretch = true;
    CHECK(oc::RenderHtml(cal, marked, warning, err, &mark) && marked.find("opacity: 0.05;") != std::string::npos && marked.find("center / 100% 100%") != std::string::npos, "5% and stretch");
    const size_t at = marked.find("<style>\r\n.grid:not(.wk) {"), end = marked.find("</head>");
    CHECK(at != std::string::npos && marked.substr(0, at) + marked.substr(end) == golden, "watermark only adds one style block");
    const std::string style = marked.substr(at, end - at), data = "base64," + oc::Base64(png);
    CHECK(style.find(data) != std::string::npos && marked.find(data) == marked.rfind(data), "image embedded once");
    CHECK(style.find(".grid:not(.wk)::before {") != std::string::npos && style.find("article") == std::string::npos
          && style.find("header") == std::string::npos && style.find("footer") == std::string::npos
          && style.find("main") == std::string::npos && style.find("section") == std::string::npos, "watermark limited to day grids");
}

static void TestStore(const oc::Calendar& cal, const std::wstring& dataDir) {
    wchar_t temp[MAX_PATH + 1];
    GetTempPathW(MAX_PATH + 1, temp);
    const std::wstring root = std::wstring(temp) + L"office-calendar_資料測試_" + std::to_wstring(GetCurrentProcessId());
    const std::wstring legacy = root + L"\\舊資料", xml = root + L"\\程式 資料夾\\日曆.xml";
    for (const std::wstring& d : { root, legacy, legacy + L"\\csv", root + L"\\程式 資料夾" }) CreateDirectoryW(d.c_str(), nullptr);

    bool fallback = true;
    CHECK(oc::ChooseDataPath(root + L"\\程式 資料夾\\日曆.exe", legacy, fallback) == xml && !fallback, "xml named after exe stem");
    CHECK(oc::ChooseDataPath(root + L"\\不存在\\日曆.exe", legacy, fallback) == legacy + L"\\日曆.xml" && fallback, "fallback when folder not writable");

    oc::AppData a, b;
    a.settings.outDir = L"D:\\匯出 & <資料>\"夾";
    a.settings.year = 2027;
    a.settings.wmOpacity = 25;
    a.settings.wmStretch = true;
    a.settings.previewMonths = 12;
        a.settings.wmList = true;
    a.wmImages = { { L"底圖.png", std::string("\x00\x01\xFF\xFE測試", 10), "" }, { L"二 & <2>.jpg", "second", "" }, { L"1.gif", "third", "" } };
    a.calendars[2027] = cal;
    a.calendars[2027].days[1].name = L"多行\n\"引號\",<&>";
    std::wstring err, message;
    CHECK(oc::SaveData(xml, a, err), "save xml");
    CHECK(oc::LoadData(xml, b, message) == oc::LoadState::Loaded && message.empty(), "load xml");
    CHECK(b.settings.outDir == a.settings.outDir && b.settings.year == 2027
          && b.settings.wmOpacity == 25 && b.settings.wmStretch && b.settings.previewMonths == 12 && b.settings.wmList, "settings round-trip");
    bool same = b.wmImages.size() == a.wmImages.size();
    for (size_t i = 0; same && i < a.wmImages.size(); i++) same = b.wmImages[i].name == a.wmImages[i].name && b.wmImages[i].bytes == a.wmImages[i].bytes;
    CHECK(same, "watermark images round-trip in order");
    CHECK(b.calendars.size() == 1 && b.calendars[2027].days.size() == 365 && b.calendars[2027].days[1].name == a.calendars[2027].days[1].name
          && b.calendars[2027].work == cal.work && b.calendars[2027].off == cal.off, "calendar round-trip");
    std::string bytes;
    CHECK(oc::ReadFileAll(xml, bytes, err) && bytes.find("encoding=\"UTF-8\"") != std::string::npos, "UTF-8 declaration");

    // 舊版的填滿值（cover="1"）載入後視為置中
    {
        std::string old = bytes;
        const size_t pos = old.find("stretch=\"1\"");
        CHECK(pos != std::string::npos, "stretch attribute written");
        if (pos != std::string::npos) old.replace(pos, 11, "cover=\"1\"");
        oc::AppData c;
        CHECK(oc::FromXml(old, c, err) && !c.settings.wmStretch && c.wmImages.size() == 3, "old fill value loads as contain");
    }

    // 舊版單張底圖格式、錯誤內容與張數上限
    {
        const auto doc = [](const std::string& inner) { return "<officeCalendar version=\"1\">" + inner + "</officeCalendar>"; };
        oc::AppData c;
        CHECK(oc::FromXml(doc("<watermark name=\"old.png\" opacity=\"25\" stretch=\"0\" cover=\"1\">Zm9v</watermark>"), c, err)
              && c.wmImages.size() == 1 && c.wmImages[0].name == L"old.png" && c.wmImages[0].bytes == "foo" && c.settings.wmOpacity == 25 && !c.settings.wmStretch,
              "legacy single image loads as one");
        CHECK(oc::FromXml(doc("<watermark name=\"\" opacity=\"15\" stretch=\"0\"/>"), c, err) && c.wmImages.empty(), "legacy empty watermark");
        CHECK(!oc::FromXml(doc("<watermark><image name=\"a\">!!!</image></watermark>"), c, err) && err == L"底圖資料錯誤", "bad base64 rejected");
        CHECK(!oc::FromXml(doc("<watermark><image name=\"a\"/></watermark>"), c, err) && err == L"底圖資料錯誤", "empty image rejected");
        std::string twelve;
        for (int i = 0; i < 12; i++) twelve += "<image name=\"a\">Zm9v</image>";
        CHECK(oc::FromXml(doc("<watermark>" + twelve + "</watermark>"), c, err) && c.wmImages.size() == 12, "12 images load");
        CHECK(!oc::FromXml(doc("<watermark>" + twelve + "<image name=\"a\">Zm9v</image></watermark>"), c, err) && err == L"底圖資料錯誤", "13 images rejected");
    }

    // 合計上限的資料量：存檔後可再讀回，且小於 XML 上限
    {
        oc::AppData big, c;
        for (int i = 0; i < 12; i++) big.wmImages.push_back({ std::to_wstring(i + 1) + L".png", std::string(5 * 1024 * 1024, static_cast<char>(i + 1)), "" });
        const std::wstring path = root + L"\\big.xml";
        const ULONGLONG t0 = GetTickCount64();
        CHECK(oc::SaveData(path, big, err), "save 12 x 5 MB");
        const ULONGLONG t1 = GetTickCount64();
        CHECK(oc::LoadData(path, c, message) == oc::LoadState::Loaded, "load 12 x 5 MB");
        const ULONGLONG t2 = GetTickCount64();
        bool equal = c.wmImages.size() == 12;
        for (size_t i = 0; equal && i < 12; i++) equal = c.wmImages[i].bytes == big.wmImages[i].bytes;
        CHECK(equal, "12 x 5 MB round-trip");
        WIN32_FILE_ATTRIBUTE_DATA info = {};
        CHECK(GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) && !info.nFileSizeHigh && info.nFileSizeLow < 256u * 1024 * 1024, "XML below 256 MB");
        PROCESS_MEMORY_COUNTERS memory = {};
        K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof memory);
        printf("12 x 5 MB: xml %lu bytes, save %llu ms, load %llu ms, peak working set %zu MB\n",
               info.nFileSizeLow, t1 - t0, t2 - t1, static_cast<size_t>(memory.PeakWorkingSetSize >> 20));
        DeleteFileW(path.c_str());
    }

    // 損毀與不安全內容：保留原檔
    const std::string dtd = "<?xml version=\"1.0\"?><!DOCTYPE a [<!ENTITY x \"y\">]><officeCalendar version=\"1\"/>";
    CHECK(!oc::FromXml(dtd, b, err), "DTD rejected");
    CHECK(!oc::FromXml("<other/>", b, err), "foreign XML rejected");
    CHECK(!oc::FromXml(bytes.substr(0, bytes.size() / 2), b, err), "truncated XML rejected");
    CHECK(!oc::FromXml("<officeCalendar version=\"1\"><calendars><calendar year=\"2027\"><day date=\"20270101\" off=\"2\" note=\"\"/></calendar></calendars></officeCalendar>", b, err), "incomplete year rejected");
    for (const char* content : { "garbage", "second" }) {
        CHECK(oc::AtomicWrite(xml, content, err), "write corrupt");
        CHECK(oc::LoadData(xml, b, message) == oc::LoadState::Corrupt && !message.empty() && !oc::FileExists(xml), "corrupt reported and moved");
    }
    std::string bad;
    CHECK(oc::ReadFileAll(xml + L".bad", bad, err) && bad == "garbage", "first bad file preserved");
    CHECK(oc::ReadFileAll(xml + L".bad2", bad, err) && bad == "second", "second bad file preserved");

    // 沒有 XML 時為空白資料：備用資料夾中的舊版檔案不讀取、不刪除
    std::string csv;
    CHECK(oc::ReadFileAll(dataDir + L"\\2027.csv", csv, err) && oc::AtomicWrite(legacy + L"\\csv\\2027.csv", csv, err), "legacy csv");
    CHECK(oc::AtomicWrite(legacy + L"\\settings.ini", std::string("[main]\r\nyear=2027\r\n"), err), "legacy ini");
    CHECK(oc::LoadData(xml, b, message) == oc::LoadState::New && message.empty() && b.calendars.empty() && b.settings.year == 0
          && b.settings.outDir.empty() && b.wmImages.empty(), "no xml loads empty despite legacy files");
    CHECK(oc::FileExists(legacy + L"\\csv\\2027.csv") && oc::FileExists(legacy + L"\\settings.ini"), "legacy files left alone");

    for (const std::wstring& f : { xml + L".bad", xml + L".bad2", legacy + L"\\csv\\2027.csv", legacy + L"\\settings.ini" }) DeleteFileW(f.c_str());
    for (const std::wstring& d : { legacy + L"\\csv", legacy, root + L"\\程式 資料夾", root }) RemoveDirectoryW(d.c_str());
}

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 2) { printf("usage: calendar_test <dataDir>\n"); return 2; }
    std::wstring dir = argv[1], err;

    // 與基準 HTML 逐位元組比對
    oc::Calendar cal;
    CHECK(oc::LoadCalendar(dir + L"\\2027.csv", cal, err), "load 2027.csv");
    CHECK(cal.year == 2027 && cal.days.size() == 365, "year 2027");
    CHECK(cal.work == 244 && cal.off == 121, "totals 244/121");
    std::string html, golden;
    std::wstring warning;
    CHECK(oc::RenderHtml(cal, html, warning, err), "render");
    CHECK(oc::ReadFileAll(dir + L"\\2027.html", golden, err), "load golden");
    CHECK(html == golden, "2027 HTML byte-identical to golden");
    printf("golden: rendered %zu bytes, golden %zu bytes\n", html.size(), golden.size());

    TestWatermark(cal, golden);
    TestStore(cal, dir);

    // 預覽版面：每頁月數
    for (int months : { 1, 3, 6, 12 }) {
        std::string page;
        CHECK(oc::RenderHtml(cal, page, warning, err, nullptr, months), "render layout");
        size_t articles = 0, sections = 0;
        for (size_t p = page.find("<article>"); p != std::string::npos; p = page.find("<article>", p + 1)) articles++;
        for (size_t p = page.find("<section>"); p != std::string::npos; p = page.find("<section>", p + 1)) sections++;
        CHECK(articles == static_cast<size_t>(12 / months) && sections == 12, "pages per layout");
        CHECK(months == 6 ? page == golden : page != golden, "only 6-month layout equals golden");
    }
    TestMonths(cal);
    {
        oc::Watermark mark;
        mark.images.push_back({ L"x.png", "x", "image/png" });
        std::string page;
        CHECK(oc::RenderHtml(cal, page, warning, err, &mark, 12) && page.find("data:image/png;base64,eA==") != std::string::npos
              && page.find("repeat(4, 1fr)") != std::string::npos, "layout keeps watermark");
    }

    // 115 年（2026）範例月曆上的標籤
    struct { int m, d; const wchar_t* label; } expect[] = {
        { 1, 1, L"十三" }, { 1, 5, L"小寒" }, { 1, 19, L"十二月小" }, { 1, 20, L"大寒" }, { 2, 4, L"立春" }, { 2, 17, L"正月大" },
        { 2, 18, L"雨水" }, { 3, 5, L"驚蟄" }, { 3, 19, L"二月小" }, { 3, 20, L"春分" }, { 4, 5, L"清明" }, { 4, 17, L"三月大" },
        { 4, 20, L"穀雨" }, { 5, 5, L"立夏" }, { 5, 17, L"四月小" }, { 5, 21, L"小滿" }, { 6, 5, L"芒種" }, { 6, 15, L"五月小" },
        { 6, 21, L"夏至" }, { 6, 30, L"十六" } };
    int labelBad = 0;
    for (auto& e : expect)
        if (!Has(2026, e.m, e.d, e.label)) { labelBad++; printf("label mismatch 2026-%02d-%02d\n", e.m, e.d); }
    printf("2026 labels: %zu checked, %d mismatches\n", sizeof expect / sizeof expect[0], labelBad);
    CHECK(labelBad == 0, "2026 labels");

    CHECK(Has(2025, 7, 25, L"閏六月小"), "2025-07-25 = leap 6th month");
    CHECK(HasLeapMonth(2028, L"閏五月"), "2028 leap 5");
    CHECK(HasLeapMonth(2031, L"閏三月"), "2031 leap 3");
    CHECK(HasLeapMonth(2033, L"閏十一月"), "2033 leap 11");
    for (int y = 1912; y <= 2100; y++) {
        double margin = 0;
        if (oc::SolarTerms(y, margin).size() != 24) { CHECK(false, "24 solar terms"); break; }
    }
    CHECK(oc::Weekday(2027, 1, 1) == 5, "2027-01-01 is Friday");

    // CSV 解析與拒絕條件
    oc::Calendar c;
    CHECK(oc::ParseCsv(MakeCsv(2028), c, err) && c.days.size() == 366, "leap year full");
    CHECK(oc::ParseCsv("\xEF\xBB\xBF" + MakeCsv(2027), c, err), "utf-8 bom");
    std::string quoted = MakeCsv(2027);
    size_t at = quoted.find("20270102,x,0,");
    quoted.replace(at, 13, "\"20270102\",x,2,\"甲,\"\"乙\"\"<丙>\"");
    CHECK(oc::ParseCsv(quoted, c, err) && c.days[1].name == L"甲,\"乙\"<丙>" && c.days[1].off, "quoted field");
    CHECK(oc::RenderHtml(c, html, warning, err) && html.find("<丙>") == std::string::npos && html.find("&lt;丙&gt;") != std::string::npos, "html escape");
    std::string lf = MakeCsv(2027);
    for (size_t p = lf.find('\r'); p != std::string::npos; p = lf.find('\r', p)) lf.erase(p, 1);
    CHECK(oc::ParseCsv(lf, c, err), "LF line ends");

    // CP950
    std::wstring wide;
    CHECK(oc::DecodeText(MakeCsv(2027), wide, err), "decode utf-8");
    std::string big5(65536, '\0');
    int n = WideCharToMultiByte(950, 0, wide.c_str(), static_cast<int>(wide.size()), &big5[0], static_cast<int>(big5.size()), nullptr, nullptr);
    big5.resize(n > 0 ? static_cast<size_t>(n) : 0);
    CHECK(oc::ParseCsv(big5, c, err) && c.year == 2027, "CP950");

    CHECK(Rejected(MakeCsv(2027, -1, "", "日期,星期,是否放假,備註"), L"缺少標題"), "missing header");
    CHECK(Rejected(MakeCsv(2027, -1, "20270231,x,0,\r\n"), L"日期格式錯誤"), "bad date");
    CHECK(Rejected(MakeCsv(2027, 0, "20270101,x,1,\r\n"), L"只能是 0 或 2"), "bad flag");
    CHECK(Rejected(MakeCsv(2027, -1, "20280101,x,0,\r\n"), L"混合了不同年度"), "mixed years");
    CHECK(Rejected(MakeCsv(2027, -1, "20270101,x,0,\r\n"), L"日期重複"), "duplicate");
    CHECK(Rejected(MakeCsv(2027, 100), L"缺少日期"), "missing day");
    CHECK(Rejected(MakeCsv(1911), L"年度超出"), "year below range");
    CHECK(Rejected(MakeCsv(2101), L"年度超出"), "year above range");
    CHECK(Rejected("", L"缺少標題"), "empty file");
    CHECK(Rejected("\"abc", L"引號"), "unterminated quote");

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
