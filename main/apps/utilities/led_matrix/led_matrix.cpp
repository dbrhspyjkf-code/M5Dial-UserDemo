/**
 * @file led_matrix.cpp
 * @brief PORT A 40x8 WS2812 灯阵通知器 — 实现见 led_matrix.h 头注释.
 *
 * 驱动参数 (RMT 10MHz / GRB / 走线补偿 / 亮度 48) 逐项对齐 M5Tab5-UserDemo
 * 的 app_email_led + app_stocks, 是同一块灯阵在不同主控上的移植:
 * Tab5 需要在 灯阵app/LoRa/邮件通知/自选股 之间交接 PORT A 所有权; M5Dial
 * 上 PORT A 只有本模块使用, strip 全程由 notifier 任务独占, 无交接竞争.
 */
#include "led_matrix.h"
#include "font5x7.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <led_strip.h>

#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

static const char* TAG = "led_matrix";

namespace LED_MATRIX
{

/* ── 字体度量 (与 font5x7.c 一致) ──────────────────────────────────── */
static constexpr int CHAR_W   = 5;
static constexpr int CHAR_H   = 7;
static constexpr int CHAR_GAP = 1;
static constexpr int CELL     = CHAR_W + CHAR_GAP;   /* 每字符 6px */
static constexpr int Y_OFF    = 0;                   /* (8-7)/2 顶部对齐, Tab5 同款 */

/* ── 状态输入 (跨线程) ─────────────────────────────────────────────── */
static std::atomic<bool> s_stock_active{false};
static std::atomic<int>  s_unread{0};
static std::atomic<bool> s_screensaver{false};
static std::atomic<bool> s_glm_valid{false};
static std::atomic<int>  s_glm_pct{0};          /* 5h 窗口剩余百分比 */
static std::atomic<long long> s_glm_reset_ms{0}; /* 窗口重置时刻, Unix 毫秒 */

static std::mutex s_stocks_mu;
static std::vector<STOCK_CLIENT::StockItem> s_stocks;
static std::atomic<bool> s_stock_data_changed{false};  /* 数据变了 → 下帧重置 ticker 段 */

/* ── 硬件 (仅 notifier 任务访问) ───────────────────────────────────── */
#if LED_MATRIX_DUAL_DRIVE
    static constexpr int STRIP_COUNT = 2;
#else
    static constexpr int STRIP_COUNT = 1;
#endif
static led_strip_handle_t s_strips[STRIP_COUNT] = {};
static bool s_strips_up = false;

/* set_stock_active(false) 同步等待 notifier 完成本次 standDown 的确认:
 * 否则 RMT/strip 缓冲要在 launcher 的 "app 退出后 free mem" 泄漏检测
 * 之后才归还, 每次关 STOCK 都会误报几 KB. */
static SemaphoreHandle_t s_standdown_ack = nullptr;

/* ── 渲染状态 (仅 notifier 任务访问) ───────────────────────────────── */
enum class Mode { OFF, STOCK, EMAIL, IDLE };
static Mode     s_mode = Mode::OFF;
static int      s_stock_idx = 0;
static int      s_seg_state = 0;      /* IDLE 轮播段号 0-7: 偶数=内容(GLM/RT/时间/日期), 奇数=黑屏间隔 */
/* 段内帧计数: 滚动位置由它驱动 (每 N 帧推进 1px), 而非 wall-clock.
 * 之前用 seg_t / ms_per_px 算位置, 帧周期 (33~38ms 波动) 与滚动速度不成
 * 整数倍时, 像素步进间隔在 1~2 帧间交替 (STOCK 50ms/px 抖得最厉害;
 * EMAIL 150ms/px 每帧画面几乎不变所以看不出) — 即用户反馈的"闪烁".
 * 帧驱动后步进严格均匀, 对帧率波动也不敏感. */
static int64_t  s_seg_frames = 0;

/* ── 节奏常量 (全部取自 Tab5) ──────────────────────────────────────── */
/* 节奏常量: 帧数 @ ~30fps, 帧驱动 (见 s_seg_frames 注释) */
static constexpr int STOCK_FRAMES_PER_PX      = 5;   /* 与 EMAIL 一致 (用户反馈: 快节奏仍闪) */
static constexpr int STOCK_PAUSE_FRAMES       = 30;  /* ~1s 黑屏 */
static constexpr int EMAIL_BLINK_ON_FRAMES    = 30;  /* 邮件提示: 亮 ~1s (2026-09-26 改为图标+MAIL 静止闪烁, 不再滚动) */
static constexpr int EMAIL_BLINK_OFF_FRAMES   = 30;  /* 灭 ~1s */
static constexpr int IDLE_HOLD_FRAMES         = 200; /* ~7s 静止段时长 */
static constexpr int IDLE_PAUSE_FRAMES        = 45;  /* ~1.5s 黑屏间隔 */

/* ════════════════════════ strip 管理 ═══════════════════════════════ */

static void _strips_deinit_locked()
{
    for (int i = 0; i < STRIP_COUNT; i++)
    {
        if (s_strips[i])
        {
            led_strip_clear(s_strips[i]);
            led_strip_refresh(s_strips[i]);
            led_strip_del(s_strips[i]);
            s_strips[i] = nullptr;
        }
    }
    s_strips_up = false;
}

/* 懒初始化: 第一次需要点亮时才占 RMT 通道; 失败下一 tick 重试 (Tab5 同款容错) */
static bool _strips_init()
{
    if (s_strips_up) return true;

    const int gpios[2] = { LED_MATRIX_DIN_GPIO, LED_MATRIX_DIN_GPIO2 };
    int ok = 0;

    for (int i = 0; i < STRIP_COUNT; i++)
    {
        led_strip_config_t strip_cfg = {};
        strip_cfg.strip_gpio_num  = gpios[i];
        strip_cfg.max_leds        = LED_MATRIX_N;
        strip_cfg.led_model       = LED_MODEL_WS2812;
        /* 本组件是 led_strip 2.5.3 (旧字段名, 同 factory test 的 io_test_rgb.c);
         * Tab5 项目里的更新版本叫 color_component_format, 语义相同 */
        strip_cfg.led_pixel_format = LED_PIXEL_FORMAT_GRB;

        led_strip_rmt_config_t rmt_cfg = {};
        rmt_cfg.resolution_hz     = 10 * 1000 * 1000;
        /* 本机 ESP32-S3 每 RMT 通道 48 words (Tab5 的 P4 更大): 48 = 单通道
         * 原生容量, 不跨块借用, 双驱两条 strip 各占 1 个 TX 通道.
         * 之前设 64 时第二条 init 失败, 实测日志可查. */
        rmt_cfg.mem_block_symbols = 48;

        esp_err_t err = led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_strips[i]);
        if (err == ESP_OK)
        {
            led_strip_clear(s_strips[i]);
            ok++;
        }
        else
        {
            ESP_LOGW(TAG, "strip on GPIO%d init failed: %s (will retry)",
                     gpios[i], esp_err_to_name(err));
            s_strips[i] = nullptr;
        }
    }

