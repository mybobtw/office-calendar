// XML 儲存實作
#include "store.h"
#include "export.h"
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>

#pragma comment(lib, "xmllite.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;
using std::wstring;

namespace oc {

namespace {

const size_t kMaxXmlBytes = 256 * 1024 * 1024;

// XML 不允許的控制字元移除
wstring Clean(const wstring& s) {
    wstring o;
    for (wchar_t c : s)
        if (c >= 0x20 ? c < 0xFFFE : (c == L'\t' || c == L'\n' || c == L'\r')) o += c;
    return o;
}

bool Base64Decode(const wstring& s, std::string& out) {
    out.clear();
    out.reserve(s.size() / 4 * 3);
    unsigned v = 0;
    int bits = 0, pad = 0;
    for (wchar_t c : s) {
        int d;
        if (c >= L'A' && c <= L'Z') d = c - L'A';
        else if (c >= L'a' && c <= L'z') d = c - L'a' + 26;
        else if (c >= L'0' && c <= L'9') d = c - L'0' + 52;
        else if (c == L'+') d = 62;
        else if (c == L'/') d = 63;
        else if (c == L'=') { pad++; continue; }
        else if (c == L' ' || c == L'\r' || c == L'\n' || c == L'\t') continue;
        else return false;
        if (pad) return false;
        v = (v << 6) | static_cast<unsigned>(d);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((v >> bits) & 0xFF);
        }
    }
    return pad <= 2;
}

wstring Num(long long v) { return std::to_wstring(v); }

struct Writer {
    ComPtr<IXmlWriter> w;
    HRESULT hr = S_OK;
    void Start(const wchar_t* name) { if (SUCCEEDED(hr)) hr = w->WriteStartElement(nullptr, name, nullptr); }
    void Attr(const wchar_t* name, const wstring& value) { if (SUCCEEDED(hr)) hr = w->WriteAttributeString(nullptr, name, nullptr, Clean(value).c_str()); }
    void Text(const wstring& value) { if (SUCCEEDED(hr) && !value.empty()) hr = w->WriteString(value.c_str()); }
    void End() { if (SUCCEEDED(hr)) hr = w->WriteEndElement(); }
};

}  // namespace

bool ToXml(const AppData& data, std::string& out, wstring& err) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    Writer x;
    err = L"無法產生 XML";
    if (!stream || FAILED(CreateXmlWriter(__uuidof(IXmlWriter), reinterpret_cast<void**>(x.w.GetAddressOf()), nullptr))) return false;
    if (FAILED(x.w->SetOutput(stream.Get())) || FAILED(x.w->SetProperty(XmlWriterProperty_Indent, TRUE))) return false;
    x.hr = x.w->WriteStartDocument(XmlStandalone_Omit);

    const Settings& s = data.settings;
    x.Start(L"officeCalendar");
    x.Attr(L"version", L"1");
    x.Start(L"settings");
    x.Attr(L"outDir", s.outDir);
    x.Attr(L"year", Num(s.year));
    x.Attr(L"previewMonths", Num(s.previewMonths));
    x.End();

    x.Start(L"watermark");
    x.Attr(L"name", s.wmName);
    x.Attr(L"opacity", Num(s.wmOpacity));
    x.Attr(L"cover", s.wmCover ? L"1" : L"0");
    if (!data.wmBytes.empty()) {
        const std::string b = Base64(data.wmBytes);
        x.Text(wstring(b.begin(), b.end()));
    }
    x.End();

    x.Start(L"calendars");
    for (const auto& item : data.calendars) {
        x.Start(L"calendar");
        x.Attr(L"year", Num(item.first));
        for (const Day& d : item.second.days) {
            wchar_t date[16];
            swprintf_s(date, L"%04d%02d%02d", item.second.year, d.m, d.d);
            x.Start(L"day");
            x.Attr(L"date", date);
            x.Attr(L"off", d.off ? L"2" : L"0");
            x.Attr(L"note", d.name);
            x.End();
        }
        x.End();
    }
    x.End();
    x.End();
    if (FAILED(x.hr) || FAILED(x.w->WriteEndDocument()) || FAILED(x.w->Flush())) return false;

    STATSTG stat = {};
    LARGE_INTEGER zero = {};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || FAILED(stream->Seek(zero, STREAM_SEEK_SET, nullptr))) return false;
    out.assign(static_cast<size_t>(stat.cbSize.QuadPart), '\0');
    ULONG got = 0;
    if (FAILED(stream->Read(&out[0], static_cast<ULONG>(out.size()), &got)) || got != out.size()) return false;
    err.clear();
    return true;
}

