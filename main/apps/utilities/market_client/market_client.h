/**
 * @file market_client.h
 * @brief One-shot HTTP client for the hermes-mcp-xiaozhi market
 * overview endpoint (M5Dial screensaver page 4: BTC / gold / USD-CNY /
 * Brent). Same one-shot pattern as AGENDA_CLIENT.
 */
#pragma once
#include <string>
#include <vector>

namespace MARKET_CLIENT
{
    struct MarketItem
    {
        std::string name;    /* "比特币" */
        std::string value;   /* "83379.5" (显示就绪字符串) */
        float chg = 0.0f;    /* signed percentage */
    };

    struct MarketInfo
    {
        bool ok = false;
        std::vector<MarketItem> items;
    };

    /**
     * @brief GET {base_url}/api/market/overview. Returns ok=false on any
     *        failure; caller keeps the previous value on failure.
     */
    MarketInfo get_market(const char* base_url);
}
