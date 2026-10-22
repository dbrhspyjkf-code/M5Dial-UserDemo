/**
 * @file glm_client.h
 * @brief One-shot client for the Zhipu GLM Coding Plan quota.
 *
 * Primary source: the LAN cache on the orangepi box
 * (GET {base_url}/glm/quota, served by hermes-mcp-xiaozhi, refreshed
 * from bigmodel every 5 minutes) - milliseconds instead of the 3-8s TLS
 * handshake the dial used to pay.
 *
 * Fallback: a direct call to
 * https://open.bigmodel.cn/api/monitor/usage/quota/limit. The cache only
 * carries the 5h window, so the direct path is also what supplies
 * credits and the weekly window.
 *
 * No persistent connection — called once per app open, same reasoning as
 * DEEPSEEK_CLIENT.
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
     * @brief Try GET {base_url}/glm/quota first; when that is
     * unreachable or has no cached data, fall back to a bearer-key call
     * against bigmodel. Returns ok=false when both paths fail.
     *
     * @param base_url LAN service root, e.g. "http://192.168.1.200:8766".
     *                 nullptr/empty skips the cache entirely.
     * @param api_key  GLM key, only used on the direct fallback.
     */
    QuotaInfo get_quota(const char* base_url, const char* api_key);
}
