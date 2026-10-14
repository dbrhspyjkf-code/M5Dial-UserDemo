/**
 * @file led_matrix.h
 * @brief PORT A 外接 40x8 WS2812 灯阵 (5 块 8x8 Unit-Puzzle 串接) 的
 *        常驻后台通知器.
 *
 * 移植自 M5Tab5-UserDemo 的 app_email_led / app_stocks LED 部分
 * (同一块灯阵, 同一套驱动参数), 合并成一个按优先级仲裁的状态机:
 *
 *   1. 夜间 (00:00-06:59)           -> 全灭 (与 idle_screen 夜间熄屏一致)
 *   2. STOCK app 打开               -> 股票 ticker: 每只一条
 *                                      "代码 现价 ±涨跌幅%", 涨=红/跌=绿/平=灰,
 *                                      滚完黑屏 1s 切下一只
 *   3. 未读邮件 > 0                  -> 蓝色 信封图标 + "MAIL",
 *                                      居中静止、亮灭各 ~1s 间歇闪烁
 *   4. Launcher 屏保 (待机)          -> 待机信息轮播 (2026-09-26):
 *                                      "GLM nn%" / "RT h:mm" / "HH:MM"
 *                                      / "MM-DD WD" 居中静止各 ~7s,
 *                                      段间黑屏间隔, 全部不滚动
 *   5. 其他 (正常使用中)             -> 全灭
 *
 * 硬件说明:
 *   - M5Dial PORT A (Grove) 的两根信号线是 G13(SDA, 黄线) 和 G15(SCL, 白线).
 *     灯阵 DIN 具体接在哪根不确定时, 保持 LED_MATRIX_DUAL_DRIVE=1:
 *     两根同时输出相同的 RMT 数据, 接对的那根自然点亮, 悬空的那根无害.
 *     确定接线后可置 0 并把 LED_MATRIX_DIN_GPIO 改成实际引脚, 省一路 RMT.
 *   - 触摸屏/RC522 在 G11/G12 的 I2C_NUM_0 上, 与本模块无冲突.
 *   - Tab5 上 PORT A 还被 LoRa/灯阵 app 抢用, 需要所有权交接; M5Dial 上
 *     PORT A 只有本模块使用, strip 始终由 notifier 任务独占驱动, 无交接竞争.
 */
#pragma once
#include <vector>
#include "../stock_client/stock_client.h"

namespace LED_MATRIX
{
    /* ── 配置 ──────────────────────────────────────────────────────── */
    /* DIN 接的 PORT A 信号脚 (单驱模式生效; 双驱模式两脚同时输出) */
    #define LED_MATRIX_DIN_GPIO     13      /* G13 = Grove SDA (黄线) */
    #define LED_MATRIX_DIN_GPIO2    15      /* G15 = Grove SCL (白线) */
    #define LED_MATRIX_DUAL_DRIVE   1       /* 1: 两脚同发, 免去试错 */

    /* 5 块 8x8 串成 40x8 横排, 与 Tab5 灯阵完全一致 (含安装方向) */
    #define LED_MATRIX_PANELS       5
    #define LED_MATRIX_PANEL        8
    #define LED_MATRIX_W            (LED_MATRIX_PANELS * LED_MATRIX_PANEL)  /* 40 */
    #define LED_MATRIX_H            LED_MATRIX_PANEL                        /* 8  */
    #define LED_MATRIX_N            (LED_MATRIX_W * LED_MATRIX_H)           /* 320 */

    /* 全局亮度 (out of 256). 2026-09-26 调整轨迹: 48→32→24→18→22 (最终定档) */
    #define LED_MATRIX_BRIGHTNESS   22

    /* ── API (线程安全, 可在任意任务调用) ──────────────────────────── */

    /**
     * @brief 启动后台通知任务. main.cpp 里 WiFi 起来后调用一次.
     *        任务每 ~33ms 渲染一帧, 按上面的优先级仲裁.
     */
    void init();

    /** STOCK app (MoreMenu) 打开期间置 true, 关闭时置 false. */
    void set_stock_active(bool on);

    /** 拷贝一份自选股数据供 ticker 显示 (MoreMenu fetch 成功后调用). */
    void post_stocks(const std::vector<STOCK_CLIENT::StockItem>& items);

    /** Launcher 屏保进入/退出时同步, 驱动待机 GLM 用量显示. */
    void set_screensaver(bool on);

    /** 未读邮件总数 (launcher 后台 worker 每 2min 更新), >0 显示 NEW EMAIL. */
    void set_unread(int n);

    /** GLM 5h 窗口用量 (launcher 后台 worker 每 5min 更新):
     *  valid=false 或 pct<0 表示无数据 (LED 显示 "GLM--");
     *  reset_epoch_ms 为窗口重置时刻 (Unix 毫秒), 倒计时本地实时推算. */
    void set_glm(bool valid, int pct_5h_remaining, long long reset_epoch_ms);
}
