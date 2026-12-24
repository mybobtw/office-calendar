// 行事曆核心實作
#include "calendar.h"
#include "watermark.h"
#include <windows.h>
#include <math.h>
#include <algorithm>

namespace oc {

// ================= 日期工具 =================
int DaysInMonth(int y, int m) {
    static const int n[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return n[m - 1];
}

// 自 1970-01-01 起的天數
static long long DaysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(m > 2 ? m - 3 : m + 9) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}

int Weekday(int y, int m, int d) {
    long long z = DaysFromCivil(y, m, d);
    return static_cast<int>(((z % 7) + 11) % 7);   // 1970-01-01 為週四
}

static int DayOfYear(int y, int m, int d) {
    return static_cast<int>(DaysFromCivil(y, m, d) - DaysFromCivil(y, 1, 1));
}

// ================= 文字解碼 =================
std::string Utf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string u(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &u[0], n, nullptr, nullptr);
    return u;
}

static bool Convert(UINT cp, const char* p, size_t len, std::wstring& out) {
    out.clear();
    if (!len) return true;
    int n = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p, static_cast<int>(len), nullptr, 0);
    if (n <= 0) return false;
    out.resize(static_cast<size_t>(n));
    return MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p, static_cast<int>(len), &out[0], n) == n;
}

bool DecodeText(const std::string& bytes, std::wstring& out, std::wstring& err) {
    if (bytes.size() > 1024 * 1024) { err = L"檔案過大（超過 1 MB），不是行事曆 CSV"; return false; }
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        if (Convert(CP_UTF8, bytes.data() + 3, bytes.size() - 3, out)) return true;
        err = L"檔案有 UTF-8 BOM，但內容不是有效的 UTF-8";
        return false;
    }
    if (Convert(CP_UTF8, bytes.data(), bytes.size(), out)) return true;
    if (Convert(950, bytes.data(), bytes.size(), out)) return true;
    err = L"無法辨識的文字編碼（僅支援 UTF-8 與 Big5/CP950）";
    return false;
}

// ================= CSV =================
typedef std::vector<std::wstring> Row;

static bool SplitCsv(const std::wstring& t, std::vector<Row>& rows) {
    Row row;
    std::wstring f;
    bool quoted = false;
    for (size_t i = 0; i < t.size(); i++) {
        wchar_t c = t[i];
        if (quoted) {
            if (c == L'"') {
                if (i + 1 < t.size() && t[i + 1] == L'"') { f += L'"'; i++; }
                else quoted = false;
            } else f += c;
        } else if (c == L'"' && f.empty()) quoted = true;
        else if (c == L',') { row.push_back(f); f.clear(); }
        else if (c == L'\n') { row.push_back(f); f.clear(); rows.push_back(row); row.clear(); }
        else if (c != L'\r') f += c;
    }
    if (quoted) return false;
    if (!f.empty() || !row.empty()) { row.push_back(f); rows.push_back(row); }
    return true;
}

static std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

