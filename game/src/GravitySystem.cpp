#include "PCH.h"
#include <cmath>
#include "GravitySystem.h"
#include "ObjectManager.h"
#include "BaseComponents.h"
#include "PositionStructure.h"
#include "EngineProfiler.h"
#include "GameComponents.h"

// Гравитация центров, ЗАДАННЫХ СЦЕНОЙ: притягивает не безымянная константа, а сущность с
// GravityComponent — центр там, где её Transform, сила = её gm (см. BaseComponents.h). Центров
// может быть несколько, ускорения складываются; ни одного — кубы летят по инерции.
// gm ОБЯЗАН равняться GRAVITY_CONST * CENTRAL_MASS из scripts/scene_gen/scene_gen.py
// (сейчас 1 * 5000 = 5000): скорость круговой орбиты sqrt(GM/r) считает генератор — при другом gm
// орбиты станут эллиптичными/раскрутятся. Форму орбиты задаёт ТОЛЬКО gm.
// Гравитация ОБЪЁМНАЯ: ускорение считается по полному радиусу |(x,y,z)| и меняет все три
// компоненты скорости. Раньше она была плоской (XZ-радиус, только vx/vz) — под секции с
// заметной высотой это не годится: генератор ставит кубу скорость круговой орбиты по ПОЛНОМУ
// радиусу, её плоскость наклонена, и без y-составляющей ускорения куб просто улетал бы по
// прямой вверх/вниз от своего кольца. Плата — диск с ненулевой высотой живёт своей жизнью:
// кубы качаются через y == 0, как и положено наклонным орбитам.
static constexpr float kGravSoft = 1e-3f;   // защита от деления на ~0 у самого центра
static constexpr float kGravSoft2 = kGravSoft * kGravSoft;   // зажим r2 значением, без ветки

void GravitySystem::Tick(ObjectManager* om)
{
    SceneData* scene = om->GetActiveScene();
    if (!scene) return;

    const GravityWorldComponent* gravity_world = nullptr;
    om->ForEach<GravityWorldComponent>(scene, [&gravity_world](GravityWorldComponent& world) {
        gravity_world = &world;
    });
    if (!gravity_world) return;

    SimulateGravity(om, scene, gravity_world->sim_dt);
    ReturnJets(om, scene, gravity_world->jet_return_distance);
}

void GravitySystem::SimulateGravity(ObjectManager* om, SceneData* scene, float sim_dt)
{
    PROF_SCOPE(Sim, "  simulate_gravity (Game)");

    // Проход 1 — центры. Их единицы, и снимаем мы их ОДИН раз: иначе обход миллиона кубов
    // пришлось бы делать по разу на центр. Сам центр симуляция не двигает — он стоит там, куда
    // его поставила сцена (или редактор).
    gravity_sources.clear();
    om->ForEach<Positions, GravityComponent>(scene,
        [this](SoAElement<Positions> pos_el, GravityComponent& G)
    {
        Positions& P = pos_el.container();
        const size_t i = pos_el.i();
        gravity_sources.push_back({ P.x[i], P.y[i], P.z[i], G.gm, G.id,
                                    std::max(G.core_radius * G.core_radius, kGravSoft2) });
    });

    // Проход 2 — притягиваемые: сначала скорость по каждому источнику, потом интеграция позиций.
    // Два отдельных цикла без ветвлений и с колонками в локальных __restrict — только в такой
    // форме тело векторизуется (замерено на 800k). Поэтому и обход —
    // ForEachArchetype: поэлементная форма ForEach невекторизуема в принципе.
    const std::vector<GravitySource>& sources = gravity_sources;
    om->ForEachArchetype<Positions, Velocities>(scene,
        [&](ComponentArray<Positions, void>* pos_arr, ComponentArray<Velocities, void>* vel_arr,
            const std::vector<Entity>& ents)
    {
        Positions&  P = pos_arr->data;
        Velocities& V = vel_arr->data;
        const int n = static_cast<int>(ents.size());
        if (n == 0) return;

        float* __restrict px = P.x.data();
        float* __restrict py = P.y.data();
        float* __restrict pz = P.z.data();
        float* __restrict vx = V.x.data();
        float* __restrict vy = V.y.data();
        float* __restrict vz = V.z.data();
        const float dt = sim_dt;

        // Состав компонентов у всех сущностей архетипа один, поэтому джет ли это — решает первая.
        const bool attracted = !om->Has<JetComponent>(scene, ents[0]);

        if (attracted) for (const GravitySource& s : sources) {
            const float sx = s.x, sy = s.y, sz = s.z, gm = s.gm, r2_floor = s.r2_floor;
            VEC_HOT("gravity_step");
            for (int i = 0; i < n; ++i) {
                const float dx = sx - px[i], dy = sy - py[i], dz = sz - pz[i];
                const float rr = dx * dx + dy * dy + dz * dz;
                // Зажим = max, его векторизатор берёт. Внутри шара r2 = R^2, и k*d = gm*d/R^3 —
                // ровно линейное ускорение однородного шара; снаружи прежнее gm/r^2.
                const float r2 = rr < r2_floor ? r2_floor : rr;
                const float k  = gm / (r2 * std::sqrt(r2));
                vx[i] += dx * k * dt;
                vy[i] += dy * k * dt;
                vz[i] += dz * k * dt;
            }
        }

        VEC_HOT("integrate_positions");
        for (int i = 0; i < n; ++i) {
            px[i] += vx[i] * dt;
            py[i] += vy[i] * dt;
            pz[i] += vz[i] * dt;
        }
    });
}

void GravitySystem::ReturnJets(ObjectManager* om, SceneData* scene, float return_distance)
{
    PROF_SCOPE(Sim, "  return_jets (Game)");
    if (gravity_sources.empty()) return;

    // Центр и его объекты связаны ключом: объекты центра — джеты с center == его id. Отсюда и
    // форма обхода — [центры][их объекты]: внешний цикл по центрам, внутренний выбирает объекты
    // своего центра. Скорость не трогаем: вернувшийся куб снова летит тем же курсом.
    const float return2 = return_distance * return_distance;
    om->ForEachArchetype<Positions, JetComponent>(scene,
        [&](ComponentArray<Positions, void>* pos_arr, ComponentArray<JetComponent>* jet_arr)
    {
        Positions& P = pos_arr->data;
        const std::vector<JetComponent>& J = jet_arr->data;
        const size_t n = J.size();
        for (const GravitySource& c : gravity_sources) {
            for (size_t i = 0; i < n; ++i) {
                if (J[i].center != c.id) continue;
                const float dx = P.x[i] - c.x, dy = P.y[i] - c.y, dz = P.z[i] - c.z;
                if (dx * dx + dy * dy + dz * dz <= return2) continue;
                P.x[i] = c.x;
                P.y[i] = c.y;
                P.z[i] = c.z;
            }
        }
    });
}
