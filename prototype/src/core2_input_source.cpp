#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>

#include "game_input.h"
#include "ete_keys.h"
#include "core2_bridge.h"
#include "core2_input_source.h"

// ============================================================
// Core2 temporary control source
//
// y=0..59,   x<230  FORWARD
// y=60..119, x<230  BACKWARD
// y=0..119,  x>=230 USE
// y=120..179 left   MAP
// y=120..179 right  WEAPON NEXT
// y>=180             reserved for Core2 A/B/C strip
//
// A = TRANSFORM / BOOST (same input as Nape 01)
// B = FIRE (+ short ENTER pulse)
// C = TURN RIGHT
// ============================================================

// Time the four parts of the input poll without changing their scheduling.
// One summary per ten seconds keeps serial output out of the hot path.
static void recordInputPollTiming(uint32_t m5Us, uint32_t configUs,
                                  uint32_t glassUs, uint32_t touchUs)
{
    struct InputPollStats
    {
        uint32_t sinceMs;
        uint32_t samples;
        uint64_t sums[4];
        uint32_t peaks[4];
    };
    // Volatile keeps the timing work present in the no-log A/B build.
    static volatile InputPollStats* stats = nullptr;
    if (!stats)
    {
        stats = static_cast<InputPollStats*>(
            heap_caps_calloc(1, sizeof(InputPollStats), MALLOC_CAP_SPIRAM));
        if (!stats) return;
    }
    const uint32_t times[4] = {m5Us, configUs, glassUs, touchUs};
    for (int i = 0; i < 4; ++i)
    {
        stats->sums[i] += times[i];
        if (times[i] > stats->peaks[i]) stats->peaks[i] = times[i];
    }
    ++stats->samples;
    const uint32_t now = millis();
    if (!stats->sinceMs) stats->sinceMs = now;
    if (now - stats->sinceMs < 10000) return;
#if CORE2_INPUT_PERF_LOG
    Serial.printf("[CORE2 INPUT PERF] samples=%u m5=%u/%u config=%u/%u glass=%u/%u touch=%u/%u us(avg/max)\n",
                  (unsigned)stats->samples,
                  (unsigned)(stats->sums[0] / stats->samples), (unsigned)stats->peaks[0],
                  (unsigned)(stats->sums[1] / stats->samples), (unsigned)stats->peaks[1],
                  (unsigned)(stats->sums[2] / stats->samples), (unsigned)stats->peaks[2],
                  (unsigned)(stats->sums[3] / stats->samples), (unsigned)stats->peaks[3]);
#endif
    stats->sinceMs = now;
    stats->samples = 0;
    for (int i = 0; i < 4; ++i) { stats->sums[i] = 0; stats->peaks[i] = 0; }
}

