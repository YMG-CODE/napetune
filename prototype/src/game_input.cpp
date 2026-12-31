#include <Arduino.h>
#include "ete_keys.h"
#include "core2_bridge.h"

bool Ete::gaming = false;
bool Ete::sendToPc = false;
Ete::PcState Ete::pcState = Ete::PcState::Offline;
uint8_t Ete::abcHeld, Ete::abcPressed;
static constexpr uint32_t pitchUp = 1u<<21, pitchDown = 1u<<22;
void Ete::apply(Action action, bool edge, uint32_t& buttons, int& wheel)
{
    switch (action) {
        case Fire: buttons |= GAME_INPUT_FIRE; break;
        case Roll: buttons |= GAME_INPUT_USE; break;
        case Flare: buttons |= GAME_INPUT_FLARE; break;
        case Boost: buttons |= GAME_INPUT_RUN; break;
        case Faster: buttons |= GAME_INPUT_FORWARD; break;
        case Slower: buttons |= GAME_INPUT_BACKWARD; break;
        case Left: buttons |= GAME_INPUT_TURN_LEFT; break;
        case Right: buttons |= GAME_INPUT_TURN_RIGHT; break;
        case Up: buttons |= pitchUp; break;
        case Down: buttons |= pitchDown; break;
        case Next: if (edge) ++wheel; break;
        case Prev: if (edge) --wheel; break;
        case Guide: buttons |= GAME_INPUT_VIEW_TOGGLE; break;
        case Hud: buttons |= GAME_INPUT_PAUSE; break;
        case Page: if (edge) core2_glass2_toggle_demo_page(); break;
        case Menu: buttons |= ExitMask; break;
        case Center: buttons |= CenterMask; break;
        case Reticle: if (edge) core2_reticle_toggle(); break;
        case Config: if (edge) core2_config_toggle(); break;
        default: break;
    }
}


#include "game_input.h"
#include "core2_input_source.h"

// ============================================================
// GAME INPUT v0.6.8
// TIME-WINDOW VELOCITY
//
// Digital:
//   Stable Nape button state is edge-detected exactly once at poll time.
//   v0.7.4 removes the extra pressed/released edge latch that could
//   duplicate DOWN/UP events.
//
// Trackball:
//   Every HID packet contributes dx/dy only to the CURRENT time window.
//   At game_input_poll(), the window is consumed and reset.
//
//   output ~= (sum of dx/dy in window) * TARGET_MS / elapsed_ms
//
// Therefore:
//   - no reservoir/backlog
//   - no synthetic inertia
//   - no stale "last velocity"
//   - report bursts are normalized by actual elapsed time
// ============================================================

static portMUX_TYPE s_inputMux =
    portMUX_INITIALIZER_UNLOCKED;

// ---------- digital ----------
static volatile uint32_t s_napeButtons  = 0;
static uint32_t s_previousCombinedButtons = 0;

// ---------- motion window ----------
static volatile int32_t s_windowSumX = 0;
static volatile int32_t s_windowSumY = 0;
static volatile uint32_t s_windowPackets = 0;

static volatile uint32_t s_firstMotionUs = 0;
static volatile uint32_t s_lastMotionUs  = 0;

// ---------- wheel ----------
static volatile int32_t s_napeWheel = 0;
static uint32_t s_pulses[8] = {};
static uint8_t s_pulseRead = 0, s_pulseWrite = 0, s_pulseCount = 0;
static bool s_pulseRelease = false;

// These settings used to live in PrBoom's gamepad bridge. Keep them in the
// shared input layer so the MECHA controls survive removal of Freedoom.
static int s_tuning[9] = {100, 65, 110, 64, 16, 32, 75, 100, 100};

extern "C" int game_input_get_tuning(uint8_t index)
{
    return index < 9 ? s_tuning[index] : 0;
}

extern "C" void game_input_set_tuning(uint8_t index, int value)
{
    if (index >= 9) return;
    const int minimum = index <= 2 ? 10 : (index <= 5 ? 4 :
                        (index == 8 ? 40 : 20));
    const int maximum = index <= 2 || index == 6 || index == 7 ? 200 :
                        (index == 8 ? 180 : 120);
    if (value < minimum) value = minimum;
    if (value > maximum) value = maximum;
    s_tuning[index] = value;
}

extern "C" void game_input_adjust_tuning(uint8_t index, int delta)
{
    game_input_set_tuning(index, game_input_get_tuning(index) + delta);
}


// ============================================================
// TUNING
// ============================================================

// Normalize movement to roughly one Doom tic (~28.6ms).
static constexpr uint32_t NAPE_TARGET_WINDOW_US = 28571;

