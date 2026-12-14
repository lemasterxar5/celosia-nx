#pragma once
#include <cstdint>

// v170: the cheats menu's codes (sotc_cheats.cpp). Bit i of live settings' `cheats` turns cheat i on.
namespace sotc_cheats
{
    constexpr int kCount = 6;
    constexpr int kColossus15Index = 3, kColossus16Index = 4, kEquipIndex = 5;
    // Once a frame on the game thread (syncFrame): the enabled cheats' codes on guest memory.
    void frame(uint8_t *rdram);
    const char *name(int i);
}
// v192: Extras > hard mode (sotc_hard.cpp); once a frame after the cheats.
namespace sotc_hard
{
    void frame(uint8_t *rdram);
}
// v193: the PAL disc's languages (sotc_lang.cpp), from sotc_hard::frame.
namespace sotc_lang
{
    void frame(uint8_t *rdram);
}
// v192b: the colossus diagnostics (sotc_colossus_diag.cpp), from sotc_hard::frame.
namespace sotc_colossus_diag
{
    void frame(uint8_t *rdram);
}
// v209: Graphics > field of view / aspect, Extras > one hit (sotc_extras.cpp), from sotc_hard::frame.
namespace sotc_extras
{
    void frame(uint8_t *rdram);
}