    if (ok == 0)
    {
        _strips_deinit_locked();
        return false;
    }
    s_strips_up = true;
    return true;
}

static void _stand_down()
{
    if (s_strips_up)
        _strips_deinit_locked();
}

/* ════════════════════════ 像素原语 ══════════════════════════════════ */

/* 走线映射, 与 Tab5 完全一致: 5 块 8x8 串成 40x8 横排, 面板物理逆时针偏转
 * 90°, 顺时针补偿 → panel*64 + lx*8 + (7-y). */
static inline int _xy2i(int x, int y)
{
    int panel = x / LED_MATRIX_PANEL;
    int lx    = x % LED_MATRIX_PANEL;
    return panel * (LED_MATRIX_PANEL * LED_MATRIX_PANEL)
         + lx * LED_MATRIX_PANEL + (LED_MATRIX_PANEL - 1 - y);
}

/* 双驱模式: 同一逻辑像素写进两路 strip 缓冲, 接对 DIN 的那路点亮,
 * 悬空的那路数据无人接收, 无副作用. */
static void _set_pixel_xy(int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    if (x < 0 || x >= LED_MATRIX_W || y < 0 || y >= LED_MATRIX_H) return;
    r = (r * LED_MATRIX_BRIGHTNESS) >> 8;
    g = (g * LED_MATRIX_BRIGHTNESS) >> 8;
    b = (b * LED_MATRIX_BRIGHTNESS) >> 8;
    int i = _xy2i(x, y);
    for (int s = 0; s < STRIP_COUNT; s++)
        if (s_strips[s]) led_strip_set_pixel(s_strips[s], i, r, g, b);
}