// If the only report in a window is extremely recent, don't divide
// by a tiny duration and explode the result.
static constexpr uint32_t NAPE_MIN_WINDOW_US = 8000;

// Anything older than this is considered a new gesture.
// This also guarantees "ball stopped = output zero".
static constexpr uint32_t NAPE_GESTURE_GAP_US = 70000;

// Emergency cap BEFORE the PrBoom response curve.
// This is deliberately much lower than earlier rawX=1202 bursts.
static constexpr int32_t NAPE_NORMALIZED_CLAMP_X = 120;
static constexpr int32_t NAPE_NORMALIZED_CLAMP_Y = 80;


static int32_t clamp32(
    int32_t v,
    int32_t lo,
    int32_t hi
)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}


static int16_t clamp16(int32_t v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}


static int8_t clamp8(int32_t v)
{
    if (v > 127) return 127;
    if (v < -128) return -128;
    return (int8_t)v;
}


// ============================================================
// POLL
// ============================================================

#if defined(NAPETUNE_BOARD_CORES3_LITE)
namespace {
uint8_t keyboardCrc(const uint8_t* frame, int length = 9)
{
    uint8_t crc = 0;
    for (int i = 0; i < length; ++i) {
        crc ^= frame[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc << 1) ^ ((crc & 128) ? 7 : 0);
    }
    return crc;
}

struct KeyboardInput {
    uint32_t buttons = 0;
    int x = 0, y = 0, wheel = 0;
};

KeyboardInput pollKeyboard()
{
    static bool started, linked;
    static uint32_t lastRequest, lastFrame, held;
    static uint8_t frame[13], used, seq, wheel;
    static uint32_t keys, previous, blocked;
    uint32_t observed = 0;
    Ete::abcHeld = Ete::abcPressed = 0;
    static uint16_t x, y;
    KeyboardInput result;
    const uint32_t now = millis();
    if (!started) {
        Serial1.begin(115200, SERIAL_8N1, 18, 17);
        started = true;
        lastRequest = now - 150;
    }
    static bool lastMute;
    const bool mute = core2_config_is_active() || (Ete::gaming && !Ete::sendToPc);
    if ((now - lastRequest >= 150 || mute != lastMute) && Serial1.availableForWrite() >= 10) {
        uint8_t request[] = {0xa5,0x40,2,'N','A','P','E','0','1',0};
        if (mute) request[2] |= 0x80;
        lastMute = mute;
        request[9] = keyboardCrc(request);
        Serial1.write(request, sizeof(request));
        lastRequest = now;
    }
    if (linked && now - lastFrame > 150) {
        linked = false;
        Ete::pcState = Ete::PcState::Offline;
        held = keys = previous = blocked = 0;
        used = 0;
        while (Serial1.available() > 0) Serial1.read();
        Serial.println("[ETE UART] disconnected");
    }
    for (int budget = 128; budget > 0 && Serial1.available(); --budget) {
        int byte = Serial1.read();
        if (byte < 0 || (used == 0 && byte != 0xa5)) continue;
        frame[used++] = byte;
        const bool extended = used >= 2 && (frame[1] == 0x42 || frame[1] == 0x44);
        const int size = extended ? 13 : 10;
        if (used < size) continue;
        if ((!extended && frame[1] != 0x41) || keyboardCrc(frame,size-1) != frame[size-1]) {
            int skip = 1;
            while (skip < used && frame[skip] != 0xa5) ++skip;
            used -= skip;
            memmove(frame,frame+skip,used);
            continue;
        }
        used = 0;
        Ete::pcState = frame[1] == 0x44 ? Ete::PcState::Muted :
                       extended ? Ete::PcState::Sending : Ete::PcState::Legacy;
        const uint16_t nextX = frame[4] | (frame[5] << 8);
        const uint16_t nextY = frame[6] | (frame[7] << 8);
        // Cumulative deltas tolerate missing reports and wrap at 16/8 bits.
        if (linked && uint8_t(frame[2] - seq) <= 16) {
            result.x += int16_t(nextX - x);
            result.y += int16_t(nextY - y);
            result.wheel += int8_t(frame[8] - wheel);
        }
        if (!linked) Serial.println("[ETE UART] connected");
        linked = true;
        lastFrame = now;
        seq = frame[2];
        x = nextX;
        y = nextY;
        wheel = frame[8];
        keys = 0;
        held = 0;
        if (extended) {
            keys = frame[3] | (uint32_t(frame[9]) << 8) | (uint32_t(frame[10]) << 16)
                   | (uint32_t(frame[11]) << 24);
            observed |= keys;
            continue;
        }
        static const uint32_t actions[] = {
            GAME_INPUT_FIRE, GAME_INPUT_USE, GAME_INPUT_FLARE, GAME_INPUT_RUN,
            GAME_INPUT_FORWARD, GAME_INPUT_BACKWARD, GAME_INPUT_TURN_LEFT, GAME_INPUT_TURN_RIGHT
        };
        for (int i = 0; i < 8; ++i)
            if (frame[3] & (1u << i)) held |= actions[i];
        result.buttons |= held;

    }
    result.buttons |= held;
    observed |= keys;
    const uint32_t edges = observed & ~previous;
    previous = observed;
    blocked &= observed;
    if (core2_config_is_active()) {
        blocked = observed;
        Ete::configKeys(observed, edges, result.wheel);
        if (!edges && !result.wheel) core2_config_ball(result.y);
        return {};
    }
    const bool dialogue = core2_glass2_dialogue_active();
    for (unsigned i=0; i<32; ++i) {
        const uint32_t bit = 1u << i;
        if (!(observed & bit) || (blocked & bit)) continue;
        auto action = Ete::Action(Ete::mapping[3+i]);
        if (dialogue && action == Ete::Fire) action = Ete::ButtonB;
        if (dialogue && action == Ete::Roll) action = Ete::ButtonC;
        if (action >= Ete::ButtonA && action <= Ete::ButtonC) {
            const uint8_t button = 1u << (action-Ete::ButtonA);
            Ete::abcHeld |= button;
            if (edges & bit) Ete::abcPressed |= button;
        } else if (!dialogue) {
            Ete::apply(action, edges & bit, result.buttons, result.wheel);
        }
    }
    if (dialogue) { blocked = observed; return {}; }
    if (core2_config_is_active()) { blocked = observed; return {}; }
    return result;
}
}
#endif

