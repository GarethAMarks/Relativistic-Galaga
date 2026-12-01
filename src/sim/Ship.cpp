#include "Ship.h"
#include "Arena.h"
#include <raylib.h>
#include <cmath>
#include <algorithm>

// Returns the applied force per unit mass for one axis.
// Provides friction (opposing vel) when no key is held, clamped so it can't
// overshoot zero in a single timestep.
static float axisForce(float v, bool posKey, bool negKey, float a0, float dt) {
    if (posKey && !negKey) return  a0;
    if (negKey && !posKey) return -a0;
    float friction = std::min(a0, std::abs(v) / dt);
    if (v > 0.0f) return -friction;
    if (v < 0.0f) return  friction;
    return 0.0f;
}

// Largest speed allowed towards a boundary when `dist` from it, for a braking
// zone of width `zone`: v = vmax * sqrt(dist / zone).  This is the profile of
// a constant deceleration (vmax^2 / 2 zone), so the ship slows rapidly but
// continuously and comes to rest exactly at the boundary.
static float brakeLimit(float dist, float zone, float vmax) {
    return vmax * std::sqrt(std::clamp(dist / zone, 0.0f, 1.0f));
}

// Clamp one velocity component so the ship can't run past [lo, hi].
static float brakeAxis(float v, float p, float lo, float hi, float zone, float vmax) {
    if (v < 0.0f) return std::max(v, -brakeLimit(p - lo, zone, vmax));
    if (v > 0.0f) return std::min(v,  brakeLimit(hi - p, zone, vmax));
    return v;
}

void Ship::update(float dt, float c_game) {
    float vmax   = c_game * std::sqrt(1.0f - 1.0f / (gammaMax * gammaMax));
    float accel0 = vmax / timeToMax;

    float speed = vel.length();
    float gamma = (speed > 1e-6f)
                ? 1.0f / std::sqrt(1.0f - (speed / c_game) * (speed / c_game))
                : 1.0f;

    Vec2 F = {
        axisForce(vel.x, IsKeyDown(KEY_RIGHT), IsKeyDown(KEY_LEFT), accel0, dt),
        axisForce(vel.y, IsKeyDown(KEY_DOWN),  IsKeyDown(KEY_UP),   accel0, dt)
    };

    // Relativistic equation of motion: dp/dt = F, p = γmv
    // → a = F/γ − (F·v)v / (γ²c²)
    // Longitudinal (along v) suppressed by 1/γ³, transverse by 1/γ.
    Vec2 a = F / gamma;
    if (speed > 1e-6f)
        a = a - vel * (F.dot(vel) / (gamma * gamma * c_game * c_game));

    vel = vel + a * dt;

    // Clamp total speed to vmax so diagonal motion can't exceed the gamma cap.
    float newSpeed = vel.length();
    if (newSpeed > vmax)
        vel = vel * (vmax / newSpeed);

    // Asteroid belts (x) and the vertical roaming range (y): brake smoothly
    // to rest at the boundary.  No damage, but no way through.
    vel.x = brakeAxis(vel.x, pos.x, arena::SHIP_MIN_X, arena::SHIP_MAX_X,
                      arena::BELT_BRAKE_ZONE, vmax);
    // Vertically there is only the floor below (no upper limit).
    if (vel.y > 0.0f) vel.y = std::min(vel.y, brakeLimit(floorY - pos.y, arena::Y_BRAKE_ZONE, vmax));

    pos = pos + vel * dt;

    // Guard against overshoot from a large timestep.
    if (pos.x < arena::SHIP_MIN_X) { pos.x = arena::SHIP_MIN_X; vel.x = std::max(vel.x, 0.0f); }
    if (pos.x > arena::SHIP_MAX_X) { pos.x = arena::SHIP_MAX_X; vel.x = std::min(vel.x, 0.0f); }
    if (pos.y > floorY) { pos.y = floorY; vel.y = std::min(vel.y, 0.0f); }

    // Climbing drags the floor up behind the ship, conserving the play height.
    floorY = std::min(floorY, pos.y + arena::PLAY_HEIGHT);
}

void Ship::reset() {
    pos = arena::SHIP_START;
    floorY = arena::FLOOR_START;
    vel = {0.0f, 0.0f};
}
