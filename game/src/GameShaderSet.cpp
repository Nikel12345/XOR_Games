#include "PCH.h"
#include "GameShaderSet.h"
#include "EngineContext.h"
#include "ShaderManager.h"
#include "GravityCenterDataModule.h"

void GameShaderSet::RegisterShaderFuncs(EngineContext* ctx, GravityCenterDataModule* gravity_center_data)
{
    ctx->GetShaderManager()->RegisterPushKind("gravity_centers",
        [gravity_center_data](const PushConstantBinder& binder, const PushInput&) {
            binder.Push(GravityCenterCountPushData{ gravity_center_data->AskCenterCount(binder.frame), {} });
        });
}