extern "C" void game_input_poll(
    GameInputState* out_state
)
{
    if (!out_state)
        return;

#if defined(NAPETUNE_BOARD_CORES3_LITE)
    const bool wasConfig=core2_config_is_active();
    const KeyboardInput keyboard = pollKeyboard();
#endif
    const uint32_t core2Buttons = core2_input_source_poll();
    uint32_t napeButtons;
    uint32_t pulseButtons = 0;
    int32_t sumX;
    int32_t sumY;
    uint32_t packets;
    uint32_t firstUs;
    uint32_t lastUs;

    int32_t wheel;

    portENTER_CRITICAL(&s_inputMux);

    napeButtons  = s_napeButtons;
    if (s_pulseRelease) s_pulseRelease = false;
    else if (s_pulseCount)
    {
        pulseButtons = s_pulses[s_pulseRead];
        s_pulseRead = (s_pulseRead + 1) % 8;
        --s_pulseCount;
        s_pulseRelease = true;
    }
    // Consume exactly one time window.
    sumX = s_windowSumX;
    sumY = s_windowSumY;
    packets = s_windowPackets;
    firstUs = s_firstMotionUs;
    lastUs  = s_lastMotionUs;

    s_windowSumX = 0;
    s_windowSumY = 0;
    s_windowPackets = 0;
    s_firstMotionUs = 0;
    s_lastMotionUs = 0;

    wheel = s_napeWheel;
    s_napeWheel = 0;

    portEXIT_CRITICAL(&s_inputMux);

#if defined(NAPETUNE_BOARD_CORES3_LITE)
    if (wasConfig || core2_config_is_active()) {
        if (core2_config_is_active()) core2_config_ball(sumY);
        *out_state={};
        return;
    }
    napeButtons |= keyboard.buttons;
    wheel += keyboard.wheel;
#endif
    static uint32_t lastSteerMs;
    const uint32_t nowMs = millis();
    const uint32_t elapsed = nowMs-lastSteerMs;
    const int step = elapsed < 10 ? 0 : min(40u, elapsed);
    if (step) lastSteerMs = nowMs;
    const uint32_t digital = core2Buttons
#if defined(NAPETUNE_BOARD_CORES3_LITE)
        | keyboard.buttons
#endif
        ;
    const uint32_t combined =
        core2Buttons | napeButtons | pulseButtons;

    uint32_t pressed =
        combined & ~s_previousCombinedButtons;

    uint32_t released =
        s_previousCombinedButtons & ~combined;

    s_previousCombinedButtons =
        combined;


    int32_t normalizedX = 0;
    int32_t normalizedY = 0;

    if (
        packets > 0 &&
        firstUs != 0 &&
        lastUs != 0
    )
    {
        const uint32_t nowUs =
            micros();

        // If the last packet is already old, the user has stopped.
        // Do NOT replay old movement.
        const uint32_t ageUs =
            (uint32_t)(nowUs - lastUs);

        if (ageUs <= NAPE_GESTURE_GAP_US)
        {
            uint32_t spanUs =
                (uint32_t)(lastUs - firstUs);

            // One packet => spanUs can be zero.
            if (spanUs < NAPE_MIN_WINDOW_US)
                spanUs = NAPE_MIN_WINDOW_US;

            int64_t nx =
                ((int64_t)sumX *
                 (int64_t)NAPE_TARGET_WINDOW_US) /
                (int64_t)spanUs;

            int64_t ny =
                ((int64_t)sumY *
                 (int64_t)NAPE_TARGET_WINDOW_US) /
                (int64_t)spanUs;

            normalizedX =
                clamp32(
                    (int32_t)nx,
                    -NAPE_NORMALIZED_CLAMP_X,
                    NAPE_NORMALIZED_CLAMP_X
                );

            normalizedY =
                clamp32(
                    (int32_t)ny,
                    -NAPE_NORMALIZED_CLAMP_Y,
                    NAPE_NORMALIZED_CLAMP_Y
                );
        }
    }

#if defined(NAPETUNE_BOARD_CORES3_LITE)
    normalizedX += keyboard.x;
    normalizedY += keyboard.y;
#endif
    normalizedX += step * (int(bool(digital & GAME_INPUT_TURN_RIGHT)) - int(bool(digital & GAME_INPUT_TURN_LEFT)));
    normalizedY += step * (int(bool(digital & pitchDown)) - int(bool(digital & pitchUp)));
    out_state->buttons  = combined & ~(pitchUp|pitchDown);
    out_state->pressed  = pressed;
    out_state->released = released;

    out_state->aim_x =
        clamp16(normalizedX);

    out_state->aim_y =
        clamp16(normalizedY);

    out_state->wheel =
        clamp8(wheel);
}