bool ParseCsv(const std::string& bytes, Calendar& out, std::wstring& err) {
    std::wstring text;
    if (!DecodeText(bytes, text, err)) return false;
    std::vector<Row> rows;
    if (!SplitCsv(text, rows)) { err = L"CSV 格式錯誤：引號沒有結束"; return false; }
    if (rows.empty()) { err = L"檔案是空的，缺少標題列"; return false; }

    int colDate = -1, colFlag = -1, colNote = -1;
    for (size_t i = 0; i < rows[0].size(); i++) {
        std::wstring h = Trim(rows[0][i]);
        if (h == L"西元日期") colDate = static_cast<int>(i);
        else if (h == L"是否放假") colFlag = static_cast<int>(i);
        else if (h == L"備註") colNote = static_cast<int>(i);
    }
    if (colDate < 0 || colFlag < 0 || colNote < 0) { err = L"缺少標題欄位（需要「西元日期」「是否放假」「備註」）"; return false; }

    int year = 0;
    std::vector<Day> slots(366);
    std::vector<bool> seen(366, false);
    for (size_t r = 1; r < rows.size(); r++) {
        const Row& row = rows[r];
        bool blank = true;
        for (const std::wstring& c : row) if (!Trim(c).empty()) { blank = false; break; }
        if (blank) continue;
        std::wstring line = L"第 " + std::to_wstring(r + 1) + L" 列：";
        auto cell = [&row](int i) { return static_cast<size_t>(i) < row.size() ? Trim(row[static_cast<size_t>(i)]) : std::wstring(); };
        std::wstring ds = cell(colDate), flag = cell(colFlag);

        bool digits = ds.size() == 8;
        for (wchar_t c : ds) if (c < L'0' || c > L'9') digits = false;
        int y = 0, m = 0, d = 0;
        if (digits) {
            int v = 0;
            for (wchar_t c : ds) v = v * 10 + (c - L'0');
            y = v / 10000; m = v / 100 % 100; d = v % 100;
        }
        if (!digits || m < 1 || m > 12 || d < 1 || d > DaysInMonth(y, m)) { err = line + L"日期格式錯誤「" + ds + L"」（應為 YYYYMMDD）"; return false; }
        if (flag != L"0" && flag != L"2") { err = line + L"「是否放假」只能是 0 或 2，實際為「" + flag + L"」"; return false; }
        if (!year) {
            if (y < 1912 || y > 2100) { err = line + L"年度超出支援範圍（1912–2100）：" + std::to_wstring(y); return false; }
            year = y;
        } else if (y != year) { err = line + L"混合了不同年度（" + std::to_wstring(year) + L" 與 " + std::to_wstring(y) + L"）"; return false; }

        size_t k = static_cast<size_t>(DayOfYear(y, m, d));
        if (seen[k]) { err = line + L"日期重複：" + ds; return false; }
        seen[k] = true;
        slots[k].m = m; slots[k].d = d; slots[k].off = flag == L"2"; slots[k].name = cell(colNote);
    }
    if (!year) { err = L"沒有任何日期資料"; return false; }

    Calendar cal;
    cal.year = year;
    size_t k = 0;
    for (int m = 1; m <= 12; m++) {
        for (int d = 1; d <= DaysInMonth(year, m); d++, k++) {
            if (!seen[k]) {
                wchar_t b[64];
                swprintf_s(b, L"缺少日期：%04d%02d%02d（需要整年每一天）", year, m, d);
                err = b;
                return false;
            }
            if (slots[k].off) cal.off++; else cal.work++;
            cal.days.push_back(slots[k]);
        }
    }
    out = cal;
    return true;
}

// ================= 農曆 =================
struct LunarRow { int newYear; int leap; int mask; };
static const int kLunarFirst = 1911, kLunarLast = 2100;
static const LunarRow kLunar[kLunarLast - kLunarFirst + 1] = {
#include "lunar_table.inc"
};

bool LunarOf(int y, int m, int d, LunarDate& out) {
    int ly = y;
    if (ly < kLunarFirst || ly > kLunarLast + 1) return false;
    long long day = DaysFromCivil(y, m, d);
    auto newYear = [](int year) {
        int v = kLunar[year - kLunarFirst].newYear;
        return DaysFromCivil(year, v / 100, v % 100);
    };
    if (ly > kLunarLast || day < newYear(ly)) ly--;
    if (ly < kLunarFirst) return false;
    const LunarRow& row = kLunar[ly - kLunarFirst];
    long long offset = day - newYear(ly);
    if (offset < 0) return false;
    int months = row.leap ? 13 : 12;
    for (int i = 1; i <= months; i++) {
        int len = (row.mask >> (i - 1)) & 1 ? 30 : 29;
        if (offset < len) {
            out.leap = row.leap > 0 && i == row.leap;
            out.month = (row.leap > 0 && i >= row.leap) ? i - 1 : i;
            out.day = static_cast<int>(offset) + 1;
            out.length = len;
            return true;
        }
        offset -= len;
    }
    return false;
}

// ================= 節氣 =================
static const wchar_t* const kTerms[24] = {
    L"春分", L"清明", L"穀雨", L"立夏", L"小滿", L"芒種", L"夏至", L"小暑", L"大暑", L"立秋", L"處暑", L"白露",
    L"秋分", L"寒露", L"霜降", L"立冬", L"小雪", L"大雪", L"冬至", L"小寒", L"大寒", L"立春", L"雨水", L"驚蟄" };

static double PyMod(double x, double y) {
    double r = fmod(x, y);
    return r < 0 ? r + y : r;
}

