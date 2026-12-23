// 核心邏輯測試。用法：calendar_test <src\tests\data 資料夾>
#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>
#include "../calendar.h"
#include "../export.h"
#include "../sched.h"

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

    // 排程時段
    oc::Sched s;
    s.hh = 8; s.mm = 30;
    SYSTEMTIME st = {};
    st.wYear = 2027; st.wMonth = 3; st.wDay = 10; st.wHour = 8; st.wMinute = 29;   // 週三
    FILETIME ft;
    SystemTimeToFileTime(&st, &ft);
    int64_t now = (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    SYSTEMTIME r = oc::TicksToSystemTime(oc::LatestSlot(s, now));
    CHECK(r.wDay == 9 && r.wHour == 8 && r.wMinute == 30, "daily latest (yesterday)");
    r = oc::TicksToSystemTime(oc::NextSlot(s, now));
    CHECK(r.wDay == 10, "daily next (today)");
    s.weekly = true; s.day = 1;
    r = oc::TicksToSystemTime(oc::LatestSlot(s, now));
    CHECK(r.wDay == 8, "weekly latest (Monday)");
    r = oc::TicksToSystemTime(oc::NextSlot(s, now));
    CHECK(r.wDay == 15, "weekly next");

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