/* 只清缓冲不刷新 — led_strip_clear() 内部 memset+refresh 会造成
 * 「黑一下→画字」两次刷新 = 闪屏, Tab5 上踩过的同一个坑. */
static void _clear_buf()
{
    for (int s = 0; s < STRIP_COUNT; s++)
        if (s_strips[s])
            for (int i = 0; i < LED_MATRIX_N; i++)
                led_strip_set_pixel(s_strips[s], i, 0, 0, 0);
}

static void _refresh()
{
    for (int s = 0; s < STRIP_COUNT; s++)
        if (s_strips[s]) led_strip_refresh(s_strips[s]);
}

/* 窄字符收步: 空格/连字符/冒号字形只占中间 1-2 列, 步进收窄到 2px+gap.
 * 否则 "09-26SA" 41px 超 40px 屏宽被裁边; 收窄后 38px 可完整居中. */
static inline int _char_advance(char c)
{
    /* ':' 保持正常步进: 冒号字形在 5px 格正中 (col2), 左右均衡;
     * 窄化会贴住分钟数 (用户 2026-09-26 反馈)。各段宽度验算:
     * "GLM 79%"/"RT 3:20"/"09`26SA" 均 38px, "22:07" 29px。 */
    return (c == ' ' || c == '-' || c == '`') ? 3 : CELL;
}

static int _text_w(const char* s)
{
    int w = 0;
    for (const char* p = s; *p; ++p) w += _char_advance(*p);
    return w - CHAR_GAP;
}

/* 从 x_start 起画一段 5x7 文本 (a-z 自动转大写, 非法字符按 '?') */
static void _draw_text(const char* text, int x_start, uint8_t r, uint8_t g, uint8_t b)
{
    int x = x_start;
    for (const char* p = text; *p; ++p)
    {
        char c = *p;
        if (c >= 'a' && c <= 'z') c -= ('a' - 'A');
        if (c < 0x20 || c > 0x7E) c = '?';
        if (c != ' ')
        {
            const uint8_t* bmp = font5x7[c - 0x20];
            for (int col = 0; col < CHAR_W; col++)
            {
                int px = x + col;
                if (px < 0 || px >= LED_MATRIX_W) continue;
                for (int row = 0; row < CHAR_H; row++)
                    if (bmp[row] & (1 << (4 - col)))
                        _set_pixel_xy(px, Y_OFF + row, r, g, b);
            }
        }
        x += _char_advance(c);
        if (x >= LED_MATRIX_W) break;
    }
}

/* ════════════════════════ 模式仲裁 ══════════════════════════════════ */

/* 夜间 00:00-06:59 全灭, 与 idle_screen 的夜间熄屏窗口一致:
 * 屏幕灭的时候 LED 也不该亮着打扰. */
static bool _is_night()
{
    time_t t = time(nullptr);
    struct tm lt = {};
    localtime_r(&t, &lt);
    return lt.tm_hour < 7;
}

static size_t _stock_count()
{
    std::lock_guard<std::mutex> lk(s_stocks_mu);
    return s_stocks.size();
}

static Mode _resolve_mode()
{
    if (_is_night()) return Mode::OFF;
    if (s_stock_active.load())
        return _stock_count() > 0 ? Mode::STOCK : Mode::OFF;  /* 未取到数据先不亮 */
    if (s_unread.load() > 0) return Mode::EMAIL;
    if (s_screensaver.load()) return Mode::IDLE;
    return Mode::OFF;
}

