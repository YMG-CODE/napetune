#pragma once
#include <stdint.h>

namespace nape_config_keys {
// Keep persisted k0..k3 as F9..F12; append F8 as k4.
constexpr int slot(uint8_t usage) {
    return usage == 0x41 ? 4 : (usage >= 0x42 && usage <= 0x45 ? usage - 0x42 : -1);
}
constexpr uint8_t uiSlot(uint8_t item) { return item == 2 ? 4 : item - 3; }
constexpr bool blockWheel(uint8_t held, uint16_t last, uint16_t now) {
    return held != 0 || (last != 0 && (uint16_t)(now - last) <= 250);
}
static_assert(slot(0x41) == 4 && slot(0x42) == 0 && slot(0x45) == 3, "F8-F12 persistence mapping");
static_assert(slot(0x3F) == -1 && slot(0x40) == -1 && slot(0) == -1, "Wheel usages are not config keys");
static_assert(uiSlot(2) == 4 && uiSlot(3) == 0 && uiSlot(6) == 3, "UI F8-F12 order");
static_assert(blockWheel(1u << 4, 0, 100), "F8 held blocks wheel");
static_assert(blockWheel(0, 100, 350) && !blockWheel(0, 100, 351), "Release guard boundary");
static_assert(blockWheel(0, 65530, 10), "Release guard rollover");
static_assert(!blockWheel(0, 0, 100), "Unmodified wheel remains enabled");
}
