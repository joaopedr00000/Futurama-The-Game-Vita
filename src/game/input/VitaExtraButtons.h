#pragma once
#include "game/input/Pad.h"
#include "game/input/VitaPromptMapping.h"
namespace fut::input {
// In gameplay the left stick already provides movement. Preserve d-pad in menus.
inline void VitaExtraButtons(GamepadState& state, bool gameplay) {
    if(!gameplay) return;
    const auto direction=state.buttons & 15u;
    state.buttons &= ~15u;
    if(direction&4) state.analog[5]=255; // previous weapon / White (L2 equivalent)
    if(direction&8) state.analog[4]=255; // next weapon / Black (R2 equivalent)
    if(direction&1) state.buttons|=0x80; // right stick click
    if(direction&2) state.buttons|=0x40; // left stick click
}
}