/* ════════════════════════ 各模式渲染 ════════════════════════════════ */

/* Tab5 app_stocks._renderTickerFrame 的移植:
 * 每只一条 "代码 现价 ±涨跌幅%", 整条单色 (LED 用纯三原色, LCD 的祖母绿
 * 带蓝分量在灯上发蓝), 滚完黑屏 1s 切下一只; 文字窄于屏宽则居中静止. */
static void _render_stock()
{
    /* 每帧只从共享数据里拿标量 + code 拷进栈缓冲 — 之前每帧拷整个
     * StockItem (两个 std::string → heap 分配), 帧内耗时波动是闪烁
     * 嫌疑源之一; EMAIL 每帧零构造零分配, 观感稳定, 对齐它. */
    char code[16] = "?";
    float price = 0, chg = 0;
    size_t n;
    {
        std::lock_guard<std::mutex> lk(s_stocks_mu);
        n = s_stocks.size();
        if (n == 0) return;
        const auto& s = s_stocks[s_stock_idx % n];
        strlcpy(code, s.code.c_str(), sizeof(code));
        price = s.price;
        chg = s.chg;
    }

    uint8_t r, g, b;
    if (chg > 0.01f)       { r = 255; g = 0;   b = 0;   }  /* 涨 → 纯红 (A股惯例) */
    else if (chg < -0.01f) { r = 0;   g = 255; b = 0;   }  /* 跌 → 纯绿 */
    else                   { r = 120; g = 120; b = 120; }  /* 平 → 灰 */

    /* ticker 文本只在段首构造一次 (切股票 / 数据刷新时), 帧内零格式化 */
    static char buf[48];
    static int  buf_idx = -1;
    if (buf_idx != s_stock_idx || s_seg_frames <= 1)
    {
        snprintf(buf, sizeof(buf), "%s %.2f %+.2f%%", code, (double)price, (double)chg);
        buf_idx = s_stock_idx;
    }
    int total_w = _text_w(buf);

    /* 位置与段长全部帧驱动: 每 STOCK_FRAMES_PER_PX 帧推进整 1px,
     * 步进严格均匀, 不受帧周期波动影响 (见 s_seg_frames 注释) */
    const int64_t scroll_frames = (int64_t)(total_w + LED_MATRIX_W) * STOCK_FRAMES_PER_PX;

    if (s_seg_frames >= scroll_frames + STOCK_PAUSE_FRAMES)
    {
        s_stock_idx = (int)((s_stock_idx + 1) % n);
        s_seg_frames = 0;
        return;
    }

    _clear_buf();
    if (s_seg_frames < scroll_frames)
    {
        int x_start = (total_w <= LED_MATRIX_W)
            ? (LED_MATRIX_W - total_w) / 2                            /* 放得下: 居中静止 */
            : LED_MATRIX_W - (int)(s_seg_frames / STOCK_FRAMES_PER_PX); /* 右进左滚一遍 */
        _draw_text(buf, x_start, r, g, b);
    }
    /* 滚完后的暂停段: 只清了缓冲, 屏幕熄灭 */
    _refresh();
}

/* 邮件提示 (2026-09-26 重设计): 信封图标 + "MAIL", 蓝色,
 * 居中静止、亮灭各 ~1s 间歇闪烁 — 不再滚动.
 * 图标 8px + 间隔 2px + MAIL 23px = 33px ≤ 40px. */
static void _render_email()
{
    /* 信封 8x7: 边框 + V 形盖 (bit7..bit0 = col0..col7) */
    static const uint8_t ENV_ICON[7] = {
        0xFF, /* 11111111 */
        0xC3, /* 11000011 */
        0xA5, /* 10100101 */
        0x99, /* 10011001 */
        0x81, /* 10000001 */
        0x81, /* 10000001 */
        0xFF, /* 11111111 */
    };
    constexpr int ICON_W = 8;
    constexpr int GAP    = 2;
    const char* MAIL_TXT = "MAIL";

    const int total_w = ICON_W + GAP + _text_w(MAIL_TXT);   /* 33px */
    const int x0 = (LED_MATRIX_W - total_w) / 2;

    /* 亮灭交替: EMAIL 模式无段切换, s_seg_frames 单调递增作相位 */
    const int64_t phase = s_seg_frames % (EMAIL_BLINK_ON_FRAMES + EMAIL_BLINK_OFF_FRAMES);

    _clear_buf();
    if (phase < EMAIL_BLINK_ON_FRAMES)
    {
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < ICON_W; col++)
                if (ENV_ICON[row] & (0x80 >> col))
                    _set_pixel_xy(x0 + col, Y_OFF + row, 0, 0, 255);
        _draw_text(MAIL_TXT, x0 + ICON_W + GAP, 0, 0, 255);
    }
    _refresh();
}

