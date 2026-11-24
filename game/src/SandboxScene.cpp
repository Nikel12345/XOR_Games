#include "PCH.h"
#include "SandboxScene.h"
#include "EngineContext.h"
#include "ObjectManager.h"
#include "BaseComponents.h"
#include "ModelManager.h"
#include "MaterialManager.h"
#include "MaterialParams.h"
#include "PositionStructure.h"
#include "Colliders.h"
#include "DebugColliderSystem.h"

void SandboxScene::CreateDebugColliders(EngineContext* ctx, const SceneName& scene_name)
{
    ObjectManager* objectManager = ctx->GetObjectManager();
    SceneData* scene = objectManager->GetActiveScene();
    if (!scene) return;
    if (!ctx->GetMaterialManager()->GetMaterial("debug_collider")) return;

    // Авто-формы модели для fallback-прохода физики: по OBB на каждый сабмеш из его локального
    // AABB. Считаем здесь, потому что словарь моделей живёт в Engine, которую Physics не линкует
    // (см. ColliderQuery::ModelColliders).
    ModelManager* mm = ctx->GetModelManager();
    std::vector<DebugColliderSystem::DebugShape> shapes = DebugColliderSystem::CollectDebugShapes(
        *objectManager, scene,
        [mm](ModelId id) -> std::vector<Collider> {
            std::vector<Collider> boxes;
            const ModelData* model = mm->GetModel(id, true);
            if (!model) return boxes;
            boxes.reserve(model->submeshes.size());
            for (const SubMeshData& sm : model->submeshes)
                boxes.push_back(Collider::Box(sm.aabb_half, sm.aabb_center));
            return boxes;
        });
    if (shapes.empty()) return;

    for (const DebugColliderSystem::DebugShape& s : shapes) {
        const char* model_name = (s.kind == ShapeKind::Box) ? "debug_box" : "debug_sphere";
        LocalMatrixProxy16 lm{};   // SoA-локаль: в CreateEntity едет как прокси (как PositionProxy16)
        for (int i = 0; i < 16; ++i) lm.m[i] = s.local[i];
        ctx->CreateEntity(scene_name,
            RenderableProxy::Single(ctx->GetModelManager()->InternModel(model_name),
                                    { ctx->GetMaterialManager()->InternMaterial("debug_collider") }, false),
            PositionProxy16{},          // перезапишется композицией parent × local
            ParentComponent{ s.owner },
            lm,
            DebugColliderTag{},
            EditorHiddenComponent{},    // движковый тег: не показывать в списке объектов UI
            GeneratedComponent{});      // сгенерировано кодом → не сериализуется, пересоздаётся генератором
    }
}

void SandboxScene::CreateModels(EngineContext* ctx)
{
    // --- "two_quads": ОДИН меш из двух НЕСВЯЗАННЫХ островов (ни общих вершин, ни общих рёбер). ---
    // Процедурный путь кладёт всю геометрию генератора в ОДИН сабмеш (ModelManager::CreateModel),
    // так что это ровно «1 меш, 2 разъединённые части»: один индирект-дроу на оба квада.
    // Индексы острова смещены на его vbase — нумерация идёт от вершины 0 МОДЕЛИ, не острова.
    // Цена объединения: bounding sphere считается по всем вершинам сразу и накрывает зазор между
    // квадами (каллинг от этого лишь консервативнее, мис-каллить не начнёт), а авто-бокс коллайдера
    // по сабмешу станет монолитным — обе части в одном ящике.
    ctx->CreateModel<PosUVNormal>("two_quads", [](std::vector<PosUVNormal>& v, std::vector<Uint32>& i) {
        const float cx[2] = { -1.0f, 1.0f };   // зазор 1.0 между квадами — разрыв виден глазом
        for (int q = 0; q < 2; ++q) {
            const uint32_t vbase = static_cast<uint32_t>(v.size());
            // Квад 1×1 в плоскости XY, нормаль +Z, обход CCW наружу. v-down канон (как quad в
            // Engine.cpp): v=0 у геометрического ВЕРХА, иначе текстура встанет вверх ногами.
            v.push_back({ cx[q] - 0.5f, -0.5f, 0.0f,  0,1,  0,0,1,  1,0,0 });
            v.push_back({ cx[q] + 0.5f, -0.5f, 0.0f,  1,1,  0,0,1,  1,0,0 });
            v.push_back({ cx[q] + 0.5f,  0.5f, 0.0f,  1,0,  0,0,1,  1,0,0 });
            v.push_back({ cx[q] - 0.5f,  0.5f, 0.0f,  0,0,  0,0,1,  1,0,0 });
            i.insert(i.end(), { vbase + 0, vbase + 1, vbase + 2,
                                vbase + 0, vbase + 2, vbase + 3 });
        }
    }, AnchorShift::Keep, ResourceTag::CodeOwned);

    // --- "ui_frame": рамка слота UI песочницы — кольцо в единичном квадрате, центр сдвигает AnchorShift, как у
    // ui_quad. Толщина задана долей стороны, поэтому растёт вместе с узлом. ---
    ctx->CreateModel<PosUVNormal>("ui_frame", [](std::vector<PosUVNormal>& v, std::vector<Uint32>& i) {
        constexpr float t = 0.08f;
        const float corners[8][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 },
                                      { t, t }, { 1 - t, t }, { 1 - t, 1 - t }, { t, 1 - t } };
        for (const auto& c : corners) v.push_back({ c[0], c[1], 0.0f,  c[0], 1.0f - c[1],  0,0,1,  1,0,0 });
        for (Uint32 side = 0; side < 4; ++side) {
            const Uint32 outer0 = side, outer1 = (side + 1) % 4, inner0 = 4 + side, inner1 = 4 + (side + 1) % 4;
            i.insert(i.end(), { outer0, outer1, inner1,  outer0, inner1, inner0 });   // CCW, как ui_quad
        }
    }, AnchorShift::Center, ResourceTag::CodeOwned);
}

