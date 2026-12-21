#include "host.h"
#include "Main.h"
#include "mission/Mission.h"
#include "mission/game.h"
#include "actors/C_player.h"
#include "vehicles/C_car.h"
#include "I3D/I3D.h"
#include <cstdio>

// Optional replay diagnostics. Keep all measurements out of the simulation.
void mafia::traceGameplay(unsigned elapsed) {
    auto *player = act_mission->GetGame()->GetPlayer();
    if (!player) return;
    auto *car = player->GetCar();
    auto *subject = car ? car->GetFrame() : player->GetFrame();
    if (!subject) return;
    auto position = subject->GetWorldPos();
    fprintf(stderr, "Player %u %u %.5f %.5f %.5f\n", frame, elapsed, position.x, position.y, position.z);
    if (!car || car->GetType() != ACTOR_CAR) return;
    for (auto *actor : act_mission->GetActors()) {
        if (!actor || actor->GetType() != ACTOR_CAR || !actor->GetFrame()) continue;
        auto *other = static_cast<C_car *>(actor);
        auto pos = other->GetFrame()->GetWorldPos();
        float distance = (pos - position).Magnitude();
        if (distance > 30) continue;
        unsigned skids = 0;
        for (int j = 0; j < other->num_wheels; ++j)
            if (other->wheels[j]->flags & WHEELF_SKIDDING) ++skids;
        fprintf(stderr, "Car %u %s %.5f %.5f %.5f %.5f %.5f %u %d\n", frame,
            other->GetFrame()->GetName(), pos.x, pos.y, pos.z, distance, other->speed, skids, int(other->body_hit));
    }
}
