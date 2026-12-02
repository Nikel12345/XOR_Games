#include "PCH.h"
#include <optional>
#include "Engine.h"
#include "EngineContext.h"
#include "ObjectManager.h"
#include "BaseComponents.h"
#include "CameraManager.h"
#include "ModelManager.h"
#include "MaterialManager.h"
#include "MaterialParams.h"
#include "BufferManager.h"
#include "BatchBuilder.h"
#include "PassManager.h"
#include "InputManager.h"
#include "QueueManager.h"
#include "GeometryPool.h"
#include "PositionStructure.h"

// Зонд гонки очередей в пуле геометрии под синхро-валидацией Vulkan (syncval).
// Запуск: Sandbox.exe <режим> [epoch] [load=N] [quads=N] [sim_ms=N] [bytes=N] [actions=N] [still] [no_params]; CWD — любой каталог, сцена пишется в probe_scenes/.
//   control_race   — запись на очереди копирования и чтение на графической без ожидания: syncval обязан сообщить.
//   control_fenced — то же, но чтение после ожидания фенса записи: сообщений быть не должно.
//   control_war    — наоборот: чтение на графической без ожидания, следом запись на очереди копирования.
//   idle           — модели не меняются: фон.
//   append         — новые модели дописываются в конец пула без роста тела.
//   reclaim        — рисуемая модель каждый раз удаляется и создаётся того же размера: новая ложится в ту же дыру.
//   grow           — каждая новая модель растит тело пула (ревью 1.12).
//   pool_war       — как pool_write, но перед записью зонд сам читает тот же участок копией на графической
//                    очереди без ожидания: видит ли syncval чужое чтение пула внутри конвейера.
//   pool_write     — зонд сам пишет в участок рисуемой модели на очереди копирования без фенса: контроль
//                    того, что syncval видит запись в пул против кадров в полёте внутри конвейера движка.
// epoch — после каждой правки моделей SetDirtyBatches, как команда редактора; без него — как код игры.
// load=N — N сущностей рисуемой модели: окно гонки открыто, пока кадр в полёте на GPU, и без нагрузки
// поток фенсов дожидается рендера раньше, чем prepare следующего тика отправит запись.
// actions=N — число правок (по умолчанию 200); idle стоит столько же тиков.
// no_params — материал без блока параметров: шейдер читает чужой uniform-блок, и картинка мерцает (ревью 1.5).
// still — reclaim пересоздаёт модель на той же глубине: картинка обязана стоять.
// bytes=N — размер буфера контролей (по умолчанию 64 МБ).
// quads=N — квадов в рисуемой модели (по умолчанию 4096): нагрузка на GPU без роста числа сущностей.
// sim_ms=N — тик sim длиннее на N мс до prepare, как сборка населения большой сцены: заливка уходит
// позже, когда рендер-поток уже отправил следующий кадр.

extern "C" __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;

