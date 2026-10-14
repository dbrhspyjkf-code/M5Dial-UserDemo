/**
 * @file app_timer.cpp
 */
#include "app_timer.h"
#include "../common_define.h"


using namespace MOONCAKE::USER_APP;
using namespace MOONCAKE::USER_APP::TIMER;


void AppTimer::onSetup()
{
    setAppName("AppTimer");
    setAllowBgRunning(false);

    TIMER::Data_t default_data;
    _data = default_data;

    _data.hal = (HAL::HAL*)getUserData();
}


void AppTimer::onCreate()
{
    _log("onCreate");
    _render();
}


std::string AppTimer::_pill_label()
{
    switch (_data.state)
    {
        case State::EDIT:    return "START";
        case State::RUNNING: return "PAUSE";
        case State::PAUSED:  return "RESUME";
        case State::DONE:    return "RESET";
    }
    return "START";
}


void AppTimer::_handle_encoder()
{
    if (_data.state != State::EDIT && _data.state != State::PAUSED)
        return;

    if (!_data.hal->encoder.wasMoved(true))
        return;

    int step = (_data.hal->encoder.getDirection() < 1) ? 1 : -1;

    if (_data.selected_field == Field::MINUTES)
    {
        _data.set_minutes += step;
        if (_data.set_minutes < 0)  _data.set_minutes = 99;
        if (_data.set_minutes > 99) _data.set_minutes = 0;
    }
    else
    {
        _data.set_seconds += step;
        if (_data.set_seconds < 0)  _data.set_seconds = 59;
        if (_data.set_seconds > 59) _data.set_seconds = 0;
    }

    _render();
}


void AppTimer::_handle_touch()
{
    if (!_data.hal->tp.isTouched())
        return;

    _data.hal->tp.update();
    int x = _data.hal->tp.getTouchPointBuffer().x;
    int y = _data.hal->tp.getTouchPointBuffer().y;

    /* 触摸分区 (与 GUI_Timer::renderPage 布局对应): 数字区 y88-140
       (居中 104, Font0 x4), 药丸区 y158-190 (见下方) */
    if ((_data.state == State::EDIT || _data.state == State::PAUSED) &&
        y >= 88 && y <= 140)
    {
        _data.selected_field = (x < 120) ? Field::MINUTES : Field::SECONDS;
        _render();
    }

    /* Pill button tap (药丸 y=174 高 30 → 触摸区 y158-190, 与上方
       信息行 138-154 分离, 避免碰到 "共 X 分钟" 就启动) */
    if (x >= 40 && x <= 200 && y >= 158 && y <= 190)
    {
        switch (_data.state)
        {
            case State::EDIT:
                _data.remaining_seconds = _data.set_minutes * 60 + _data.set_seconds;
                if (_data.remaining_seconds > 0)
                {
                    _data.state = State::RUNNING;
                    _data.duration_seconds = _data.remaining_seconds;
                    _data.half_notified = false;
                    _data.last_tick_ms = millis();
                    _data.hal->buzz.tone(2600, 60);   /* 启动音 */
                }
                break;

            case State::RUNNING:
                _data.state = State::PAUSED;
                _data.set_minutes = _data.remaining_seconds / 60;
                _data.set_seconds = _data.remaining_seconds % 60;
                _data.hal->buzz.tone(1800, 50);       /* 暂停音 */
                break;

            case State::PAUSED:
                _data.remaining_seconds = _data.set_minutes * 60 + _data.set_seconds;
                _data.state = State::RUNNING;
                _data.last_tick_ms = millis();
                _data.hal->buzz.tone(2600, 50);       /* 继续音 */
                break;

            case State::DONE:
                _data.state = State::EDIT;
                _data.blink_on = true;
                _data.hal->buzz.noTone();
                _data.hal->buzz.tone(2200, 80);       /* 重置音 */
                break;
        }
        _render();
    }

    /* Debounce: wait for release so one tap isn't read as many */
    while (_data.hal->tp.isTouched())
    {
        _data.hal->tp.update();
        delay(5);
    }
}