// 視黃經（度），Meeus《Astronomical Algorithms》第 25 章；minutes 為自 1970-01-01 起的 UTC 分鐘
static double SunLon(long long minutes) {
    const long long j2000 = DaysFromCivil(2000, 1, 1) * 1440 + 720;
    const double rad = 3.14159265358979323846 / 180.0;
    double t = (static_cast<double>((minutes - j2000) * 60) + 69) / 86400 / 36525;
    double l0 = 280.46646 + 36000.76983 * t + 0.0003032 * t * t;
    double m = (357.52911 + 35999.05029 * t - 0.0001537 * t * t) * rad;
    double c = ((1.914602 - 0.004817 * t) * sin(m) + (0.019993 - 0.000101 * t) * sin(2 * m)
                + 0.000289 * sin(3 * m));
    return PyMod(l0 + c - 0.00569 - 0.00478 * sin((125.04 - 1934.136 * t) * rad), 360.0);
}

static int Sector(double lon) {
    return static_cast<int>((lon - fmod(lon, 15.0)) / 15.0 + 0.5);
}

std::vector<Term> SolarTerms(int year, double& margin) {
    std::vector<Term> res;
    margin = 1e9;
    const long long start = DaysFromCivil(year, 1, 1) * 1440 - 8 * 60;   // 臺北時間
    long long i = 0;
    for (int m = 1; m <= 12; m++) {
        for (int d = 1; d <= DaysInMonth(year, m); d++, i++) {
            long long a = start + i * 1440, b = a + 1440;
            int k = Sector(SunLon(b));
            if (Sector(SunLon(a)) == k) continue;
            long long t = a;
            while (Sector(SunLon(t)) != k && t < b) t++;
            res.push_back({ m, d, kTerms[k % 24] });
            double mins = static_cast<double>(t - a);
            margin = (std::min)(margin, (std::min)(mins, 1440 - mins));
        }
    }
    return res;
}

// ================= 標籤 =================
static const wchar_t* const kNum[10] = { L"一", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九", L"十" };

static std::wstring DayName(int d) {
    if (d <= 10) return std::wstring(L"初") + kNum[d - 1];
    if (d < 20) return std::wstring(L"十") + kNum[d - 11];
    if (d == 20) return L"二十";
    return d < 30 ? std::wstring(L"廿") + kNum[d - 21] : std::wstring(L"三十");
}

static std::wstring MonthName(const LunarDate& l) {
    static const wchar_t* const n[12] = { L"正", L"二", L"三", L"四", L"五", L"六", L"七", L"八", L"九", L"十", L"十一", L"十二" };
    return std::wstring(l.leap ? L"閏" : L"") + n[l.month - 1] + L"月" + (l.length == 30 ? L"大" : L"小");
}

bool SubLabels(int year, std::vector<std::vector<std::wstring>>& out, double& margin, std::wstring& err) {
    std::vector<Term> terms = SolarTerms(year, margin);
    if (terms.size() != 24) { err = L"節氣計算失敗（應為 24 個）"; return false; }
    out.clear();
    size_t t = 0;
    for (int m = 1; m <= 12; m++) {
        for (int d = 1; d <= DaysInMonth(year, m); d++) {
            LunarDate l;
            if (!LunarOf(year, m, d, l)) { err = L"農曆換算超出支援範圍"; return false; }
            std::vector<std::wstring> parts;
            if (l.day == 1) parts.push_back(MonthName(l));
            if (t < terms.size() && terms[t].m == m && terms[t].d == d) parts.push_back(terms[t++].name);
            if (parts.empty()) parts.push_back(DayName(l.day));
            out.push_back(parts);
        }
    }
    return true;
}

// ================= HTML =================
static std::wstring Esc(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        switch (c) {
        case L'&': o += L"&amp;"; break;
        case L'<': o += L"&lt;"; break;
        case L'>': o += L"&gt;"; break;
        case L'"': o += L"&quot;"; break;
        case L'\'': o += L"&#x27;"; break;
        default: o += c;
        }
    }
    return o;
}

static std::wstring ShortName(const std::wstring& n) {
    static const wchar_t* const map[][2] = {
        { L"開國紀念日", L"元旦" }, { L"農曆除夕", L"除夕" }, { L"和平紀念日", L"和平紀念" }, { L"行憲紀念日", L"行憲紀念" },
        { L"孔子誕辰紀念日/教師節", L"教師節" }, { L"臺灣光復暨金門古寧頭大捷紀念日", L"光復節" } };
    for (auto& p : map) if (n == p[0]) return p[1];
    return n;
}

