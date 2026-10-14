/**
 * @file lunar_calendar.cpp
 * @see lunar_calendar.h
 */
#include "lunar_calendar.h"
#include <cstdint>

namespace LUNAR_CALENDAR
{
    namespace
    {
        /* 1900-2099, 每年一条, 编码见头文件说明 */
        static const uint32_t LUNAR_INFO[] = {
            0x04bd8, 0x04ae0, 0x0a570, 0x054d5, 0x0d260, 0x0d950, 0x16554, 0x056a0,
            0x09ad0, 0x055d2, 0x04ae0, 0x0a5b6, 0x0a4d0, 0x0d250, 0x1d255, 0x0b540,
            0x0d6a0, 0x0ada2, 0x095b0, 0x14977, 0x04970, 0x0a4b0, 0x0b4b5, 0x06a50,
            0x06d40, 0x1ab54, 0x02b60, 0x09570, 0x052f2, 0x04970, 0x06566, 0x0d4a0,
            0x0ea50, 0x06e95, 0x05ad0, 0x02b60, 0x186e3, 0x092e0, 0x1c8d7, 0x0c950,
            0x0d4a0, 0x1d8a6, 0x0b550, 0x056a0, 0x1a5b4, 0x025d0, 0x092d0, 0x0d2b2,
            0x0a950, 0x0b557, 0x06ca0, 0x0b550, 0x15355, 0x04da0, 0x0a5d0, 0x14573,
            0x052b0, 0x0a9a8, 0x0e950, 0x06aa0, 0x0aea6, 0x0ab50, 0x04b60, 0x0aae4,
            0x0a570, 0x05260, 0x0f263, 0x0d950, 0x05b57, 0x056a0, 0x096d0, 0x04dd5,
            0x04ad0, 0x0a4d0, 0x0d4d4, 0x0d250, 0x0d558, 0x0b540, 0x0b5a0, 0x195a6,
            0x095b0, 0x049b0, 0x0a974, 0x0a4b0, 0x0b27a, 0x06a50, 0x06d40, 0x0af46,
            0x0ab60, 0x09570, 0x04af5, 0x04970, 0x064b0, 0x074a3, 0x0ea50, 0x06b58,
            0x05ac0, 0x0ab60, 0x096d5, 0x092e0, 0x0c960, 0x0d954, 0x0d4a0, 0x0da50,
            0x07552, 0x056a0, 0x0abb7, 0x025d0, 0x092d0, 0x0cab5, 0x0a950, 0x0b4a0,
            0x0baa4, 0x0ad50, 0x055d9, 0x04ba0, 0x0a5b0, 0x15176, 0x052b0, 0x0a930,
            0x07954, 0x06aa0, 0x0ad50, 0x05b52, 0x04b60, 0x0a6e6, 0x0a4e0, 0x0d260,
            0x0ea65, 0x0d530, 0x05aa0, 0x076a3, 0x096d0, 0x04afb, 0x04ad0, 0x0a4d0,
            0x1d0b6, 0x0d250, 0x0d520, 0x0dd45, 0x0b5a0, 0x056d0, 0x055b2, 0x049b0,
            0x0a577, 0x0a4b0, 0x0aa50, 0x1b255, 0x06d20, 0x0ada0, 0x14b63, 0x09370,
            0x049f8, 0x04970, 0x064b0, 0x168a6, 0x0ea50, 0x06aa0, 0x1a6c4, 0x0aae0,
            0x092e0, 0x0d2e3, 0x0c960, 0x0d557, 0x0d4a0, 0x0da50, 0x05d55, 0x056a0,
            0x0a6d0, 0x055d4, 0x052d0, 0x0a9b8, 0x0a950, 0x0b4a0, 0x0b6a6, 0x0ad50,
            0x055a0, 0x0aba4, 0x0a5b0, 0x052b0, 0x0b273, 0x06930, 0x07337, 0x06aa0,
            0x0ad50, 0x14b55, 0x04b60, 0x0a570, 0x054e4, 0x0d160, 0x0e968, 0x0d520,
            0x0daa0, 0x16aa6, 0x056d0, 0x04ae0, 0x0a9d4, 0x0a2d0, 0x0d150, 0x0f252,
        };