extern "C" uint32_t core2_input_source_poll(void)
{
    const uint32_t pollStartUs = micros();
    M5.update();
    const uint32_t m5DoneUs = micros();
    core2_config_service();
    const uint32_t configDoneUs = micros();
    core2_glass2_service();
    const uint32_t glassDoneUs = micros();
    const auto finishPoll = [&](uint32_t mask) -> uint32_t {
        recordInputPollTiming(m5DoneUs - pollStartUs,
                              configDoneUs - m5DoneUs,
                              glassDoneUs - configDoneUs,
                              micros() - glassDoneUs);
        return mask;
    };

    uint32_t mask = 0;

    // Core2 A/B/C are touch zones, so simultaneous A+C is not reliable.
    // Long-hold the battery area at the upper-right instead.
    static uint32_t configHoldSince = 0;
    static bool configHoldLatched = false;
    static bool configHotspotTracking = false;
    static bool demoTouchWasDown = false;
    static bool menuHotspotTracking = false;
    static bool dialogueBHeld = false;
    static bool dialogueCHeld = false;
    static bool dialogueTouchHeld = false;
    const bool touchDownNow = M5.Touch.getCount() > 0;
    bool configHotspotDown = false;
    int touchX = -1;
    int touchY = -1;
    if (touchDownNow)
    {
        auto t = M5.Touch.getDetail(0);
        touchX = t.x;
        touchY = t.y;
        configHotspotDown = t.isPressed() && t.x >= 255 && t.y < 50;
    }

    // Inside CONFIG use the visible buttons exclusively, including the header.
    if (core2_config_is_active()) {
        configHotspotTracking=false;
        configHoldLatched=false;
        menuHotspotTracking=false;
        core2_glass2_local_buttons(0);
        demoTouchWasDown=touchDownNow;
        core2_config_contact(touchDownNow && M5.Touch.getDetail(0).isPressed(),touchX,touchY);
        return finishPoll(0);
    }
    if (configHotspotDown)
    {
        if (!configHotspotTracking)
        {
            configHotspotTracking = true;
            configHoldSince = millis();
            configHoldLatched = false;
        }
        if (!configHoldLatched && millis() - configHoldSince >= 1000)
        {
            configHoldLatched = true;
            core2_config_toggle();
        }
    }
    else
    {
        if (configHotspotTracking && !configHoldLatched)
            core2_reticle_toggle();
        configHotspotTracking = false;
        configHoldSince = 0;
        configHoldLatched = false;
    }

    if (core2_config_is_active()) return finishPoll(0);

    // Reserve the battery icon hotspot exclusively for opening config.
    if (configHotspotDown)
    {
        core2_glass2_local_buttons(0);
        demoTouchWasDown = touchDownNow;
        return finishPoll(0);
    }

    if (!M5.BtnB.isPressed() && !(Ete::abcHeld & 2)) dialogueBHeld = false;
    if (!M5.BtnC.isPressed() && !(Ete::abcHeld & 4)) dialogueCHeld = false;

    if (core2_glass2_dialogue_active())
    {
        // Core2 A/B/C are also touch contacts. Never turn a C touch into M1.
        const bool cActive = (Ete::abcHeld & 4) || M5.BtnC.isPressed() || M5.BtnC.wasPressed();
        const bool stripActive = cActive || M5.BtnA.isPressed() || M5.BtnA.wasPressed() ||
            M5.BtnB.isPressed() || M5.BtnB.wasPressed();
        const bool nextTap = !stripActive && touchDownNow && !demoTouchWasDown &&
            touchX >= 110 && touchX < 200 && touchY >= 202 && touchY < 231;
        uint8_t localButtons = 0;
        if (!cActive && ((!dialogueBHeld && (M5.BtnB.wasPressed() || (Ete::abcPressed & 2))) || nextTap)) localButtons |= 0x01;
        if (!dialogueCHeld && (M5.BtnC.wasPressed() || (Ete::abcPressed & 4))) localButtons |= 0x02;
        core2_glass2_local_buttons(localButtons);
        dialogueBHeld = M5.BtnB.isPressed();
        dialogueCHeld = M5.BtnC.isPressed();
        dialogueTouchHeld = touchDownNow;
        demoTouchWasDown = touchDownNow;
        menuHotspotTracking = false;
        // Dialogue owns this press; do not also fire, steer or select a menu.
        return finishPoll(0);
    }
    core2_glass2_local_buttons(0);
    if (dialogueTouchHeld)
    {
        demoTouchWasDown = touchDownNow;
        if (touchDownNow) return finishPoll(0);
        dialogueTouchHeld = false;
    }

    if (core2_glass2_demo_playing())
    {
        const bool pageTap = touchDownNow && touchY >= 0 && touchY < 200;
        const bool menuHotspotDown = touchDownNow &&
            touchX >= 0 && touchX <= 64 && touchY >= 0 && touchY <= 49;

        // The upper-left corner has two deliberate gestures in MECHA:
        // a short tap changes the GLASS2 page, while a 1.5 s hold opens the
        // menu-return confirmation. Delay only this corner until release so
        // beginning a long hold cannot also change the GLASS2 page.
        if (menuHotspotDown && !demoTouchWasDown)
            menuHotspotTracking = true;
        if (!touchDownNow && menuHotspotTracking)
        {
            core2_glass2_toggle_demo_page();
            menuHotspotTracking = false;
        }
        else if (pageTap && !demoTouchWasDown && !menuHotspotDown)
            core2_glass2_toggle_demo_page();
        demoTouchWasDown = touchDownNow;
        if (pageTap) return finishPoll(0);
    }
    else
    {
        demoTouchWasDown = touchDownNow;
        menuHotspotTracking = false;
    }

    static uint32_t enterPulseUntil = 0;
#if defined(NAPETUNE_BOARD_CORES3_LITE)
    const bool down[] = {M5.BtnA.isPressed(), M5.BtnB.isPressed(), M5.BtnC.isPressed()};
    const bool edge[] = {M5.BtnA.wasPressed(), M5.BtnB.wasPressed(), M5.BtnC.wasPressed()};
    int wheel = 0;
    for (unsigned i=0; i<3; ++i) {
        if ((i==1 && dialogueBHeld) || (i==2 && dialogueCHeld)) continue;
        const bool pressed = edge[i] || (Ete::abcPressed & (1u<<i));
        if (!pressed && !down[i] && !(Ete::abcHeld & (1u<<i))) continue;
        const auto action = Ete::Action(Ete::mapping[i]);
        Ete::apply(action, pressed, mask, wheel);
        if (pressed && action == Ete::Fire) enterPulseUntil = millis()+90;
    }
    if (wheel) game_input_add_nape_wheel(wheel);
#else
    if (M5.BtnA.isPressed()) mask |= GAME_INPUT_RUN;
    if (M5.BtnC.isPressed() && !dialogueCHeld) mask |= GAME_INPUT_TURN_RIGHT;
    if (M5.BtnB.isPressed() && !dialogueBHeld) mask |= GAME_INPUT_FIRE;
    if (M5.BtnB.wasPressed() && !dialogueBHeld) enterPulseUntil = millis()+90;
#endif

    if ((int32_t)(enterPulseUntil - millis()) > 0)
    {
        mask |= GAME_INPUT_ENTER;
    }

    if (M5.Touch.getCount() > 0)
    {
        auto t = M5.Touch.getDetail(0);

        if (t.isPressed())
        {
            if (t.y < 120)
            {
                if (t.x >= 230)
                {
                    mask |= GAME_INPUT_USE;
                }
                else if (t.y < 60)
                {
                    mask |= GAME_INPUT_FORWARD;
                }
                else
                {
                    mask |= GAME_INPUT_BACKWARD;
                }
            }
            else if (t.y < 180)
            {
                if (t.x < 160)
                {
                    mask |= GAME_INPUT_MAP;
                }
                else
                {
                    mask |= GAME_INPUT_WEAPON_NEXT;
                }
            }

            // y >= 180 is reserved for A/B/C.
        }
    }

    return finishPoll(mask);
}
