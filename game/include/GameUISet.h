#pragma once
#include <cstdint>
#include <string>
#include "ResourceId.h"

class EngineContext;
class UI_Manager;

struct HotbarState {
    uint32_t selected_slot = 0;
};

namespace GameUISet
{
    void SetSandboxClicks(EngineContext* ctx, HotbarState* hotbar, std::string* player_name);
    uint32_t HotbarSlots(const UI_Manager& ui, UIVarId slots_var);
}
