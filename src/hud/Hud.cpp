#include "Hud.h"
#include "sim/Simulation.h"
#include "sim/Powerups.h"
#include <raylib.h>
#include "sim/Arena.h"
#include <algorithm>

// Top-centre radar: the play area from belt to belt and from the spawn line
// (ahead of the ship) down to the floor, with the ship, the view window, and
// enemies and powerups.
static void drawRadar(const Simulation& sim) {
    const float x0 = 262.0f, w = 240.0f, y0 = 10.0f, h = 34.0f;
    const float labL = arena::LEFT  - arena::BELT_THICKNESS;
    const float labR = arena::RIGHT + arena::BELT_THICKNESS;
    const Vec2  ship = sim.ship().pos;
    // Vertical extent shown: from just above the spawn line to just below the floor.
    const float labTop = sim.spawnLineY() - 60.0f, labBot = sim.floorY() + 30.0f;
    auto rx = [&](float x) { return x0 + w * (x - labL) / (labR - labL); };
    auto ry = [&](float y) { return y0 + h * (y - labTop) / (labBot - labTop); };

    DrawRectangle((int)x0, (int)y0, (int)w, (int)h, Color{ 8, 12, 26, 200 });
    Color belt = { 110, 80, 60, 200 };
    DrawRectangle((int)rx(labL), (int)y0, (int)(rx(arena::LEFT) - rx(labL)), (int)h, belt);
    DrawRectangle((int)rx(arena::RIGHT), (int)y0, (int)(rx(labR) - rx(arena::RIGHT)), (int)h, belt);
    // Spawn line and floor.
    DrawLineEx({ rx(arena::LEFT), ry(sim.spawnLineY()) }, { rx(arena::RIGHT), ry(sim.spawnLineY()) },
               1.0f, Color{ 120, 60, 60, 255 });
    DrawLineEx({ rx(arena::LEFT), ry(sim.floorY()) }, { rx(arena::RIGHT), ry(sim.floorY()) },
               1.0f, Color{ 90, 100, 140, 255 });
    // The window's view around the ship (clipped to the radar).
    float vx0 = rx(ship.x - arena::SHIP_SCREEN.x), vx1 = rx(ship.x + arena::SCREEN_W - arena::SHIP_SCREEN.x);
    float vy0 = std::max(y0, ry(ship.y - arena::SHIP_SCREEN.y));
    float vy1 = std::min(y0 + h, ry(ship.y + arena::SCREEN_H - arena::SHIP_SCREEN.y));
    DrawRectangleLinesEx({ vx0, vy0, vx1 - vx0, vy1 - vy0 }, 1.0f, Color{ 90, 100, 140, 255 });

    for (const auto& e : sim.hostiles()) {
        if (!e->alive || e->pos.y < labTop || e->pos.y > labBot) continue;
        Color col = e->kind() == EnemyKind::Heavy   ? Color{ 192, 140, 255, 255 }
                  : e->kind() == EnemyKind::Fighter ? Color{ 255, 180, 140, 255 } : SKYBLUE;
        DrawRectangle((int)rx(e->pos.x) - 1, (int)ry(e->pos.y) - 1, 3, 3, col);
    }
    for (const auto& p : sim.powerups()) {
        if (!p->alive || p->pos.y < labTop || p->pos.y > labBot) continue;
        DrawCircle((int)rx(p->pos.x), (int)ry(p->pos.y), 2.0f, p->color());
    }
    float sx = rx(ship.x), sy = ry(ship.y);
    DrawTriangle({ sx, sy - 4.0f }, { sx - 3.0f, sy + 3.0f }, { sx + 3.0f, sy + 3.0f }, WHITE);
    DrawRectangleLinesEx({ x0, y0, w, h }, 1.0f, Color{ 70, 80, 120, 255 });
}

void Hud::draw(const Simulation& sim,
               const BoostFrame& boost,
               bool  lorentzianMode,
               float c_game) const {
    // ---- Top-left: boost state ----
    DrawText(TextFormat("beta:    %.4f", boost.beta),  10, 10, 18, GREEN);
    DrawText(TextFormat("gamma:   %.4f", boost.gamma), 10, 32, 18, GREEN);
    DrawText(TextFormat("gamma_max: %.3f", sim.ship().gammaMax), 10, 54, 16, DARKGREEN);
    DrawText(TextFormat("c_game:  %.0f px/s", c_game), 10, 74, 16, DARKGREEN);
    DrawText(TextFormat("Mode: %s", lorentzianMode ? "LORENTZIAN" : "Newtonian"),
             10, 94, 16, lorentzianMode ? YELLOW : SKYBLUE);

    drawRadar(sim);

    // ---- Top-right: dual clocks + threat ----
    DrawText("t_lab:",  530, 10, 18, WHITE);
    DrawText(TextFormat("%.3f s", sim.labTime()), 628, 10, 18, WHITE);
    DrawText("tau_ship:", 530, 32, 18, ORANGE);
    DrawText(TextFormat("%.3f s", sim.shipProperTime()), 628, 32, 18, ORANGE);
    DrawText(TextFormat("Threat level %d", sim.threatLevel()), 530, 56, 16, Color{255, 120, 120, 255});

    // Twin-cannon timer (counts down on the ship's own clock).
    float twin = sim.twinShotTime();
    if (twin > 0.0f) {
        DrawText(TextFormat("TWIN CANNONS %.1f s", twin), 530, 78, 16, YELLOW);
        float frac = std::clamp(twin / TwinShotPowerup::DURATION, 0.0f, 1.0f);
        DrawRectangle(530, 97, 200, 4, Color{60, 60, 20, 255});
        DrawRectangle(530, 97, (int)(200 * frac), 4, YELLOW);
        DrawText("(ship time)", 700, 80, 10, GRAY);
    }

    // ---- Bottom bar ----
    DrawRectangle(0, 578, 800, 22, ColorAlpha(BLACK, 0.7f));
    DrawText(TextFormat("Score: %d", sim.score()), 10, 581, 16, WHITE);
    DrawText("arrows: move  |  space: fire  |  [/]: c  |  M: music", 150, 581, 14, DARKGRAY);

    // Health: coloured squares (red = full, dark = lost)
    DrawText("HP", 698, 581, 14, RED);
    for (int i = 0; i < Simulation::PLAYER_MAX_HEALTH; ++i) {
        Color sq = (i < sim.health()) ? RED : Color{55, 20, 20, 255};
        DrawRectangle(722 + i * 18, 583, 12, 11, sq);
    }
}
