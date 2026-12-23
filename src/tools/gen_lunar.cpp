// 建置工具（C++/CLI）：由 .NET ChineseLunisolarCalendar 產生 lunar_table.inc
//   gen_lunar <輸出檔>     產生資料表（農曆 1911–2100 年）
//   gen_lunar --check      （以 /DLUNAR_CHECK 編譯）比對 1912-01-01 至 2100-12-31 每一天
#ifdef LUNAR_CHECK
#include "../calendar.h"
#endif
#include <stdio.h>

using namespace System;
using namespace System::Globalization;

#ifdef LUNAR_CHECK
int wmain() {
    ChineseLunisolarCalendar^ c = gcnew ChineseLunisolarCalendar();
    DateTime d(1912, 1, 1), end(2100, 12, 31);
    int days = 0, bad = 0;
    for (; d <= end; d = d.AddDays(1), days++) {
        int y = c->GetYear(d), m = c->GetMonth(d), l = c->GetLeapMonth(y);
        bool leap = l > 0 && m == l;
        int number = (l > 0 && m >= l) ? m - 1 : m;
        int day = c->GetDayOfMonth(d), length = c->GetDaysInMonth(y, m);
        oc::LunarDate got;
        if (!oc::LunarOf(d.Year, d.Month, d.Day, got) || got.month != number || got.day != day || got.length != length || got.leap != leap) {
            if (bad < 10) printf("mismatch %04d-%02d-%02d\n", d.Year, d.Month, d.Day);
            bad++;
        }
    }
    printf("lunar check: %d days, %d mismatches\n", days, bad);
    return bad ? 1 : 0;
}
#else
int wmain(int argc, wchar_t** argv) {
    if (argc != 2) { fprintf(stderr, "usage: gen_lunar <out.inc>\n"); return 2; }
    FILE* f = nullptr;
    if (_wfopen_s(&f, argv[1], L"wb") || !f) { fprintf(stderr, "cannot write\n"); return 1; }
    ChineseLunisolarCalendar^ c = gcnew ChineseLunisolarCalendar();
    fprintf(f, "// 由 src/tools/gen_lunar.cpp 產生，請勿手動修改。\r\n");
    fprintf(f, "// { 農曆新年（月*100+日）, 閏月序號（0 表示無）, 大月位元遮罩 }\r\n");
    for (int y = 1911; y <= 2100; y++) {
        DateTime ny = c->ToDateTime(y, 1, 1, 0, 0, 0, 0);
        int leap = c->GetLeapMonth(y), months = leap > 0 ? 13 : 12, mask = 0;
        for (int m = 1; m <= months; m++)
            if (c->GetDaysInMonth(y, m) == 30) mask |= 1 << (m - 1);
        fprintf(f, "{ %d, %d, 0x%04X },  // %d\r\n", ny.Month * 100 + ny.Day, leap, mask, y);
    }
    fclose(f);
    printf("lunar table written\n");
    return 0;
}
#endif
