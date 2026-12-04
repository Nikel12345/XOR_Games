#pragma once

class EngineContext;
class ObjectManager;
struct PlayerComponent;

namespace GameUISet
{
    void SetSandboxClicks(EngineContext* ctx);
    // nullptr — нет активной сцены или сущности игрока в ней. Указатель действует до структурной правки ECS.
    PlayerComponent* FindPlayer(ObjectManager* om);
}
