#include "Powerup.h"

Powerup::Powerup(Vec2 spawnPos) : pos(spawnPos) {}

void Powerup::tick(float dt) {
    if (!alive) return;
    pos.y += SPEED * dt;
}
