#pragma once
#include <cstdint>
#include <string>

class EngineContext;

struct HotbarState {
    uint32_t slots = 5;
    uint32_t selected_slot = 0;
};

namespace GameUISet
{
    void SetSandboxClicks(EngineContext* ctx, HotbarState* hotbar, std::string* player_name);
}
