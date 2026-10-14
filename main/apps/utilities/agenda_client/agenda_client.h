/**
 * @file agenda_client.h
 * @brief One-shot HTTP client for the hermes-mcp-xiaozhi /agenda
 * endpoint (next Apple calendar event / reminder, display-ready text).
 * Same non-persistent-connection reasoning as WEATHER_CLIENT - low call
 * frequency (screensaver poll), no auth needed, small response.
 */
#pragma once
#include <string>

namespace AGENDA_CLIENT
{
    struct AgendaInfo
    {
        bool ok = false;    /* server reached and JSON parsed */
        std::string text;   /* "行程 21:30 xxx" / "提醒 20:00 xxx" /
                               "明天 09:00 xxx"; empty = nothing today */
    };

    /**
     * @brief GET {base_url}/agenda. Returns ok=false on any failure;
     *        caller keeps the previous value on failure (same
     *        convention as WEATHER_CLIENT / GLM_CLIENT).
     */
    AgendaInfo get_agenda(const char* base_url);
}
