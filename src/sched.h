// 排程時間計算（本地時間，單位為 FILETIME 的 100ns）
#pragma once
#include <windows.h>
#include <stdint.h>

namespace oc {

struct Sched {
    bool weekly = false;
    int day = 1;          // 0 = 週日
    int hh = 8, mm = 0;
};

static const int64_t kDayTicks = 864000000000LL;

inline int64_t LocalNowTicks() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    FILETIME f;
    SystemTimeToFileTime(&st, &f);
    return (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}

inline SYSTEMTIME TicksToSystemTime(int64_t t) {
    FILETIME f;
    f.dwLowDateTime = static_cast<DWORD>(t & 0xFFFFFFFF);
    f.dwHighDateTime = static_cast<DWORD>(t >> 32);
    SYSTEMTIME st = {};
    FileTimeToSystemTime(&f, &st);
    return st;
}

// 不晚於 now 的最近一次排定時間
inline int64_t LatestSlot(const Sched& s, int64_t now) {
    SYSTEMTIME st = TicksToSystemTime(now);
    SYSTEMTIME at = {};
    at.wYear = st.wYear; at.wMonth = st.wMonth; at.wDay = st.wDay;
    at.wHour = static_cast<WORD>(s.hh); at.wMinute = static_cast<WORD>(s.mm);
    FILETIME f;
    SystemTimeToFileTime(&at, &f);
    int64_t slot = (static_cast<int64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    if (!s.weekly) {
        if (slot > now) slot -= kDayTicks;
    } else {
        slot -= static_cast<int64_t>((st.wDayOfWeek - s.day + 7) % 7) * kDayTicks;
        if (slot > now) slot -= 7 * kDayTicks;
    }
    return slot;
}

inline int64_t NextSlot(const Sched& s, int64_t now) {
    return LatestSlot(s, now) + (s.weekly ? 7 * kDayTicks : kDayTicks);
}

}  // namespace oc