        int leap_month(int y)
        {
            return (int)(LUNAR_INFO[y - 1900] & 0xF);
        }

        int leap_days(int y)
        {
            if (leap_month(y) == 0)
                return 0;
            return (LUNAR_INFO[y - 1900] & 0x10000) ? 30 : 29;
        }

        /* 农历年总天数 = 12 * 29 + 大月数 + 闰月天数 */
        int year_days(int y)
        {
            const uint32_t info = LUNAR_INFO[y - 1900];
            int days = 348;
            for (uint32_t i = 0x8000; i > 0x8; i >>= 1)
                if (info & i)
                    days++;
            return days + leap_days(y);
        }

        /* 第 m 个农历月 (1..12) 的天数, 0x10000>>1 = 0x8000 对应正月 */
        int month_days(int y, int m)
        {
            return (LUNAR_INFO[y - 1900] & (0x10000 >> m)) ? 30 : 29;
        }

        /* 农历基准 1900-01-31 (正月初一) 相对 1970-01-01 的天数偏移 */
        const long BASE_DAYS_1900_01_31 = -25537;
    } // namespace

    bool solar_to_lunar(int year, int month, int day, LunarDate* out)
    {
        if (out == nullptr)
            return false;
        if (year < 1900 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31)
            return false;

        /* 公历日期 → 距 1970-01-01 天数 (Howard Hinnant days_from_civil) */
        long cy = year;
        const long cm = month;
        cy -= cm <= 2;
        const long era = (cy >= 0 ? cy : cy - 399) / 400;
        const unsigned long yoe = (unsigned long)(cy - era * 400);
        const unsigned long doy = (153u * (cm + (cm > 2 ? -3 : 9)) + 2u) / 5u + (unsigned long)day - 1u;
        const unsigned long doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
        const long days = era * 146097L + (long)doe - 719468L;

        long offset = days - BASE_DAYS_1900_01_31; /* 距农历基准的天数 */
        if (offset < 0)
            return false;

        int lyear = 1900;
        int temp = 0;
        for (; lyear <= 2099; lyear++)
        {
            temp = year_days(lyear);
            if (offset < temp)
                break;
            offset -= temp;
        }
        if (lyear > 2099)
            return false;

        const int leap = leap_month(lyear);
        bool is_leap = false;
        int m = 1;
        for (; m <= 13; m++)
        {
            if (leap > 0 && m == leap + 1 && !is_leap)
            {
                /* 遇到闰月位: 先走闰月本身 */
                m--;
                is_leap = true;
                temp = leap_days(lyear);
            }
            else
            {
                temp = month_days(lyear, m);
            }
            if (is_leap && m == leap + 1)
                is_leap = false;
            if (offset < temp)
                break;
            offset -= temp;
        }
        if (m > 13)
            return false;

        out->year = lyear;
        out->month = m;
        out->day = (int)offset + 1;
        out->leap = is_leap;
        return true;
    }

    const char* lunar_month_name(int month, bool leap)
    {
        static const char* NAMES[12] = { "正月", "二月", "三月", "四月", "五月", "六月",
                                         "七月", "八月", "九月", "十月", "冬月", "腊月" };
        static const char* LEAP_NAMES[12] = { "闰正月", "闰二月", "闰三月", "闰四月", "闰五月", "闰六月",
                                              "闰七月", "闰八月", "闰九月", "闰十月", "闰冬月", "闰腊月" };
        if (month < 1 || month > 12)
            return "";
        return leap ? LEAP_NAMES[month - 1] : NAMES[month - 1];
    }

    const char* lunar_day_name(int day)
    {
        static const char* NAMES[] = {
            "*", "初一", "初二", "初三", "初四", "初五", "初六", "初七", "初八", "初九", "初十",
            "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九", "二十",
            "廿一", "廿二", "廿三", "廿四", "廿五", "廿六", "廿七", "廿八", "廿九", "三十"
        };
        if (day < 1 || day > 30)
            return "";
        return NAMES[day];
    }
}
