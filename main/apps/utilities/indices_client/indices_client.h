/**
 * @file indices_client.h
 * @brief One-shot HTTP client for the hermes-mcp-xiaozhi stock indices
 * endpoint (M5Dial screensaver page 2). Same one-shot reasoning as
 * AGENDA_CLIENT - polled by the data worker, small response, no auth.
 */
#pragma once
#include <string>
#include <vector>

namespace INDICES_CLIENT
{
    struct IndexItem
    {
        std::string name;    /* "上证指数" */
        std::string price;   /* "3800.86" */
        float pct = 0.0f;    /* signed percentage, e.g. -0.25 */
        std::string group;   /* "cn" = A股页, "global" = 海外页; 空 = 旧
                                服务端无分组, 按cn处理 */
    };

    struct IndicesInfo
    {
        bool ok = false;
        std::vector<IndexItem> items;
    };

    /**
     * @brief GET {base_url}/api/stocks/indices. Returns ok=false on any
     *        failure; caller keeps the previous value on failure.
     */
    IndicesInfo get_indices(const char* base_url);
}