// ============================================================
// BUTTONS
// ============================================================

extern "C" void game_input_set_nape_buttons(
    uint32_t buttons
)
{
    portENTER_CRITICAL(&s_inputMux);

    // State only. game_input_poll() owns edge generation.
    // This guarantees one DOWN/UP event per actual stable transition.
    s_napeButtons =
        buttons;

    portEXIT_CRITICAL(&s_inputMux);
}


// ============================================================
// MOTION
// ============================================================

extern "C" void game_input_add_nape_motion(
    int16_t dx,
    int16_t dy
)
{
    const uint32_t nowUs =
        micros();

    portENTER_CRITICAL(&s_inputMux);

    // If reports resumed after a pause, start a completely new window.
    if (
        s_lastMotionUs != 0 &&
        (uint32_t)(nowUs - s_lastMotionUs) >
            NAPE_GESTURE_GAP_US
    )
    {
        s_windowSumX = 0;
        s_windowSumY = 0;
        s_windowPackets = 0;
        s_firstMotionUs = 0;
    }

    if (s_windowPackets == 0)
    {
        s_firstMotionUs =
            nowUs;
    }

    s_windowSumX +=
        (int32_t)dx;

    s_windowSumY +=
        (int32_t)dy;

    ++s_windowPackets;

    s_lastMotionUs =
        nowUs;

    portEXIT_CRITICAL(&s_inputMux);
}


// ============================================================
// WHEEL
// ============================================================

extern "C" void game_input_add_nape_wheel(
    int8_t steps
)
{
    portENTER_CRITICAL(&s_inputMux);

    s_napeWheel +=
        steps;

    portEXIT_CRITICAL(&s_inputMux);
}


// ============================================================
// CLEAR
// ============================================================

extern "C" void game_input_clear_nape(void)
{
    portENTER_CRITICAL(&s_inputMux);

    s_napeButtons = 0;
    s_pulseRead = s_pulseWrite = s_pulseCount = 0;
    s_pulseRelease = false;

    s_windowSumX = 0;
    s_windowSumY = 0;
    s_windowPackets = 0;
    s_firstMotionUs = 0;
    s_lastMotionUs = 0;

    s_napeWheel = 0;

    portEXIT_CRITICAL(&s_inputMux);
}

// Wheel notches are discrete presses with a release poll between each one.
extern "C" void game_input_add_nape_pulse(uint32_t buttons)
{
    if (!buttons) return;
    portENTER_CRITICAL(&s_inputMux);
    if (s_pulseCount < 8)
    {
        s_pulses[s_pulseWrite] = buttons;
        s_pulseWrite = (s_pulseWrite + 1) % 8;
        ++s_pulseCount;
    }
    portEXIT_CRITICAL(&s_inputMux);
}