/* M5Dial 特有: 待机信息轮播 (2026-09-26).
 * 8 段循环, 偶数段为内容 (全部居中静止 ~7s)、奇数段为 ~1.5s 黑屏间隔:
 *   段0 "GLM nn%"   5h 窗口剩余百分比 (无数据 "GLM --");
 *   段2 "RT h:mm"   窗口重置倒计时 (小时不补零, 补零超 40px), 本地实时;
 *   段4 "HH:MM"     当前时间;
 *   段6 "MM-DD WD"  日期 + 两位星期缩写 (09-26 MO = 38px,
 *                    三字母星期会超屏宽被迫滚动, 用户要求全部静止).
 * 全部暖白同色; 文本每 ~1s 刷一次缓存, 帧内零堆分配 (防闪烁). */
static void _render_idle()
{
    static char buf[40];
    static int  built_at = -10000;

    auto next_seg = []()
    {
        s_seg_state = (s_seg_state + 1) & 7;
        s_seg_frames = 0;
    };

    /* 奇数段: 黑屏间隔 */
    if (s_seg_state & 1)
    {
        if (s_seg_frames >= IDLE_PAUSE_FRAMES)
        {
            next_seg();
            built_at = -10000;
        }
        else
        {
            _clear_buf();
            _refresh();
        }
        return;
    }

    const int which = s_seg_state / 2;  /* 0=GLM 1=RT 2=TIME 3=DATE, 全部静止 */

    {
        /* 静止段: 文本每 ~1s 刷一次缓存 */
        if (s_seg_frames <= 1 || s_seg_frames - built_at >= 30)
        {
            if (which == 0)
            {
                if (s_glm_valid.load() && s_glm_pct.load() >= 0)
                    snprintf(buf, sizeof(buf), "GLM %d%%", s_glm_pct.load());
                else
                    snprintf(buf, sizeof(buf), "GLM --");
            }
            else if (which == 1)
            {
                long long rest_s = s_glm_reset_ms.load() / 1000 - (long long)time(nullptr);
                if (rest_s < 0) rest_s = 0;
                int mins = (int)(rest_s / 60);
                snprintf(buf, sizeof(buf), "RT %d:%02d", mins / 60, mins % 60);
            }
            else if (which == 2)
            {
                time_t t = time(nullptr);
                struct tm lt = {};
                localtime_r(&t, &lt);
                snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
            }
            else
            {
                /* "09-26SA" = 38px ≤ 40px (无空格, 依赖 '-' 窄步进;
                 * 带空格或三字母星期都会超屏宽被裁 — 用户实测反馈) */
                static const char* WEEKDAY2[7] = { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };
                time_t t = time(nullptr);
                struct tm lt = {};
                localtime_r(&t, &lt);
                snprintf(buf, sizeof(buf), "%02d`%02d%s",
                         lt.tm_mon + 1, lt.tm_mday, WEEKDAY2[lt.tm_wday % 7]);
            }
            built_at = s_seg_frames;
        }

        if (s_seg_frames >= IDLE_HOLD_FRAMES)
        {
            next_seg();
            return;
        }
        _clear_buf();
        _draw_text(buf, (LED_MATRIX_W - _text_w(buf)) / 2, 255, 210, 130);
        _refresh();
    }
}

/* ════════════════════════ 任务循环 ══════════════════════════════════ */

