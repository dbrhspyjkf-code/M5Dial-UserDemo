/**
 * @file deepseek_config.example.h
 * @brief Copy this file to deepseek_config.h (gitignored) and fill in
 * real values. deepseek_config.h is never committed.
 *
 * The quota pages read the LAN cache on the hermes-mcp-xiaozhi host
 * (QUOTA_API_BASE_URL: /glm/quota and /api/deepseek/balance). GLM falls
 * back to a direct open.bigmodel.cn call, which still needs GLM_API_KEY.
 * DEEPSEEK_API_KEY is kept for reference only - the firmware no longer
 * calls api.deepseek.com.
 */
#pragma once

#define QUOTA_API_BASE_URL      "http://YOUR_HOST:8766"

#define GLM_API_KEY             "YOUR_GLM_API_KEY"
#define DEEPSEEK_API_KEY        "YOUR_DEEPSEEK_API_KEY"