namespace {

constexpr const char* kProbeScene      = "queue_race";
constexpr const char* kProbeScenesRoot = "probe_scenes";
constexpr const char* kDrawnModel      = "race_drawn";
constexpr const char* kReserveModel    = "race_reserve";
constexpr const char* kMaterial        = "race_material";

constexpr uint32_t kAddedQuads   = 256;
constexpr int      kWarmupTicks  = 180;
constexpr int      kCooldownTicks = 180;

enum class Mode { ControlRace, ControlFenced, ControlWar, Idle, Append, Reclaim, Grow, PoolWrite, PoolWar };

struct ProbeOptions {
    bool     bump_epoch = false;
    int      entity_count = 1;
    uint32_t drawn_quads = 4096;
    int      sim_delay_ms = 0;
    Uint32   control_bytes = 64u << 20;
    int      action_count = 200;
    bool     still = false;
    bool     material_params = true;
};

std::optional<Mode> ParseMode(std::string_view name)
{
    if (name == "control_race")   return Mode::ControlRace;
    if (name == "control_fenced") return Mode::ControlFenced;
    if (name == "control_war")    return Mode::ControlWar;
    if (name == "idle")           return Mode::Idle;
    if (name == "append")         return Mode::Append;
    if (name == "reclaim")        return Mode::Reclaim;
    if (name == "grow")           return Mode::Grow;
    if (name == "pool_write")     return Mode::PoolWrite;
    if (name == "pool_war")       return Mode::PoolWar;
    return std::nullopt;
}

auto StripGenerator(uint32_t quads, float depth)
{
    return [quads, depth](std::vector<PosUVNormal>& vertices, std::vector<Uint32>& indices) {
        float column = 0.0f;
        float row = 0.0f;
        for (uint32_t quad = 0; quad < quads; ++quad) {
            const Uint32 base = safe_u32(vertices.size());
            const float x = column * 0.03f - 1.0f;
            const float y = row * 0.03f - 1.0f;
            vertices.push_back({ x,         y,         depth, 0, 1, 0, 0, 1, 1, 0, 0 });
            vertices.push_back({ x + 0.02f, y,         depth, 1, 1, 0, 0, 1, 1, 0, 0 });
            vertices.push_back({ x + 0.02f, y + 0.02f, depth, 1, 0, 0, 0, 1, 1, 0, 0 });
            vertices.push_back({ x,         y + 0.02f, depth, 0, 0, 0, 0, 1, 1, 0, 0 });
            indices.insert(indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
            column += 1.0f;
            if (column >= 64.0f) { column = 0.0f; row += 1.0f; }
        }
    };
}

class QueueRaceProbe {
public:
    QueueRaceProbe(Engine* engine, Mode mode, const ProbeOptions& options)
        : engine(engine), ctx(engine->GetEngineContext()), mode(mode), options(options) {}

    void RunControl();
    void Init();
    void Tick();
    void Report() const;

private:
    void CreateSceneContent();
    void Act();
    void WriteDrawnRangeUnfenced();
    bool LastActionPlaced() const;
    SDL_GPUBuffer* PoolPositionBody() const;

    Engine* engine;
    EngineContext* ctx;
    Mode mode;
    ProbeOptions options;

    int ticks = 0;
    int actions = 0;
    int ticks_after_actions = 0;
    std::string last_model;
    uint32_t drawn_first_vertex = 0;
    int same_place = 0;
    int moved_place = 0;
    int growths = 0;
    SDL_GPUBuffer* seen_body = nullptr;
    bool reserve_dropped = false;
};

void QueueRaceProbe::RunControl()
{
    SDL_GPUDevice* device = engine->GetQueueManager()->GetDevice();
    const Uint32 kBytes = options.control_bytes;

    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buffer_info.size = kBytes;
    SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(device, &buffer_info);

    SDL_GPUTransferBufferCreateInfo upload_info{};
    upload_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload_info.size = kBytes;
    SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(device, &upload_info);
    SDL_memset(SDL_MapGPUTransferBuffer(device, upload, false), 0x5A, kBytes);
    SDL_UnmapGPUTransferBuffer(device, upload);

    SDL_GPUTransferBufferCreateInfo download_info{};
    download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    download_info.size = kBytes;
    SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(device, &download_info);

    const auto submit_write = [&] {
        SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBufferOnQueue(device, SDL_GPU_QUEUETYPE_TRANSFER);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cb);
        const SDL_GPUTransferBufferLocation src{ upload, 0 };
        const SDL_GPUBufferRegion dst{ buffer, 0, kBytes };
        SDL_UploadToGPUBuffer(pass, &src, &dst, false);
        SDL_EndGPUCopyPass(pass);
        return SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    };
    const auto submit_read = [&] {
        SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBufferOnQueue(device, SDL_GPU_QUEUETYPE_GRAPHICS);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cb);
        const SDL_GPUBufferRegion src{ buffer, 0, kBytes };
        const SDL_GPUTransferBufferLocation dst{ download, 0 };
        SDL_DownloadFromGPUBuffer(pass, &src, &dst);
        SDL_EndGPUCopyPass(pass);
        return SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    };

    const bool fenced = mode == Mode::ControlFenced;
    SDL_GPUFence* write_fence = nullptr;
    SDL_GPUFence* read_fence = nullptr;
    if (mode == Mode::ControlWar) {
        read_fence = submit_read();
        write_fence = submit_write();
    } else {
        write_fence = submit_write();
        if (fenced) SDL_WaitForGPUFences(device, true, &write_fence, 1);
        read_fence = submit_read();
    }

    SDL_GPUFence* fences[2] = { write_fence, read_fence };
    SDL_WaitForGPUFences(device, true, fences, 2);
    SDL_ReleaseGPUFence(device, write_fence);
    SDL_ReleaseGPUFence(device, read_fence);
    SDL_ReleaseGPUTransferBuffer(device, upload);
    SDL_ReleaseGPUTransferBuffer(device, download);
    SDL_ReleaseGPUBuffer(device, buffer);

    Log::Info("QueueRaceProbe: control done, {}", mode == Mode::ControlWar ? "write after an unwaited read"
                                                  : fenced ? "read after waiting the write fence" : "read after an unwaited write");
}

