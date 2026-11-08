#include "PCH.h"
#include "GameUISet.h"
#include "EngineContext.h"
#include "UI_Manager.h"
#include <charconv>

void GameUISet::SetSandboxClicks(EngineContext* ctx, HotbarState* hotbar, std::string* player_name)
{
    constexpr uint32_t kMaxHotbarSlots = 9;

    UI_Manager* ui = ctx->GetUIManager();
    const UIVarId slots_var = ui->InternVar("slots");
    ui->OnClick("hover_button", [ui, slots_var](const UIVarKey&) {
        ui->SetVar(slots_var, HotbarSlots(*ui, slots_var) % kMaxHotbarSlots + 1); });
    ui->OnClick("slot", [hotbar](const UIVarKey& instance) {
        hotbar->selected_slot = instance[0]; });

    const UIVarId name_input_var  = ui->InternVar("name_input");
    const UIVarId player_name_var = ui->InternVar("player_name");
    ui->OnClick("name_apply", [ui, name_input_var, player_name_var, player_name](const UIVarKey&) {
        *player_name = ui->GetVar(name_input_var);
        ui->SetVar(player_name_var, *player_name); });
}

uint32_t GameUISet::HotbarSlots(const UI_Manager& ui, UIVarId slots_var)
{
    const std::string value = ui.GetVar(slots_var);
    uint32_t slots = 0;
    const std::from_chars_result result = std::from_chars(value.data(), value.data() + value.size(), slots);
    return result.ec == std::errc{} ? slots : 0;
}