static void _tick()
{
    Mode target = _resolve_mode();

    /* 新数据到达 (条数变化) → ticker 从头开始, 由本任务统一处理避免竞争 */
    if (s_stock_data_changed.exchange(false))
    {
        s_stock_idx = 0;
        s_seg_frames = 0;
    }

    if (target != s_mode)
    {
        s_mode = target;
        s_seg_frames = 0;
        s_seg_state = 0;
        s_stock_idx = 0;
        if (target == Mode::OFF)
        {
            _stand_down();          /* 释放 RMT, PORT A 回到空闲 */
            if (s_standdown_ack)
                xSemaphoreGive(s_standdown_ack);   /* 唤醒等待方 */
        }
    }

    if (s_mode == Mode::OFF) return;
    if (!_strips_init()) return;    /* 拿不到硬件, 下一 tick 重试 */

    s_seg_frames++;                 /* 本帧已渲染, 段内帧计数 +1 */

    switch (s_mode)
    {
        case Mode::STOCK: _render_stock(); break;
        case Mode::EMAIL: _render_email(); break;
        case Mode::IDLE:  _render_idle();  break;
        default: break;
    }
}

static void _notifier_task(void*)
{
    int64_t last_frame_us = 0;
    while (true)
    {
        int64_t now_us = esp_timer_get_time();
        if (last_frame_us != 0 && now_us - last_frame_us < 33 * 1000)
        {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        last_frame_us = now_us;
        _tick();
    }
}

/* ════════════════════════ 公共 API ══════════════════════════════════ */

void init()
{
    s_standdown_ack = xSemaphoreCreateBinary();
    if (xTaskCreate(_notifier_task, "led_matrix", 4096, nullptr, 4, nullptr) != pdPASS)
        ESP_LOGE(TAG, "failed to create notifier task");
    else
        ESP_LOGI(TAG, "led matrix notifier started (%d x %d, dual-drive=%d)",
                 LED_MATRIX_W, LED_MATRIX_H, LED_MATRIX_DUAL_DRIVE);
}

void set_stock_active(bool on)
{
    s_stock_active.store(on);
    if (!on)
    {
        /* STOCK 关闭即释放缓存: 数据只服务于 ticker, 留着会往 launcher 的
         * "app 退出后 free mem" 泄漏检测里混入静态持有, 制造误报.
         * 下次打开 app 本来就会重新 fetch, 缓存并无复用价值. */
        {
            std::lock_guard<std::mutex> lk(s_stocks_mu);
            s_stocks.clear();
            s_stocks.shrink_to_fit();
        }
        /* 等 notifier 真正释放 RMT (最多 200ms): 见 s_standdown_ack 注释.
         * 超时也不阻塞退出流程 — 大不了 launcher 泄漏检测里多一条误报. */
        if (s_standdown_ack)
            xSemaphoreTake(s_standdown_ack, pdMS_TO_TICKS(200));
    }
}

void post_stocks(const std::vector<STOCK_CLIENT::StockItem>& items)
{
    /* code 为空的条目在 LED 上无从显示, 过滤掉 */
    std::vector<STOCK_CLIENT::StockItem> filtered;
    for (const auto& it : items)
        if (!it.code.empty())
            filtered.push_back(it);

    bool changed;
    {
        std::lock_guard<std::mutex> lk(s_stocks_mu);
        changed = (filtered.size() != s_stocks.size());
        s_stocks = std::move(filtered);
    }
    if (changed)
        s_stock_data_changed.store(true);  /* 渲染状态归 notifier 任务改 */
}

void set_screensaver(bool on)
{
    s_screensaver.store(on);
}

void set_unread(int n)
{
    s_unread.store(n);
}

void set_glm(bool valid, int pct_5h_remaining, long long reset_epoch_ms)
{
    /* 只在拿到有效数据时刷新 — 网络抖动一次不该把屏幕上的旧用量抹成 "GLM--" */
    if (!valid) return;
    s_glm_pct.store(pct_5h_remaining);
    s_glm_reset_ms.store(reset_epoch_ms);
    s_glm_valid.store(true);
}

} /* namespace LED_MATRIX */