void AppTimer::_handle_tick()
{
    if (_data.state == State::RUNNING)
    {
        if (millis() - _data.last_tick_ms >= 1000)
        {
            _data.last_tick_ms += 1000;
            _data.remaining_seconds -= 1;

            /* 半程提醒 (借鉴参考项目): 两音上行 */
            if (!_data.half_notified &&
                _data.remaining_seconds > 0 &&
                _data.remaining_seconds <= _data.duration_seconds / 2)
            {
                _data.half_notified = true;
                _data.hal->buzz.tone(1800, 70);
                delay(80);
                _data.hal->buzz.tone(2200, 100);
            }

            if (_data.remaining_seconds <= 0)
            {
                _data.remaining_seconds = 0;
                _data.state = State::DONE;
                _data.blink_on = true;
                _data.last_blink_ms = millis();
                /* Start 5-beep sequence: 150ms tone, 150ms gap = 300ms cycle */
                _data.beep_count = 0;
                _data.last_beep_ms = millis() - 300;  /* fire immediately */
                _data.beep_on = false;
            }

            _render();
        }
        else if (millis() - _data.last_lead_blink_ms >= 650)
        {
            /* 前沿段闪烁重绘 (650ms 相位) */
            _data.last_lead_blink_ms = millis();
            _render();
        }
    }
    else if (_data.state == State::DONE)
    {
        /* 5-beep sequence: each beep auto-stops after 150ms via tone() */
        if (_data.beep_count < 5)
        {
            if (millis() - _data.last_beep_ms >= 300)
            {
                _data.last_beep_ms = millis();
                _data.beep_count++;
                _data.hal->buzz.tone(4000, 150);
            }
        }

        /* Blink digits */
        if (millis() - _data.last_blink_ms >= 500)
        {
            _data.last_blink_ms = millis();
            _data.blink_on = !_data.blink_on;
            _render();
        }
    }
}


void AppTimer::_render()
{
    int display_minutes;
    int display_seconds;
    float ratio;

    if (_data.state == State::RUNNING || _data.state == State::DONE)
    {
        display_minutes = _data.remaining_seconds / 60;
        display_seconds = _data.remaining_seconds % 60;
        ratio = _data.duration_seconds > 0
                    ? (float)_data.remaining_seconds / (float)_data.duration_seconds
                    : 0.0f;
    }
    else
    {
        display_minutes = _data.set_minutes;
        display_seconds = _data.set_seconds;
        ratio = 1.0f; /* 就绪/暂停时整环预览 */
    }

    int selected_field = -1;
    if (_data.state == State::EDIT || _data.state == State::PAUSED)
    {
        selected_field = (_data.selected_field == Field::MINUTES) ? 0 : 1;
    }

    bool show_digits = (_data.state != State::DONE) || _data.blink_on;
    int state_id = static_cast<int>(_data.state);
    int total_minutes = (_data.state == State::RUNNING || _data.state == State::DONE)
                            ? _data.duration_seconds / 60
                            : _data.set_minutes;

    _gui.renderPage(display_minutes, display_seconds, selected_field, _pill_label(),
                    show_digits, ratio, _data.state == State::RUNNING, state_id,
                    total_minutes);
}


void AppTimer::onRunning()
{
    _handle_encoder();
    _handle_touch();
    _handle_tick();

    /* If button pressed: quit, unconditionally (same convention as every other app) */
    if (!_data.hal->encoder.btn.read())
    {
        while (!_data.hal->encoder.btn.read())
            delay(5);

        destroyApp();
    }
}


void AppTimer::onDestroy()
{
    _log("onDestroy");

    /* Shared canvas: leave text size back at the default so the launcher's
       tag rendering (which never sets its own textSize) isn't left using
       whatever size this app last drew with. */
    _data.hal->canvas->setTextSize(1);
}
