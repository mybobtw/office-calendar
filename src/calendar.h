// 行事曆核心：CSV 解碼／解析／驗證、農曆、節氣、HTML 產生
#pragma once
#include <string>
#include <vector>

namespace oc {

struct Watermark;

struct Day {
    int m = 0, d = 0;
    bool off = false;          // 是否放假（CSV 值 2）
    std::wstring name;         // 備註
};

struct Calendar {
    int year = 0;              // 西元年
    int work = 0, off = 0;     // 全年上班／放假天數
    std::vector<Day> days;     // 依日期排序，含整年每一天
};

struct LunarDate {
    int month = 0, day = 0, length = 0;
    bool leap = false;
};

struct Term {
    int m = 0, d = 0;
    const wchar_t* name = L"";
};

bool DecodeText(const std::string& bytes, std::wstring& out, std::wstring& err);
bool ParseCsv(const std::string& bytes, Calendar& out, std::wstring& err);
int DaysInMonth(int year, int month);
int Weekday(int year, int month, int day);   // 0 = 週日
bool LunarOf(int year, int month, int day, LunarDate& out);
std::vector<Term> SolarTerms(int year, double& marginMinutes);
// 每天的小字標籤（農曆日／月首／節氣），索引為「一年中的第幾天」(0 起)
bool SubLabels(int year, std::vector<std::vector<std::wstring>>& out, double& marginMinutes, std::wstring& err);
// 產生 UTF-8（無 BOM）、CRLF 的 HTML；wm 不為空時加上底圖。
// monthsPerPage（1、3、6、12）只供程式內預覽使用，匯出固定為 6。
bool RenderHtml(const Calendar& cal, std::string& html, std::wstring& warning, std::wstring& err, const Watermark* wm = nullptr, int monthsPerPage = 6);
std::string Utf8(const std::wstring& s);

}  // namespace oc
