#pragma once
#include "game_input.h"

namespace Ete {
enum Action : uint8_t {
    Off, Fire, Roll, Flare, Boost, Faster, Slower, Left, Right, Up, Down,
    Next, Prev, Guide, Hud, Page, Menu, Config, Center, Reticle, ButtonA, ButtonB, ButtonC, Count
};
struct Binding { const char* label; Action initial; };
constexpr Binding bindings[] = {
    {"BUTTON A", Boost}, {"BUTTON B", Fire}, {"BUTTON C", Right},
    {"SPACE", Fire}, {"MOUSE 1", Fire}, {"ENTER", Fire}, {"F", Fire},
    {"R", Roll}, {"MOUSE 2", Roll}, {"BACKSPACE", Roll}, {"RIGHT CTRL", Roll},
    {"F8", Flare}, {"C", Flare}, {"Q", Prev}, {"E", Next},
    {"LEFT SHIFT", Boost}, {"F9", Boost}, {"F12", Hud}, {"ESC", Menu},
    {"W", Faster}, {"UP", Faster}, {"F10", Faster}, {"TAB", Config},
    {"S", Slower}, {"DOWN", Slower}, {"F11", Slower}, {"Z", ButtonA},
    {"A", Left}, {"LEFT", Left}, {"X", ButtonB}, {"I", Up},
    {"D", Right}, {"RIGHT", Right}, {"V", ButtonC}, {"K", Down}
};
constexpr unsigned Size = sizeof(bindings)/sizeof(bindings[0]);
static_assert(Size == 35, "ABC + 32 UART bits");
constexpr uint32_t CenterMask = 1u << 23;
constexpr uint32_t ExitMask = 1u << 20;
extern uint8_t mapping[Size];
extern bool gaming, sendToPc;
enum class PcState : uint8_t { Offline, Sending, Muted, Legacy };
extern PcState pcState;
extern uint8_t abcHeld, abcPressed;
void apply(Action action, bool edge, uint32_t& buttons, int& wheel);
void configKeys(uint32_t held, uint32_t edges, int wheel);
}
