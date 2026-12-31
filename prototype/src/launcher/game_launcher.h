#pragma once

enum class LauncherSelection
{
    NONE,
    TUNING_MODE,
    MECHA_PROTOCOL,
    DEMO_MODE,
    SHOWCASE,
    IZ_LOUNGE,
    HANGAR,
    FREE_FLIGHT,
    ORBIT_TEST
};

void launcher_begin();
LauncherSelection launcher_update();
void launcher_draw();
