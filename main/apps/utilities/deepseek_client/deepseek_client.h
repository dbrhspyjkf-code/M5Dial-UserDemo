/**
 * @file deepseek_client.h
 * @brief One-shot HTTPS client for the DeepSeek account balance, hit
 * directly at api.deepseek.com (the upstream flag is_available is kept
 * so the UI can show an arrears state instead of a fake network error).
 * No persistent connection - called once per app open, not continuously
 * polled, same reasoning as STOCK_CLIENT/GLM_CLIENT.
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
     * @brief GET https://api.deepseek.com/user/balance with a bearer
     * key. Returns ok=false on transport/parse failure only; an
     * unavailable account still carries its balance numbers.
     */
    BalanceInfo get_balance(const char* api_key);
}