bool FromXml(const std::string& xml, AppData& data, wstring& err) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), static_cast<UINT>(xml.size())));
    ComPtr<IXmlReader> r;
    err = L"XML 格式錯誤";
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(r.GetAddressOf()), nullptr))) return false;
    if (FAILED(r->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit))
        || FAILED(r->SetProperty(XmlReaderProperty_MaxElementDepth, 8)) || FAILED(r->SetInput(stream.Get()))) return false;

    auto attr = [&r](const wchar_t* name) {
        wstring v;
        if (r->MoveToAttributeByName(name, nullptr) == S_OK) {
            const wchar_t* p = nullptr;
            UINT n = 0;
            if (SUCCEEDED(r->GetValue(&p, &n)) && p) v.assign(p, n);
            r->MoveToElement();
        }
        return v;
    };
    auto number = [&attr](const wchar_t* name, int def, int lo, int hi) {
        const wstring s = attr(name);
        if (s.empty()) return def;
        const int v = _wtoi(s.c_str());
        return v < lo || v > hi ? def : v;
    };
    auto quote = [](const wstring& s) {
        wstring o = L"\"";
        for (wchar_t c : s) { if (c == L'"') o += L'"'; o += c; }
        return o + L"\"";
    };

    AppData result;
    wstring csv, base64, element;
    int calendarYear = 0;
    bool root = false, closed = false;
    XmlNodeType type;
    HRESULT hr;
    while ((hr = r->Read(&type)) == S_OK) {
        const wchar_t* p = nullptr;
        UINT n = 0;
        if (type == XmlNodeType_Element) {
            if (FAILED(r->GetLocalName(&p, &n)) || !p) return false;
            element.assign(p, n);
            const bool empty = r->IsEmptyElement() != FALSE;
            if (!root) {
                if (element != L"officeCalendar" || attr(L"version") != L"1") { err = L"不是本程式的資料檔，或版本不支援"; return false; }
                root = true;
                closed = empty;
            } else if (element == L"settings") {
                Settings& s = result.settings;
                s.outDir = attr(L"outDir");
                s.year = number(L"year", 0, 1912, 2100);
                const int months = number(L"previewMonths", 6, 1, 12);
                s.previewMonths = ValidPreviewMonths(months) ? months : 6;
            } else if (element == L"watermark") {
                result.settings.wmName = attr(L"name");
                result.settings.wmOpacity = number(L"opacity", kOpacityDefault, kOpacityMin, kOpacityMax);
                result.settings.wmCover = number(L"cover", 1, 0, 1) != 0;
                if (empty) element.clear();
            } else if (element == L"calendar") {
                calendarYear = number(L"year", 0, 1912, 2100);
                if (!calendarYear || empty) { err = L"年度資料錯誤"; return false; }
                csv = L"西元日期,是否放假,備註\n";
            } else if (element == L"day") {
                if (!calendarYear) return false;
                csv += quote(attr(L"date")) + L"," + quote(attr(L"off")) + L"," + quote(attr(L"note")) + L"\n";
            }
        } else if (type == XmlNodeType_Text && element == L"watermark") {
            if (FAILED(r->GetValue(&p, &n)) || !p) return false;
            base64.append(p, n);
        } else if (type == XmlNodeType_EndElement) {
            if (FAILED(r->GetLocalName(&p, &n)) || !p) return false;
            const wstring name(p, n);
            element.clear();
            if (name == L"officeCalendar") closed = true;
            else if (name == L"calendar") {
                Calendar cal;
                wstring why;
                if (!ParseCsv(Utf8(csv), cal, why) || cal.year != calendarYear) { err = L"年度資料不完整：" + why; return false; }
                result.calendars[calendarYear] = cal;
                calendarYear = 0;
            }
        }
    }
    if (hr != S_FALSE || !root || !closed) return false;
    if (!Base64Decode(base64, result.wmBytes)) { err = L"底圖資料錯誤"; return false; }
    if (result.wmBytes.empty()) result.settings.wmName.clear();
    data = std::move(result);
    err.clear();
    return true;
}

