/**
 * @file deepseek_client.h
 * @brief One-shot HTTP client for the DeepSeek account balance, read
 * from the LAN cache on the orangepi box
 * (GET {base_url}/api/deepseek/balance, served by hermes-mcp-xiaozhi).
 *
 * Plain HTTP on the local network, no bearer key on-device: the server
 * holds the DeepSeek key and refreshes it. The upstream flag
 * is_available is still carried through when the server reports it, so
 * the UI can show an arrears state instead of a fake network error.
 * Called once per app open, not continuously polled.
 */
#pragma once
#include <string>

namespace DEEPSEEK_CLIENT
{
    struct BalanceInfo
    {
        bool ok = false;
        bool is_available = false;
        std::string currency;
        std::string total_balance;
        std::string granted_balance;
        std::string topped_up_balance;
    };

    /**
     * @brief GET {base_url}/api/deepseek/balance. Returns ok=false on
     * transport/parse failure or when the server itself reports
     * ok=false (no cached data yet).
     */
    BalanceInfo get_balance(const char* base_url);
}