void QueueRaceProbe::Init()
{
    CameraManager* cameras = engine->GetCameraManager();
    Camera* camera = cameras->CreateCamera(engine->GetWindowWidth(), engine->GetWindowHeight());
    cameras->SetActiveCamera(0);
    camera->SetView(glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    engine->GetObjectManager()->CreateScene(kProbeScene);
    ctx->SaveScene(kProbeScene, kProbeScenesRoot);
    ctx->RegisterSceneGenerator(kProbeScene, [this] { CreateSceneContent(); });
    ctx->LoadScene(kProbeScene, kProbeScenesRoot);
}

void QueueRaceProbe::CreateSceneContent()
{
    Material* material_data = ctx->CreateMaterial(kMaterial, {}, { "LitColor" });
    if (options.material_params) {
        OpaqueMaterialParams params;
        params.baseColor[0] = 1.0f; params.baseColor[1] = 0.45f; params.baseColor[2] = 0.1f;
        ctx->SetMaterialParams(material_data, "LitColor", params);
    }
    ctx->CreateModel<PosUVNormal>(kDrawnModel, StripGenerator(options.drawn_quads, 0.0f));
    if (mode == Mode::Append)
        ctx->CreateModel<PosUVNormal>(kReserveModel, StripGenerator(kAddedQuads * safe_i_u32(options.action_count), -1.0f));
    last_model = kDrawnModel;

    const ModelId model = ctx->GetModelManager()->InternModel(kDrawnModel);
    const MaterialId material = ctx->GetMaterialManager()->InternMaterial(kMaterial);
    PositionProxy16 position{};
    for (int i = 0; i < options.entity_count; ++i) {
        ctx->CreateEntity(kProbeScene, RenderableProxy::Single(model, { material }), position,
                          GeneratedComponent{}, EditorHiddenComponent{});
        position.z -= 0.001f;
    }
}

SDL_GPUBuffer* QueueRaceProbe::PoolPositionBody() const
{
    const GeometryPool* pool = ctx->GetModelManager()->DefaultPool();
    const BufferData* data = engine->GetBufferManager()->GetBufferData(pool->Streams()[0].buffer);
    return data ? data->buffers[0] : nullptr;
}

void QueueRaceProbe::WriteDrawnRangeUnfenced()
{
    SDL_GPUDevice* device = engine->GetQueueManager()->GetDevice();
    const GeometryPool* pool = ctx->GetModelManager()->DefaultPool();
    const ModelData* drawn = ctx->GetModelManager()->GetModel(kDrawnModel, true);
    SDL_GPUBuffer* body = PoolPositionBody();
    if (!drawn || !body) return;

    constexpr Uint32 kBytes = 256;
    SDL_GPUTransferBufferCreateInfo upload_info{};
    upload_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload_info.size = kBytes;
    SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(device, &upload_info);
    SDL_memset(SDL_MapGPUTransferBuffer(device, upload, false), 0, kBytes);
    SDL_UnmapGPUTransferBuffer(device, upload);

    const SDL_GPUBufferRegion region{ body, drawn->vertex_range.first * pool->Streams()[0].stride, kBytes };

    SDL_GPUTransferBuffer* download = nullptr;
    SDL_GPUFence* read_fence = nullptr;
    if (mode == Mode::PoolWar) {
        SDL_GPUTransferBufferCreateInfo download_info{};
        download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        download_info.size = kBytes;
        download = SDL_CreateGPUTransferBuffer(device, &download_info);
        SDL_GPUCommandBuffer* read_cb = SDL_AcquireGPUCommandBufferOnQueue(device, SDL_GPU_QUEUETYPE_GRAPHICS);
        SDL_GPUCopyPass* read_pass = SDL_BeginGPUCopyPass(read_cb);
        const SDL_GPUTransferBufferLocation read_dst{ download, 0 };
        SDL_DownloadFromGPUBuffer(read_pass, &region, &read_dst);
        SDL_EndGPUCopyPass(read_pass);
        read_fence = SDL_SubmitGPUCommandBufferAndAcquireFence(read_cb);
    }

    SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBufferOnQueue(device, SDL_GPU_QUEUETYPE_TRANSFER);
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cb);
    const SDL_GPUTransferBufferLocation src{ upload, 0 };
    SDL_UploadToGPUBuffer(pass, &src, &region, false);
    SDL_EndGPUCopyPass(pass);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);
    if (read_fence) {
        SDL_WaitForGPUFences(device, true, &read_fence, 1);
        SDL_ReleaseGPUFence(device, read_fence);
        SDL_ReleaseGPUTransferBuffer(device, download);
    }
    SDL_ReleaseGPUTransferBuffer(device, upload);
}

bool QueueRaceProbe::LastActionPlaced() const
{
    const ModelData* model = ctx->GetModelManager()->GetModel(last_model, true);
    return model && model->placed;
}