std::wstring ChooseDataPath(const wstring& exePath, const wstring& fallbackDir, bool& fallback) {
    const size_t slash = exePath.find_last_of(L"\\/");
    const wstring dir = exePath.substr(0, slash), file = exePath.substr(slash + 1);
    const wstring name = file.substr(0, file.find_last_of(L'.')) + L".xml";
    const wstring probe = dir + L"\\.write-test" + std::to_wstring(GetCurrentProcessId());
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    fallback = h == INVALID_HANDLE_VALUE;
    if (!fallback) CloseHandle(h);
    return (fallback ? fallbackDir : dir) + L"\\" + name;
}

namespace {

// 舊版資料（settings.ini、csv\<年>.csv、watermark.img）
bool Migrate(const wstring& dir, AppData& data, wstring& skipped) {
    bool found = false;
    const wstring ini = dir + L"\\settings.ini";
    if (FileExists(ini)) {
        found = true;
        auto get = [&ini](const wchar_t* key) {
            wchar_t b[2048];
            GetPrivateProfileStringW(L"main", key, L"", b, 2048, ini.c_str());
            return wstring(b);
        };
        auto number = [&get](const wchar_t* key, int def, int lo, int hi) {
            const wstring s = get(key);
            if (s.empty()) return def;
            const int v = _wtoi(s.c_str());
            return v < lo || v > hi ? def : v;
        };
        Settings& s = data.settings;
        s.outDir = get(L"outDir");
        s.year = number(L"year", 0, 1912, 2100);
        s.wmName = get(L"wmName");
        s.wmOpacity = number(L"wmOpacity", kOpacityDefault, kOpacityMin, kOpacityMax);
        s.wmCover = number(L"wmCover", 1, 0, 1) != 0;
    }
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\csv\\*.csv").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            Calendar cal;
            wstring err;
            found = true;
            if (LoadCalendar(dir + L"\\csv\\" + fd.cFileName, cal, err)) data.calendars[cal.year] = cal;
            else skipped += wstring(fd.cFileName) + L"（" + err + L"）";
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    if (!data.settings.wmName.empty()) {
        wstring err;
        if (!ReadFileAll(dir + L"\\watermark.img", data.wmBytes, err, kMaxImageBytes)) data.wmBytes.clear();
    }
    if (data.wmBytes.empty()) data.settings.wmName.clear();
    return found;
}

}  // namespace

LoadState LoadData(const wstring& path, const wstring& legacyDir, AppData& data, wstring& message) {
    data = AppData();
    message.clear();
    const DWORD attributes = GetFileAttributesW(path.c_str());
    const DWORD missing = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
    if (missing == ERROR_FILE_NOT_FOUND || missing == ERROR_PATH_NOT_FOUND) {
        wstring skipped;
        if (!Migrate(legacyDir, data, skipped)) return LoadState::New;
        if (!skipped.empty()) message = L"下列舊資料無法轉入（舊檔仍保留）：" + skipped;
        return LoadState::Migrated;
    }
    std::string xml;
    wstring err;
    if (!ReadFileAll(path, xml, err, kMaxXmlBytes)) {
        message = L"無法讀取資料檔「" + path + L"」：" + err + L"\r\n本次執行不會寫入該檔案。";
        return LoadState::Unreadable;
    }
    if (FromXml(xml, data, err)) return LoadState::Loaded;

    // 損毀：改名保留，絕不覆蓋
    wstring bad = path + L".bad";
    for (int i = 2; GetFileAttributesW(bad.c_str()) != INVALID_FILE_ATTRIBUTES && i < 1000; i++) bad = path + L".bad" + std::to_wstring(i);
    if (!MoveFileExW(path.c_str(), bad.c_str(), 0)) {
        message = L"資料檔「" + path + L"」損毀（" + err + L"），且無法改名保留；本次執行不會寫入該檔案。";
        return LoadState::Unreadable;
    }
    message = L"資料檔損毀（" + err + L"）。\r\n原檔已改名保留為：\r\n" + bad + L"\r\n請重新匯入 CSV。";
    return LoadState::Corrupt;
}

bool SaveData(const wstring& path, const AppData& data, wstring& err) {
    std::string xml;
    return ToXml(data, xml, err) && AtomicWrite(path, xml, err);
}

}  // namespace oc
