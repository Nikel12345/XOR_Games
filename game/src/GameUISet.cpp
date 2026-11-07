#include "PCH.h"
#include "GameUISet.h"
#include "EngineContext.h"
#include "UI_Manager.h"

void GameUISet::SetSandboxClicks(EngineContext* ctx, HotbarState* hotbar, std::string* player_name)
{
    constexpr uint32_t kMaxHotbarSlots = 9;

    UI_Manager* ui = ctx->GetUIManager();
    ui->OnClick("hover_button", [hotbar](const UIVarKey&) {
        hotbar->slots = hotbar->slots % kMaxHotbarSlots + 1; });
    ui->OnClick("slot", [hotbar](const UIVarKey& instance) {
        hotbar->selected_slot = instance[0]; });

    const UIVarId name_input_var  = ui->InternVar("name_input");
    const UIVarId player_name_var = ui->InternVar("player_name");
    ui->OnClick("name_apply", [ui, name_input_var, player_name_var, player_name](const UIVarKey&) {
        *player_name = ui->GetVar(name_input_var);
        ui->SetVar(player_name_var, *player_name); });
}