void QueueRaceProbe::Act()
{
    ModelManager* models = ctx->GetModelManager();
    if (!LastActionPlaced()) return;

    switch (mode) {
    case Mode::Append: {
        if (!reserve_dropped) {
            models->DeleteModel(models->ModelIdOf(kReserveModel), NameSlot::Release);
            reserve_dropped = true;
            return;
        }
        last_model = "race_append_" + std::to_string(actions);
        ctx->CreateModel<PosUVNormal>(last_model, StripGenerator(kAddedQuads, -1.0f));
        break;
    }
    case Mode::Reclaim: {
        const ModelData* drawn = models->GetModel(kDrawnModel, true);
        if (actions > 0) (drawn->vertex_range.first == drawn_first_vertex ? same_place : moved_place) += 1;
        drawn_first_vertex = drawn->vertex_range.first;
        models->DeleteModel(models->ModelIdOf(kDrawnModel), NameSlot::Keep);
        ctx->CreateModel<PosUVNormal>(kDrawnModel, StripGenerator(options.drawn_quads, options.still || actions % 2 != 0 ? 0.0f : 0.1f));
        break;
    }
    case Mode::Grow:
        last_model = "race_grow_" + std::to_string(actions);
        ctx->CreateModel<PosUVNormal>(last_model, StripGenerator(kAddedQuads, -1.0f));
        break;
    case Mode::PoolWrite:
    case Mode::PoolWar:
        WriteDrawnRangeUnfenced();
        break;
    default:
        break;
    }

    ++actions;
    if (options.bump_epoch) engine->GetBatchBuilder()->SetDirtyBatches(true);
}

void QueueRaceProbe::Tick()
{
    engine->GetInputManager()->ExecuteCommands(ctx);
    ++ticks;

    if (SDL_GPUBuffer* body = PoolPositionBody(); body != seen_body) {
        if (seen_body && actions > 0) ++growths;
        seen_body = body;
    }

    if (ticks < kWarmupTicks) return;
    if (ticks == kWarmupTicks) {
        uint32_t commands = 0;
        for (uint8_t slot = 0; slot < BUFFERING_LEVEL; ++slot)
            commands = std::max(commands, engine->GetPassManager()->AskRegions(slot).total_commands);
        size_t shader_batches = 0;
        for (const PassBatches& pass : engine->GetBatchBuilder()->GetPassBatches())
            shader_batches += pass.shader_batches.size();
        Log::Info("QueueRaceProbe: after warmup {} draw commands in a slot, {} shader batches", commands, shader_batches);
    }
    if (options.sim_delay_ms > 0 && ticks_after_actions == 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(options.sim_delay_ms));
    if (actions < options.action_count) { Act(); return; }
    if (++ticks_after_actions >= kCooldownTicks) engine->RequestQuit();
}

void QueueRaceProbe::Report() const
{
    Log::Info("QueueRaceProbe: ticks {}, actions {}, pool body regrown {} times, reclaim same place {} / moved {}",
        ticks, actions, growths, same_place, moved_place);
}

} // namespace

int main(int argc, char** argv)
{
    const std::optional<Mode> mode = ParseMode(argc > 1 ? argv[1] : "idle");
    if (!mode) {
        Log::Warn("QueueRaceProbe: unknown mode '{}'", argv[1]);
        return 2;
    }
    ProbeOptions options;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "epoch") options.bump_epoch = true;
        else if (arg.starts_with("load=")) options.entity_count = std::max(1, std::atoi(argv[i] + 5));
        else if (arg.starts_with("quads=")) options.drawn_quads = safe_i_u32(std::max(1, std::atoi(argv[i] + 6)));
        else if (arg.starts_with("sim_ms=")) options.sim_delay_ms = std::max(0, std::atoi(argv[i] + 7));
        else if (arg == "still") options.still = true;
        else if (arg == "no_params") options.material_params = false;
        else if (arg.starts_with("actions=")) options.action_count = std::max(1, std::atoi(argv[i] + 8));
        else if (arg.starts_with("bytes=")) options.control_bytes = safe_i_u32(std::max(4, std::atoi(argv[i] + 6)));
    }

    std::string title = "QueueRaceProbe:";
    for (int i = 1; i < argc; ++i) (title += " ") += argv[i];
    EngineConfig cfg;
    cfg.title = title.c_str();
    Engine engine(cfg);
    if (!engine.IsValid()) return 1;

    QueueRaceProbe probe(&engine, *mode, options);
    if (*mode == Mode::ControlRace || *mode == Mode::ControlFenced || *mode == Mode::ControlWar) {
        probe.RunControl();
        return 0;
    }

    probe.Init();
    engine.SetGameIterate([&probe] { probe.Tick(); });
    const int code = engine.Run();
    probe.Report();
    return code;
}
