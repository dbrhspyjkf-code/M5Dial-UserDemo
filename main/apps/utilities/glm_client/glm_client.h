/**
 * @file glm_client.h
 * @brief One-shot HTTPS client for the Zhipu GLM Coding Plan quota,
 * hit directly at open.bigmodel.cn (same endpoint the desktop
 * codex-usage widget uses). No persistent connection — called once per
 * app open, same reasoning as DEEPSEEK_CLIENT.
 */
#pragma once
#include <string>

namespace GLM_CLIENT
{
    struct WindowInfo
    {
        bool present = false;

        int used_pct = 0;       /* percentage field, as used-percent */
        int remaining_pct = 100;

        int used = 0;           /* currentValue, credits */
        int total = 0;          /* usage, credits */
        int remaining = 0;      /* remaining, credits */

        long long reset_epoch_ms = 0;
    };

    struct QuotaInfo
    {
        bool ok = false;
        std::string level;      /* e.g. "pro" */
        WindowInfo win5h;       /* CREDIT_LIMIT resetting within 24h */
        WindowInfo weekly;      /* the other CREDIT_LIMIT window */
    };

    /**
     * @brief GET https://open.bigmodel.cn/api/monitor/usage/quota/limit
     * with a bearer key. Returns ok=false on any failure.
     */
    QuotaInfo get_quota(const char* api_key);
}
