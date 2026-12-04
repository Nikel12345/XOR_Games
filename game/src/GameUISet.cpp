#include "PCH.h"
#include "GameUISet.h"
#include "EngineContext.h"
#include "ObjectManager.h"
#include "UI_Manager.h"
#include "GameComponents.h"

void GameUISet::SetSandboxClicks(EngineContext* ctx)
{
    constexpr uint32_t kMaxHotbarSlots = 9;

    UI_Manager*    ui = ctx->GetUIManager();
    ObjectManager* om = ctx->GetObjectManager();
    ui->OnClick("hover_button", [om](const UIVarKey&) {
        if (PlayerComponent* player = FindPlayer(om)) player->hotbar_slots = player->hotbar_slots % kMaxHotbarSlots + 1; });
    ui->OnClick("slot", [om](const UIVarKey& instance) {
        if (PlayerComponent* player = FindPlayer(om)) player->selected_slot = instance[0]; });

    const UIVarId name_input_var = ui->InternVar("name_input");
    ui->OnClick("name_apply", [ui, om, name_input_var](const UIVarKey&) {
        if (PlayerComponent* player = FindPlayer(om)) player->name = ui->GetVar(name_input_var); });
}

PlayerComponent* GameUISet::FindPlayer(ObjectManager* om)
{
    SceneData* scene = om->GetActiveScene();
    if (!scene) return nullptr;
    PlayerComponent* player = nullptr;
    om->ForEach<PlayerComponent>(scene, [&player](PlayerComponent& found) { player = &found; });
    return player;
}
