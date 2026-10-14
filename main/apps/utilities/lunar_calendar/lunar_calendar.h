/**
 * @file lunar_calendar.h
 * @brief 公历 → 农历离线转换 (内置 1900-2099 年数据表, 无网络依赖)
 *
 * 数据表取自 lunardate(Python) 库的 YEAR_INFOS, 与其公历→农历转换
 * 对 1900-01-31 ~ 2099-12-31 全部日期交叉验证零差异; 闰月与已知事实
 * 核对无误 (如 2023 闰二月, 2025 闰六月, 2033 闰十一月).
 * 每年一个 uint32_t:
 *   bit 0-3   闰月月份 (0 = 无闰月)
 *   bit 4-15  正月..腊月大小月标志 (1 = 大月30天)
 *   bit 16    闰月为大月
 * 基准: 1900-01-31 = 农历1900年正月初一
 */
#pragma once

namespace LUNAR_CALENDAR
{
    struct LunarDate
    {
        int year;  /* 农历年 */
        int month; /* 1..12 */
        int day;   /* 1..30 */
        bool leap; /* 该月是否为闰月 */
    };

    /**
     * @brief 公历转农历. 年份支持 1900-2099, 超出范围返回 false 且
     *        不写入 out.
     */
    bool solar_to_lunar(int year, int month, int day, LunarDate* out);

    /** 农历月名: 正月/二月/.../十月/冬月/腊月, 闰月带 "闰" 前缀 */
    const char* lunar_month_name(int month, bool leap);

    /** 农历日名: 初一..初十 / 十一..十九 / 二十 / 廿一..廿九 / 三十 */
    const char* lunar_day_name(int day);
}
