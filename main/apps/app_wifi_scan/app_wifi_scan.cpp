/**
 * @file app_wifi_scan.cpp
 */
#include "app_wifi_scan.h"
#include "../common_define.h"
#include <cstdlib>


using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::WIFI_SCAN;

namespace
{
    /* Horizontal travel (px) that counts as a page-flip swipe,
       same threshold as AppSonos. */
    constexpr int SWIPE_DISTANCE = 50;
}


void WiFi_Scan::onSetup()
{
    setAppName("WiFi_Scan");
    setAllowBgRunning(false);

    WIFI_SCAN::Data_t default_data;
    _data = default_data;

    _data.hal = (HAL::HAL*)getUserData();
}


void WiFi_Scan::_fetch_glm()
{
    _data.glm = GLM_CLIENT::get_quota(GLM_API_KEY);
    _data.glm_state = _data.glm.ok ? State::OK : State::FAILED;
}


void WiFi_Scan::_fetch_deepseek()
{
    _data.balance = DEEPSEEK_CLIENT::get_balance(DEEPSEEK_API_KEY);
    _data.ds_state = _data.balance.ok ? State::OK : State::FAILED;
}


void WiFi_Scan::onCreate()
{
    _log("onCreate");

    _render();

    /* Two one-shot HTTPS calls, sequential like every other client here */
    _fetch_glm();
    _fetch_deepseek();
    _render();
}


void WiFi_Scan::_refetch_current_page()
{
    if (_data.page == Page::GLM)
    {
        _data.glm_state = State::PENDING;
        _render();
        _fetch_glm();
    }
    else
    {
        _data.ds_state = State::PENDING;
        _render();
        _fetch_deepseek();
    }
    _render();
}


void WiFi_Scan::_handle_touch()
{
    if (!_data.hal->tp.isTouched())
        return;

    /* Track the whole gesture: swipe = page flip, stationary tap on a
       failed page = refetch that page only. */
    _data.hal->tp.update();
    int start_x = _data.hal->tp.getTouchPointBuffer().x;
    int start_y = _data.hal->tp.getTouchPointBuffer().y;
    int end_x = start_x;
    int end_y = start_y;

    while (_data.hal->tp.isTouched())
    {
        _data.hal->tp.update();
        end_x = _data.hal->tp.getTouchPointBuffer().x;
        end_y = _data.hal->tp.getTouchPointBuffer().y;
        delay(5);
    }

    const int delta_x = end_x - start_x;
    const int delta_y = end_y - start_y;
    const bool horizontal_swipe = std::abs(delta_x) >= SWIPE_DISTANCE &&
                                  std::abs(delta_x) > std::abs(delta_y);
    if (horizontal_swipe)
    {
        const int step = delta_x < 0 ? 1 : -1;
        const int next = ((int)_data.page + step + 2) % 2;
        _data.page = (Page)next;
        _render();
        return;
    }

    /* Tap: retry when the page being shown has no data */
    const State current = _data.page == Page::GLM ? _data.glm_state : _data.ds_state;
    if (current == State::FAILED)
        _refetch_current_page();
}


void WiFi_Scan::_handle_encoder()
{
    if (!_data.hal->encoder.wasMoved(true))
        return;

    /* Any detent flips between the two pages; respect the direction
       so both turns feel consistent (same convention as AppSonos). */
    const int step = _data.hal->encoder.getDirection() < 1 ? 1 : -1;
    const int next = ((int)_data.page + step + 2) % 2;
    _data.page = (Page)next;
    _render();
}


void WiFi_Scan::_render()
{
    if (_data.page == Page::GLM)
    {
        if (_data.glm_state == State::PENDING)
            _gui.renderStatus("加载中", "LOADING...");
        else if (_data.glm_state == State::FAILED)
            _gui.renderStatus("获取失败", "TAP TO RETRY");
        else
            _gui.renderGlmPage(_data.glm);
    }
    else
    {
        if (_data.ds_state == State::PENDING)
            _gui.renderStatus("加载中", "LOADING...");
        else if (_data.ds_state == State::FAILED)
            _gui.renderStatus("获取失败", "TAP TO RETRY");
        else
            _gui.renderDeepSeekPage(_data.balance);
    }
}


void WiFi_Scan::onRunning()
{
    _handle_touch();
    _handle_encoder();

    /* If button pressed: quit, unconditionally (same convention as every other app) */
    if (!_data.hal->encoder.btn.read())
    {
        while (!_data.hal->encoder.btn.read())
            delay(5);

        destroyApp();
    }
}


void WiFi_Scan::onDestroy()
{
    _log("onDestroy");

    /* Shared canvas: leave text size back at the default so the launcher's
       tag rendering isn't left using whatever size this app last drew with. */
    _data.hal->canvas->setTextSize(1);
}