static const wchar_t* const kStyle = LR"css(<style>
@page { size: A4 landscape; margin: 6mm; }
* { box-sizing: border-box; margin: 0; padding: 0; -webkit-print-color-adjust: exact; print-color-adjust: exact; }
body { font-family: "Microsoft JhengHei", sans-serif; font-size: 14px; color: #263238; }
article { width: 284mm; height: 196mm; margin: 0 auto; display: flex; flex-direction: column; gap: 6px; break-after: page; overflow: hidden; }
article:last-child { break-after: auto; }
header { text-align: center; }
h1 { font-family: "DFKai-SB", "標楷體", serif; font-size: 27px; color: #1f3a5f; letter-spacing: 2px; line-height: 32px; }
header p { font-size: 12px; color: #607d8b; line-height: 14px; }
.k { display: inline-block; width: 11px; height: 11px; border-radius: 3px; margin: 0 4px 0 10px; vertical-align: -1px; }
main { flex: 1; display: grid; grid-template: repeat(2, minmax(0, 1fr)) / repeat(3, 1fr); gap: 7px; }
section { border: 1.5px solid #46627f; border-radius: 9px; overflow: hidden; display: flex; flex-direction: column; }
h2 { display: flex; justify-content: space-between; align-items: center; padding: 0 10px; height: 27px; font-size: 18px; color: #fff; background: linear-gradient(90deg, #1f3a5f, #3d6d99, #1f3a5f); }
s { text-decoration: none; font-size: 12px; font-weight: normal; opacity: .85; width: 52px; }
s:last-child { text-align: right; }
.grid { display: grid; grid-template-columns: repeat(7, 1fr); gap: 1px 2px; padding: 1px 4px; text-align: center; grid-auto-rows: 41px; }
.wk { grid-auto-rows: 21px; background: #eef3f8; font-weight: bold; }
u { text-decoration: none; line-height: 20px; }
u:first-child, u:last-child { color: #c2185b; }
.grid div { border-radius: 6px; display: flex; flex-direction: column; justify-content: center; white-space: nowrap; }
.grid b { font-size: 17px; line-height: 19px; }
.grid small { font-size: 11px; line-height: 11px; color: #607d8b; }
.off { background: #ffd9ec; }
.grid .off b { color: #c2185b; }
.named { background: #e0487f; color: #fff; }
.grid .named small { color: #fff; }
footer { flex: 1; border-top: 1px dashed #b0bec5; margin: 0 6px; padding-top: 2px; font-size: 12px; line-height: 15px; }
footer span { display: inline-block; margin-right: 8px; }
em { font-style: normal; font-weight: bold; color: #c2185b; }
@media screen { body { background: #eceff1; } article { background: #fff; margin: 12px auto; } }
</style></head><body>)css";

// 1、3、12 個月版面的覆寫樣式（6 個月即匯出版面，不需覆寫）
static const wchar_t* LayoutStyle(int months) {
    switch (months) {
    case 1: return LR"css(<style>
main { grid-template: minmax(0, 1fr) / 1fr; }
h2 { height: 54px; font-size: 34px; padding: 0 24px; }
s { font-size: 20px; width: 120px; }
.grid { grid-auto-rows: 86px; gap: 3px 6px; padding: 3px 10px; }
.wk { grid-auto-rows: 36px; font-size: 22px; }
u { line-height: 34px; }
.grid b { font-size: 36px; line-height: 40px; }
.grid small { font-size: 20px; line-height: 21px; }
footer { font-size: 20px; line-height: 26px; }
footer span { margin-right: 20px; }
</style>)css";
    case 3: return LR"css(<style>
main { grid-template: minmax(0, 1fr) / repeat(3, 1fr); }
h2 { height: 40px; font-size: 24px; }
s { font-size: 14px; width: 62px; }
.grid { grid-auto-rows: 84px; gap: 2px; padding: 2px 4px; }
.wk { grid-auto-rows: 30px; font-size: 18px; }
u { line-height: 28px; }
.grid b { font-size: 25px; line-height: 30px; }
.grid small { font-size: 12px; line-height: 14px; }
footer { font-size: 15px; line-height: 21px; }
</style>)css";
    case 12: return LR"css(<style>
main { grid-template: repeat(3, minmax(0, 1fr)) / repeat(4, 1fr); gap: 5px; }
h2 { height: 19px; font-size: 14px; }
s { font-size: 10px; }
.grid { grid-auto-rows: 31px; gap: 0 1px; padding: 0 2px; }
.wk { grid-auto-rows: 14px; font-size: 10px; }
u { line-height: 14px; }
.grid div { border-radius: 4px; }
.grid b { font-size: 13px; line-height: 12px; }
.grid small { font-size: 9px; line-height: 9px; }
footer { display: none; }
</style>)css";
    default: return L"";
    }
}

struct Note { int a, b; std::wstring name; };

bool RenderHtml(const Calendar& cal, std::string& html, std::wstring& warning, std::wstring& err, const Watermark* wm, int monthsPerPage) {
    if (monthsPerPage != 1 && monthsPerPage != 3 && monthsPerPage != 12) monthsPerPage = 6;
    std::vector<std::vector<std::wstring>> subs;
    double margin = 0;
    if (!SubLabels(cal.year, subs, margin, err)) return false;
    warning = margin < 15 ? L"有節氣時刻接近午夜，節氣日期請人工確認" : L"";

    std::vector<std::wstring> plain;
    for (int n = 1; n <= 30; n++) plain.push_back(DayName(n));

    const std::wstring roc = std::to_wstring(cal.year - 1911);
    std::wstring page = L"<!DOCTYPE html>\n<html lang=\"zh-Hant\"><head><meta charset=\"utf-8\"><title>" + roc + L" 年行事曆</title>\n";
    page += kStyle;
    if (monthsPerPage != 6) {
        const size_t head = page.find(L"</head>");
        page.insert(head, LayoutStyle(monthsPerPage));
    }

    size_t index = 0;   // 一年中的第幾天
    for (int m = 1; m <= 12; m++) {
        if ((m - 1) % monthsPerPage == 0) {
            page += L"<article><header><h1>中華民國" + roc + L"年（西元" + std::to_wstring(cal.year) + L"年）政府行政機關辦公日曆表</h1>"
                    L"<p><span class='k off'></span>週末<span class='k named'></span>節日／補假"
                    L"　全年上班 " + std::to_wstring(cal.work) + L" 天・放假 " + std::to_wstring(cal.off) + L" 天</p></header><main>";
        }
        std::wstring cells;
        std::vector<Note> notes;
        int work = 0, off = 0;
        int first = Weekday(cal.year, m, 1), count = DaysInMonth(cal.year, m);
        for (int i = 0; i < first; i++) cells += L"<i></i>";
        for (int d = 1; d <= count; d++, index++) {
            const Day& day = cal.days[index];
            if (day.off) off++; else work++;
            const wchar_t* cls = day.off ? (day.name.empty() ? L"off" : L"named") : L"";
            std::vector<std::wstring> labels = subs[index];
            if (!day.name.empty()) {
                std::wstring s = ShortName(day.name);
                std::vector<std::wstring> kept(1, s);
                // 保留月首與節氣；節日名稱取代一般農曆日
                for (const std::wstring& x : labels)
                    if (std::find(plain.begin(), plain.end(), x) == plain.end() && s.find(x) == std::wstring::npos) kept.push_back(x);
                labels = kept;
                if (!notes.empty() && notes.back().name == day.name && notes.back().b == d - 1) notes.back().b = d;
                else notes.push_back({ d, d, day.name });
            }
            cells += std::wstring(L"<div class=\"") + cls + L"\"><b>" + std::to_wstring(d) + L"</b>";
            for (const std::wstring& s : labels) cells += L"<small>" + Esc(s) + L"</small>";
            cells += L"</div>";
        }
        for (int i = first + count; i < 42; i++) cells += L"<i></i>";

        std::wstring title = m <= 10 ? std::wstring(kNum[m - 1]) : std::wstring(L"十") + kNum[m - 11];
        page += L"<section><h2><s>上班 " + std::to_wstring(work) + L"</s>" + title + L"　月<s>放假 " + std::to_wstring(off) + L"</s></h2>"
                L"<div class=\"grid wk\"><u>日</u><u>一</u><u>二</u><u>三</u><u>四</u><u>五</u><u>六</u></div><div class=\"grid\">" + cells + L"</div><footer>";
        for (const Note& n : notes) {
            page += L"<span><em>" + std::to_wstring(n.a);
            if (n.a != n.b) page += L"–" + std::to_wstring(n.b);
            page += L"</em> " + Esc(n.name) + L"</span>";
        }
        page += L"</footer></section>";
        if (m % monthsPerPage == 0) page += L"</main></article>";
    }
    page += L"</body></html>\n";

    std::wstring crlf;
    crlf.reserve(page.size() + 64);
    for (wchar_t c : page) {
        if (c == L'\n') crlf += L'\r';
        crlf += c;
    }
    html = Utf8(crlf);
#ifndef _M_CEE
    if (wm) ApplyWatermark(html, *wm, monthsPerPage);
#else
    static_cast<void>(wm);   // 農曆檢查工具（C++/CLI）不需要底圖
#endif
    return true;
}

}  // namespace oc