void SandboxScene::DeleteModels(EngineContext* ctx)
{
    ModelManager* modelManager = ctx->GetModelManager();
    modelManager->DeleteModel(modelManager->ModelIdOf("two_quads"), NameSlot::Release);
    modelManager->DeleteModel(modelManager->ModelIdOf("ui_frame"), NameSlot::Release);
}

// Материалы CodeOwned: снос сцены их не удаляет, и при повторной загрузке генератор находит прежние.
// Параметры пишутся каждый раз, поэтому правка из инспектора живёт до перезагрузки сцены.
void SandboxScene::CreateUIMaterials(EngineContext* ctx)
{
    MaterialManager* materialManager = ctx->GetMaterialManager();
    const auto create = [ctx, materialManager](const std::string& name, const UIMaterialParams& params) {
        Material* material = materialManager->GetMaterial(name);
        if (!material)
            material = ctx->CreateMaterial(name,
                { { TextureSlotRole::Albedo, { "default_albedo" } } }, { "UI" }, ResourceTag::CodeOwned);
        ctx->SetMaterialParams(material, "UI", params);
    };

    // UI-материал (тип UI: bg/text цвета, albedo=default_albedo). Программу "UI" создаёт движок
    // (InitDefaultShaders) — к MainInit она уже есть.
    // Посадку/размер теперь считает Yoga (rect узла), поэтому text_height/anchor нейтральны
    // (1,0) — шейдер просто заливает узел текстом. Цвета: тёмный фон + золотой текст.
    create("ui_mat",       UIMaterialParams{ { 0.10f, 0.10f, 0.15f, 1.0f }, { 1.0f, 0.85f, 0.2f, 1.0f }, 1.0f, 0.0f });
    create("ui_slot_mat",  UIMaterialParams{ { 0.35f, 0.35f, 0.35f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 0.0f });
    create("ui_frame_mat", UIMaterialParams{ { 1.0f, 0.85f, 0.2f, 1.0f },   { 1.0f, 0.85f, 0.2f, 1.0f }, 1.0f, 0.0f });
    create("ui_caret_mat", UIMaterialParams{ { 1.0f, 0.85f, 0.2f, 1.0f },   { 0.10f, 0.10f, 0.15f, 1.0f }, 1.0f, 0.0f });
    create("ui_list_text_mat", UIMaterialParams{ { 0.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 0.85f, 0.2f, 1.0f }, 1.0f, 0.0f });
    create("ui_thumb_hover_mat",  UIMaterialParams{ { 1.0f, 0.93f, 0.5f, 1.0f },  { 1.0f, 0.93f, 0.5f, 1.0f },  1.0f, 0.0f });
    create("ui_thumb_active_mat", UIMaterialParams{ { 1.0f, 1.0f, 0.85f, 1.0f },  { 1.0f, 1.0f, 0.85f, 1.0f },  1.0f, 0.0f });
}
