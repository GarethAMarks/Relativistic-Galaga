#include "Renderer.h"
#include "Assets.h"
#include "sim/Powerup.h"
#include "sim/Explosion.h"
#include "sim/MuzzleFlash.h"
#include "sim/HitEffect.h"
#include "ColorRemap.h"
#include "DrawUtil.h"
#include "relativity/Lorentz.h"
#include "relativity/Doppler.h"
#include "sim/Arena.h"
#include <raylib.h>
#include <rlgl.h>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace render;

static float easeOut(float t) { t = std::clamp(t, 0.0f, 1.0f); return 1.0f - (1.0f - t) * (1.0f - t); }

// ---- Per-type sprite/colour tables -----------------------------------------

static const Texture2D& enemyTexture(EnemyKind k, const Assets& a) {
    switch (k) {
        case EnemyKind::Drone:   return a.drone;
        case EnemyKind::Fighter: return a.fighter;
        case EnemyKind::Heavy:   return a.heavy;
        default:                 return a.enemy;
    }
}

// Base tint for each enemy type.  This multiplies the sprite and is the colour
// that gets Doppler hue-shifted in Lorentzian mode.
static Color enemyBaseColor(EnemyKind k) {
    switch (k) {
        case EnemyKind::Fighter: return Color{255, 180, 140, 255};
        case EnemyKind::Heavy:   return Color{192, 140, 255, 255};
        default:                 return SKYBLUE;
    }
}

static const Texture2D& powerupTexture(PowerupKind k, const Assets& a) {
    switch (k) {
        case PowerupKind::Boost: return a.powerupBoost;
        case PowerupKind::Heal:  return a.powerupHeal;
        default:                 return a.powerupTwin;
    }
}

// Half-extents for a powerup sprite: longest side = 2*RADIUS, aspect preserved.
static void powerupExtents(const Texture2D& tex, float& hw, float& hh) {
    hw = hh = Powerup::RADIUS;
    if (tex.id > 0) {
        float m = (float)std::max(tex.width, tex.height);
        hw = Powerup::RADIUS * tex.width  / m;
        hh = Powerup::RADIUS * tex.height / m;
    }
}

static const Color ENEMY_HIT_FX_COLOR  = {255, 235, 140, 255};  // player-bolt yellow
static const Color PLAYER_HIT_FX_COLOR = {255,  90,  50, 255};

// ---- Bolts -----------------------------------------------------------------
// Base (un-shifted) glow colours; Lorentzian mode Doppler-shifts these.
static const Color PLAYER_BOLT_COLOR = YELLOW;
static const Color ENEMY_BOLT_COLOR  = ORANGE;
static const Color HEAVY_BOLT_COLOR  = Color{255, 50, 40, 255};

// Draws a glowing laser bolt: a tinted (greyscale) laser sprite for the
// coloured glow, plus a narrower near-white core.  Drawn additively by the
// caller.  The sprite is longer than the hitbox; it is shifted back so its
// bright head sits at the front of the hitbox and the tail trails behind.
// `viewVel` is the bolt's velocity in the frame being drawn (the ship's frame),
// which sets the direction the streak points.
static void drawBolt(const Bolt& b, Vec2 centre, Vec2 viewVel, Color glowCol, bool isPlayer,
                     const Assets& a, const BoostFrame* boost) {
    const Texture2D& tex = isPlayer ? a.boltPlayer : (b.big ? a.boltHeavy : a.boltEnemy);
    float hw = isPlayer ? 3.5f  : (b.big ? 7.0f  : 3.5f);
    float hh = isPlayer ? 17.0f : (b.big ? 16.0f : 11.0f);

    float speed = viewVel.length();
    Vec2  dir   = speed > 1e-3f ? viewVel / speed : Vec2{0.0f, isPlayer ? -1.0f : 1.0f};
    float ang   = headingAngle(dir);
    Vec2  c     = centre - shapeOffset(dir * std::max(0.0f, hh - b.hh), boost);

    drawSpriteQuad(tex, c, hw, hh, ang, boost, glowCol);
    drawSpriteQuad(tex, c, hw * 0.45f, hh * 0.92f, ang, boost,
                   lerpColor(glowCol, WHITE, 0.6f));
}

// ---- Explosions ------------------------------------------------------------

// Cheap deterministic hash → [0,1), so each explosion's sparks are stable.
static float hash01(unsigned seed, unsigned i) {
    unsigned h = seed * 747796405u + i * 2891336453u + 1u;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
    return (h & 0xFFFFFF) / 16777216.0f;
}

// Layered explosion: star-burst flash, fireball glow, shockwave ring, sparks.
// All layers go through drawSpriteQuad, so in Lorentzian mode the whole thing
// is contracted exactly like a sprite.  `D` Doppler-shifts every colour.
// Drawn additively by the caller.
static void drawExplosionAt(const Explosion& ex, Vec2 screenPos,
                            const BoostFrame* boost, float D, const Assets& a) {
    float T = std::clamp(ex.age / Explosion::DURATION, 0.0f, 1.0f);
    float R = Explosion::MAX_RADIUS * ex.scale;
    auto  shift = [D](Color c) { return render::hueShiftFromDoppler(c, D); };

    // Fireball: hot yellow → orange → deep red as it cools and fades.
    {
        Color hot  = Color{255, 220, 120, 255};
        Color warm = Color{255, 110,  30, 255};
        Color cool = Color{170,  30,  20, 255};
        Color col  = (T < 0.4f) ? lerpColor(hot, warm, T / 0.4f)
                                : lerpColor(warm, cool, (T - 0.4f) / 0.6f);
        float size = R * (0.35f + 0.55f * easeOut(T * 1.4f));
        float alpha = std::pow(1.0f - T, 1.8f);
        drawSpriteQuad(a.glow, screenPos, size, size, 0.0f, boost,
                       withAlpha(shift(col), alpha));
        // White-hot centre early on.
        if (T < 0.45f)
            drawSpriteQuad(a.glow, screenPos, size * 0.5f, size * 0.5f, 0.0f, boost,
                           withAlpha(shift(Color{255, 250, 220, 255}), 1.0f - T / 0.45f));
    }

    // Shockwave ring.
    {
        float size  = R * (0.3f + 1.1f * easeOut(T));
        float alpha = 0.85f * std::pow(1.0f - T, 3.0f);
        drawSpriteQuad(a.ring, screenPos, size, size, 0.0f, boost,
                       withAlpha(shift(Color{255, 170, 90, 255}), alpha));
    }

    // Star-burst flash in the first quarter.
    if (T < 0.25f) {
        float tf   = T / 0.25f;
        float size = R * 0.8f * (0.5f + 0.5f * tf);
        float rot  = hash01(ex.seed, 999) * 6.2831853f;
        drawSpriteQuad(a.fxFlash, screenPos, size, size, rot, boost,
                       withAlpha(shift(Color{255, 245, 200, 255}), 1.0f - tf));
    }

    // Sparks: short streaks flying outward and decelerating.
    int n = 8 + (int)(4.0f * ex.scale);
    for (int i = 0; i < n; ++i) {
        float th    = hash01(ex.seed, 2 * i) * 6.2831853f;
        float reach = R * (1.0f + 1.2f * hash01(ex.seed, 2 * i + 1));
        float life  = 0.55f + 0.45f * hash01(ex.seed, 100 + i);  // fraction of DURATION
        float ts    = T / life;
        if (ts >= 1.0f) continue;
        Vec2  dir   = { std::cos(th), std::sin(th) };
        Vec2  p     = screenPos + shapeOffset(dir * (reach * easeOut(ts)), boost);
        float len   = 6.0f * (1.0f - ts) + 1.5f;
        drawSpriteQuad(a.boltEnemy, p, 2.0f, len, headingAngle(dir), boost,
                       withAlpha(shift(Color{255, 200, 110, 255}), 1.0f - ts));
    }
}

// ---- Muzzle flash ----------------------------------------------------------

// Soft glow puff at the gun, contracted in Lorentzian mode.  Drawn additively.
static void drawMuzzleFlashAt(const MuzzleFlash& f, Vec2 screenPos,
                              const Assets& a, const BoostFrame* boost) {
    float t = std::clamp(f.age / MuzzleFlash::DURATION, 0.0f, 1.0f);
    float s = 1.0f + 0.6f * t;
    drawSpriteQuad(a.glow, screenPos, MuzzleFlash::RADIUS_H * 2.0f * s,
                   MuzzleFlash::RADIUS_V * 1.6f * s, 0.0f, boost,
                   withAlpha(f.color, 1.0f - t));
    drawSpriteQuad(a.glow, screenPos, MuzzleFlash::RADIUS_H * 0.8f,
                   MuzzleFlash::RADIUS_V * 0.7f, 0.0f, boost,
                   withAlpha(WHITE, 0.8f * (1.0f - t)));
}

// ---- Hit effect draw helper ------------------------------------------------

// A burst sprite that pops outward and fades, plus a bright core.
static void drawHitEffectAt(const HitEffect& h, Vec2 screenPos, Color base,
                            const Texture2D& tex, const Assets& a,
                            const BoostFrame* boost) {
    float t     = std::clamp(h.age / HitEffect::DURATION, 0.0f, 1.0f);
    float size  = (h.onPlayer ? HitEffect::SIZE_PLAYER : HitEffect::SIZE_ENEMY)
                * (0.45f + 0.75f * easeOut(t));
    float rot   = (h.rotation + 90.0f * t) * DEG2RAD;

    drawSpriteQuad(tex, screenPos, size, size, rot, boost, withAlpha(base, 1.0f - t * t));
    if (t < 0.5f)   // white-hot core
        drawSpriteQuad(a.glow, screenPos, size * 0.6f, size * 0.6f, 0.0f, boost,
                       withAlpha(WHITE, 0.9f * (1.0f - 2.0f * t)));
}

// ---- Background scenery: asteroid belts and planets ----------------------------
// Generated procedurally in tiles so it extends indefinitely; each tile's
// contents are a deterministic function of its index, so nothing is stored.
// `place(labPos, labVel, screenPos&, doppler&)` maps a lab-frame point moving
// at labVel (position valid at the current lab time) to the screen.

namespace {

// ---- Asteroid belts ----

struct Asteroid { Vec2 pos; int sprite; float radius; float rot; };

constexpr float BELT_TILE        = 400.0f;   // lab px per tile
constexpr int   ROCKS_PER_TILE   = 24;
const Color     ASTEROID_COLOR   = { 255, 225, 195, 255 };   // Doppler base tint

// side: 0 = left belt, 1 = right belt.  pos.y is in the belt's own (drifting)
// coordinates; add ASTEROID_DRIFT * t for the lab position.
Asteroid makeAsteroid(int side, int tile, int i) {
    unsigned seed = (unsigned)(tile * 2 + side) * 2654435761u + 12345u;
    float u = hash01(seed, 4 * i), v = hash01(seed, 4 * i + 1);
    float s = hash01(seed, 4 * i + 2), w = hash01(seed, 4 * i + 3);
    Asteroid a;
    // Size class: big / medium / small / tiny.
    if      (s < 0.35f) { a.sprite = (int)(w * 4) % 4;     a.radius = 26.0f + 14.0f * w; }
    else if (s < 0.65f) { a.sprite = 4 + (int)(w * 2) % 2; a.radius = 13.0f + 5.0f * w;  }
    else if (s < 0.85f) { a.sprite = 6 + (int)(w * 2) % 2; a.radius = 8.0f + 4.0f * w;   }
    else                { a.sprite = 8;                     a.radius = 5.0f + 2.0f * w;   }
    // Across the belt: from its outer edge to a ragged inner edge (rocks may
    // overhang the edge by a third of their radius).
    float inner = (side == 0) ? arena::LEFT : arena::RIGHT;
    float depth = a.radius * 0.66f + u * (arena::BELT_THICKNESS - a.radius * 0.66f);
    a.pos = { side == 0 ? inner - depth : inner + depth, (tile + v) * BELT_TILE };
    a.rot = hash01(seed, 9000 + i) * 6.2831853f;
    return a;
}

bool offScreen(Vec2 sp, float margin) {
    return sp.x < -margin || sp.x > arena::SCREEN_W + margin ||
           sp.y < -margin || sp.y > arena::SCREEN_H + margin;
}

template <typename Place>
void drawBelts(const Assets& assets, Vec2 shipPos, float t_lab, const BoostFrame* boost,
               Place place) {
    const Vec2  drift = { 0.0f, arena::ASTEROID_DRIFT };
    const float shift = arena::ASTEROID_DRIFT * t_lab;   // belt coords -> lab y
    // Lab y range that can be on screen (generous: covers the contracted view).
    float y0 = shipPos.y - 3.5f * arena::SCREEN_H;
    float y1 = shipPos.y + 3.5f * (arena::SCREEN_H - arena::SHIP_SCREEN.y) + 200.0f;
    int   t0 = (int)std::floor((y0 - shift) / BELT_TILE);
    int   t1 = (int)std::floor((y1 - shift) / BELT_TILE);

    for (int side = 0; side < 2; ++side)
        for (int t = t0; t <= t1; ++t)
            for (int i = 0; i < ROCKS_PER_TILE; ++i) {
                Asteroid a = makeAsteroid(side, t, i);
                Vec2  sp;
                float D;
                place(Vec2{ a.pos.x, a.pos.y + shift }, drift, sp, D);
                if (offScreen(sp, 60.0f)) continue;
                const Texture2D& tex = assets.asteroids[a.sprite];
                float hw = a.radius, hh = a.radius;
                if (tex.id > 0) {
                    float m = (float)std::max(tex.width, tex.height);
                    hw = a.radius * tex.width / m;
                    hh = a.radius * tex.height / m;
                }
                drawSpriteQuad(tex, sp, hw, hh, a.rot, boost,
                               hueShiftFromDoppler(ASTEROID_COLOR, D));
            }
}

// ---- Planets ----
// Sparse landmarks.  Sizes span a wide range (log-uniform, so small and huge
// planets are equally common per factor of size).  To fake depth, each planet
// drifts slowly down the screen (in the lab frame, the ship's initial rest
// frame) at a speed roughly proportional to its size, so big planets read as
// near and small ones as far away.
//
// Implementation: sizes are split into PLANET_LAYERS bands; each band drifts
// at one speed and has its own tile grid (at most one planet per tile) in its
// drifting coordinates, so planets within a band never move relative to each
// other and the overlap rejection (larger one wins) stays valid.  Planets in
// different bands pass over one another, nearer (bigger, faster) on top.
// Bigger planets are also dimmer, so they stay in the background of the
// gameplay objects.

constexpr int   PLANET_LAYERS = 8;
// Tile per band; scaled so the overall density matches one planet chance per
// 480 px square.
const     float PLANET_TILE   = 480.0f * std::sqrt((float)PLANET_LAYERS);
constexpr float PLANET_CHANCE = 0.7f;
const Color PLANET_PALETTE[] = {
    { 235, 150,  95, 255 },   // rust
    { 110, 165, 255, 255 },   // ocean blue
    { 150, 225, 140, 255 },   // green
    { 235, 205, 135, 255 },   // sand
    { 195, 140, 235, 255 },   // violet
    { 120, 220, 220, 255 },   // teal
};
constexpr int   PALETTE_N        = (int)(sizeof(PLANET_PALETTE) / sizeof(PLANET_PALETTE[0]));
constexpr float SHIP_LENGTH      = 52.0f;   // px, the ship as drawn
constexpr float PLANET_MIN_SIZE  = 0.25f;   // planet diameter, in ship-lengths
constexpr float PLANET_MAX_SIZE  = 10.0f;
constexpr float PLANET_DRIFT     = 3.0f;    // drift speed, px/s per ship-length of diameter
constexpr float PLANET_DIM_SMALL = 0.75f;   // brightness of the smallest planets ...
constexpr float PLANET_DIM_LARGE = 0.45f;   // ... and of the largest
constexpr float RING_EXTENT      = 1.95f;   // ringed planets' half-width, in radii
constexpr float PLANET_MAX_EXTENT = 0.5f * PLANET_MAX_SIZE * SHIP_LENGTH * RING_EXTENT;

// Diameter in ship-lengths for a size fraction in [0, 1] (log-uniform).
float planetSize(float frac) {
    return PLANET_MIN_SIZE * std::pow(PLANET_MAX_SIZE / PLANET_MIN_SIZE, frac);
}

// Drift speed of a band: proportional to the size at the band's middle.
float layerDrift(int layer) {
    return PLANET_DRIFT * planetSize((layer + 0.5f) / PLANET_LAYERS);
}

// pos.y is in the band's own drifting coordinates; add layerDrift * t for lab y.
struct Planet { Vec2 pos; float radius; float extent; float sizeFrac; float rot;
                int variant; Color color; };

bool rawPlanet(int layer, int tx, int ty, Planet& p) {
    unsigned seed = (unsigned)tx * 73856093u ^ (unsigned)ty * 19349663u ^
                    (unsigned)(layer + 1) * 83492791u ^ 0x9e3779b9u;
    if (hash01(seed, 0) > PLANET_CHANCE) return false;
    p.sizeFrac = (layer + hash01(seed, 1)) / PLANET_LAYERS;
    p.radius   = 0.5f * planetSize(p.sizeFrac) * SHIP_LENGTH;
    p.variant  = (int)(hash01(seed, 5) * Assets::PLANET_COUNT) % Assets::PLANET_COUNT;
    p.extent   = p.radius * (p.variant == 3 ? RING_EXTENT : 1.0f);
    p.pos      = { (tx + hash01(seed, 3)) * PLANET_TILE, (ty + hash01(seed, 4)) * PLANET_TILE };
    p.rot      = (hash01(seed, 6) - 0.5f) * 0.8f;                     // modest tilt
    p.color    = PLANET_PALETTE[(int)(hash01(seed, 7) * PALETTE_N) % PALETTE_N];
    return true;
}

// A planet survives unless it overlaps a larger neighbour in its own band
// (ties: lower tile wins).
bool makePlanet(int layer, int tx, int ty, Planet& p) {
    if (!rawPlanet(layer, tx, ty, p)) return false;
    const int reach = (int)std::ceil(2.0f * PLANET_MAX_EXTENT / PLANET_TILE);
    for (int dy = -reach; dy <= reach; ++dy)
        for (int dx = -reach; dx <= reach; ++dx) {
            if (dx == 0 && dy == 0) continue;
            Planet q;
            if (!rawPlanet(layer, tx + dx, ty + dy, q)) continue;
            if ((q.pos - p.pos).length() > p.extent + q.extent + 20.0f) continue;
            if (q.radius > p.radius || (q.radius == p.radius && (dy < 0 || (dy == 0 && dx < 0))))
                return false;
        }
    return true;
}

template <typename Place>
void drawPlanets(const Assets& assets, Vec2 shipPos, float t_lab, const BoostFrame* boost,
                 Place place) {
    // Lab region that can be on screen (generous: covers the contracted view,
    // plus the largest planet's extent).
    float x0 = shipPos.x - 3.2f * arena::SCREEN_W - PLANET_MAX_EXTENT;
    float x1 = shipPos.x + 3.2f * arena::SCREEN_W + PLANET_MAX_EXTENT;
    float y0 = shipPos.y - 3.5f * arena::SCREEN_H - PLANET_MAX_EXTENT;
    float y1 = shipPos.y + 3.5f * (arena::SCREEN_H - arena::SHIP_SCREEN.y) + 200.0f + PLANET_MAX_EXTENT;
    int tx0 = (int)std::floor(x0 / PLANET_TILE), tx1 = (int)std::floor(x1 / PLANET_TILE);

    struct Visible { Planet p; Vec2 sp; float D; };
    std::vector<Visible> vis;
    for (int layer = 0; layer < PLANET_LAYERS; ++layer) {
        const float speed = layerDrift(layer);
        const float shift = speed * t_lab;                 // band coords -> lab y
        int ty0 = (int)std::floor((y0 - shift) / PLANET_TILE);
        int ty1 = (int)std::floor((y1 - shift) / PLANET_TILE);
        for (int ty = ty0; ty <= ty1; ++ty)
            for (int tx = tx0; tx <= tx1; ++tx) {
                Planet p;
                if (!rawPlanet(layer, tx, ty, p)) continue;  // cheap reject first
                Vec2  sp;
                float D;
                place(Vec2{ p.pos.x, p.pos.y + shift }, Vec2{ 0.0f, speed }, sp, D);
                if (offScreen(sp, p.extent + 10.0f)) continue;
                if (!makePlanet(layer, tx, ty, p)) continue; // overlap check only when visible
                vis.push_back({ p, sp, D });
            }
    }
    // Smallest (furthest, slowest) first, so nearer planets draw over them.
    std::sort(vis.begin(), vis.end(),
              [](const Visible& a, const Visible& b) { return a.p.radius < b.p.radius; });

    for (const Visible& v : vis) {
        const Planet& p = v.p;
        const Texture2D& tex = assets.planets[p.variant];
        float scale = p.radius / Assets::PLANET_TEX_RADIUS;
        float hw = 0.5f * tex.width * scale, hh = 0.5f * tex.height * scale;
        if (tex.id == 0) { hw = hh = p.radius; }
        float dim = PLANET_DIM_SMALL + (PLANET_DIM_LARGE - PLANET_DIM_SMALL) * p.sizeFrac;
        Color col = hueShiftFromDoppler(p.color, v.D);
        col = { (unsigned char)(col.r * dim), (unsigned char)(col.g * dim),
                (unsigned char)(col.b * dim), 255 };
        drawSpriteQuad(tex, v.sp, hw, hh, p.rot, boost, col);
    }
}

// Planets (furthest back), then the asteroid belts.
template <typename Place>
void drawScenery(const Assets& assets, Vec2 shipPos, float t_lab, const BoostFrame* boost,
                 Place place) {
    drawPlanets(assets, shipPos, t_lab, boost, place);
    drawBelts(assets, shipPos, t_lab, boost, place);
}

} // namespace

// ---- Newtonian draw --------------------------------------------------------
// The ship's (Galilean) frame: everything is drawn at its lab position
// relative to the ship, which is pinned at arena::SHIP_SCREEN.

static void drawNewtonian(const Simulation& sim, const Assets& assets) {
    const Vec2 shipPos = sim.ship().pos;
    const Vec2 shipVel = sim.ship().vel;
    auto S = [&](Vec2 p) { return arena::SHIP_SCREEN + (p - shipPos); };

    drawScenery(assets, shipPos, sim.labTime(), nullptr,
                [&](Vec2 p, Vec2, Vec2& out, float& D) { out = S(p); D = 1.0f; });

    for (const auto& e : sim.enemies()) {
        if (!e.alive) continue;
        drawSpriteQuad(assets.enemy, S(e.pos), Enemy::HW, Enemy::HH, 0.0f, nullptr, SKYBLUE);
    }
    for (const auto& ep : sim.hostiles()) {
        const Enemy& e = *ep;
        if (!e.alive) continue;
        Color col = enemyBaseColor(e.kind());
        if (e.hitFlash > 0.0f) col = lerpColor(col, WHITE, 0.8f);
        drawSpriteQuad(enemyTexture(e.kind(), assets), S(e.pos),
                       e.halfW(), e.halfH(), 0.0f, nullptr, col);
    }
    for (const auto& p : sim.powerups()) {
        if (!p->alive) continue;
        const Texture2D& tex = powerupTexture(p->kind(), assets);
        float hw, hh;
        powerupExtents(tex, hw, hh);
        drawSpriteQuad(tex, S(p->pos), hw, hh, 0.0f, nullptr, p->color());
    }

    BeginBlendMode(BLEND_ADDITIVE);
    for (const auto& b : sim.bolts()) {
        if (!b.alive) continue;
        drawBolt(b, S(b.pos), b.vel - shipVel, PLAYER_BOLT_COLOR, true, assets, nullptr);
    }
    for (const auto& b : sim.enemyBolts()) {
        if (!b.alive) continue;
        drawBolt(b, S(b.pos), b.vel - shipVel, b.big ? HEAVY_BOLT_COLOR : ENEMY_BOLT_COLOR,
                 false, assets, nullptr);
    }
    for (const auto& ex : sim.explosions()) {
        if (!ex.alive) continue;
        drawExplosionAt(ex, S(ex.pos), nullptr, 1.0f, assets);
    }
    for (const auto& f : sim.muzzleFlashes()) {
        if (!f.alive) continue;
        drawMuzzleFlashAt(f, S(f.pos), assets, nullptr);
    }
    for (const auto& h : sim.hitEffects()) {
        if (!h.alive) continue;
        Vec2 at = h.onPlayer ? arena::SHIP_SCREEN + h.offset : S(h.pos);
        drawHitEffectAt(h, at,
                        h.onPlayer ? PLAYER_HIT_FX_COLOR : ENEMY_HIT_FX_COLOR,
                        h.onPlayer ? assets.fxHitPlayer : assets.fxHitEnemy,
                        assets, nullptr);
    }
    EndBlendMode();
}

// ---- Lorentzian draw -------------------------------------------------------
// The ship's instantaneous rest frame: every object is placed where it is at
// the ship's current time t' (relativity of simultaneity), Lorentz-contracted,
// and Doppler-tinted.  The ship is at rest at arena::SHIP_SCREEN.

// Ship-frame position of a uniformly-moving object (closed-form Eq. 9).
static Vec2 transformedPos(Vec2 r0, Vec2 vel, float t0,
                            float tPrime, const BoostFrame& boost) {
    float ti = relativity::solveSimultaneousLabTime(r0, vel, t0, tPrime, boost);
    Vec2  ri = r0 + vel * (ti - t0);
    return relativity::toShipFrame({ri, ti}, boost).r;
}

// Ship-frame position of an enemy on an arbitrary lab trajectory r(t).
// Start from the uniform-motion solution, then refine with Newton iterations on
//   f(t) = gamma * (t - v.r(t)/c^2) - t' = 0,   f'(t) = gamma * (1 - v.u(t)/c^2).
// For uniform motion the first guess is exact and the loop is a no-op.
static Vec2 transformedEnemyPos(const Enemy& e, float t_lab, float tPrime,
                                 const BoostFrame& boost) {
    float c2 = boost.c * boost.c;
    float ti = relativity::solveSimultaneousLabTime(e.pos, e.vel, t_lab, tPrime, boost);
    for (int k = 0; k < 3; ++k) {
        Vec2  r  = e.posAt(ti);
        Vec2  u  = e.velAt(ti);
        float f  = boost.gamma * (ti - boost.v.dot(r) / c2) - tPrime;
        float fp = boost.gamma * (1.0f - boost.v.dot(u) / c2);
        if (std::fabs(fp) < 1e-6f) break;
        float step = f / fp;
        ti -= step;
        if (std::fabs(step) < 1e-6f) break;
    }
    return relativity::toShipFrame({e.posAt(ti), ti}, boost).r;
}

static void drawLorentzian(const Simulation& sim, const BoostFrame& boost,
                            const Assets& assets) {
    float t_lab   = sim.labTime();
    Vec2  shipPos = sim.ship().pos;

    auto  shipEvent    = relativity::toShipFrame({shipPos, t_lab}, boost);
    float t_prime      = shipEvent.t;
    Vec2  r_ship_prime = shipEvent.r;

    // Screen position = ship's screen position + ship-frame offset from the ship.
    Vec2 anchor = arena::SHIP_SCREEN - r_ship_prime;

    // Doppler factor for a lab-frame source seen at ship-frame position r_prime.
    auto dopplerAt = [&](Vec2 r_prime) {
        Vec2  to  = r_prime - r_ship_prime;
        float len = to.length();
        float cosTheta = len > 1.0f ? boost.n.dot(to / len) : 0.0f;
        return relativity::dopplerFactor(cosTheta, boost);
    };

    drawScenery(assets, shipPos, t_lab, &boost, [&](Vec2 p, Vec2 vel, Vec2& out, float& D) {
        Vec2 r_prime = transformedPos(p, vel, t_lab, t_prime, boost);
        out = anchor + r_prime;
        D   = dopplerAt(r_prime);
    });

    // ----- Formation enemies -----
    for (const auto& e : sim.enemies()) {
        if (!e.alive) continue;
        Vec2 r_prime = transformedPos(e.pos, e.vel, t_lab, t_prime, boost);
        Color col    = render::hueShiftFromDoppler(SKYBLUE, dopplerAt(r_prime));
        drawSpriteQuad(assets.enemy, anchor + r_prime, Enemy::HW, Enemy::HH,
                       0.0f, &boost, col);
    }

    // ----- Drones, fighters, heavies -----
    for (const auto& ep : sim.hostiles()) {
        const Enemy& e = *ep;
        if (!e.alive) continue;
        Vec2  r_prime = transformedEnemyPos(e, t_lab, t_prime, boost);
        Color col     = render::hueShiftFromDoppler(enemyBaseColor(e.kind()),
                                                    dopplerAt(r_prime));
        if (e.hitFlash > 0.0f) col = lerpColor(col, WHITE, 0.8f);
        drawSpriteQuad(enemyTexture(e.kind(), assets), anchor + r_prime,
                       e.halfW(), e.halfH(), 0.0f, &boost, col);
    }

    // ----- Powerups -----
    for (const auto& p : sim.powerups()) {
        if (!p->alive) continue;
        Vec2  r_prime = transformedPos(p->pos, p->vel, t_lab, t_prime, boost);
        Color col     = render::hueShiftFromDoppler(p->color(), dopplerAt(r_prime));
        const Texture2D& tex = powerupTexture(p->kind(), assets);
        float hw, hh;
        powerupExtents(tex, hw, hh);
        drawSpriteQuad(tex, anchor + r_prime, hw, hh, 0.0f, &boost, col);
    }

    BeginBlendMode(BLEND_ADDITIVE);

    // ----- Player bolts: transformed like everything else, so a bolt fired
    //       straight ahead travels straight ahead at c in the game window.
    //       Colour is the spawn-time cached Doppler tint. -----
    for (const auto& b : sim.bolts()) {
        if (!b.alive) continue;
        Vec2  r_prime = transformedPos(b.pos, b.vel, t_lab, t_prime, boost);
        Color col     = render::hueShiftFromDoppler(PLAYER_BOLT_COLOR, b.doppler);
        drawBolt(b, anchor + r_prime, relativity::velocityToShip(b.vel, boost),
                 col, true, assets, &boost);
    }

    // ----- Enemy bolts -----
    for (const auto& b : sim.enemyBolts()) {
        if (!b.alive) continue;
        Vec2  r_prime = transformedPos(b.pos, b.vel, t_lab, t_prime, boost);
        Color col     = render::hueShiftFromDoppler(
                            b.big ? HEAVY_BOLT_COLOR : ENEMY_BOLT_COLOR, dopplerAt(r_prime));
        drawBolt(b, anchor + r_prime, relativity::velocityToShip(b.vel, boost),
                 col, false, assets, &boost);
    }

    // ----- Explosions (stationary in lab frame: contracted + Doppler-shifted) -----
    for (const auto& ex : sim.explosions()) {
        if (!ex.alive) continue;
        Vec2 r_prime = transformedPos(ex.pos, {0.0f, 0.0f}, 0.0f, t_prime, boost);
        drawExplosionAt(ex, anchor + r_prime, &boost, dopplerAt(r_prime), assets);
    }

    // ----- Muzzle flashes (move with whatever fired them) -----
    for (const auto& f : sim.muzzleFlashes()) {
        if (!f.alive) continue;
        Vec2 r_prime = transformedPos(f.pos, f.vel, t_lab, t_prime, boost);
        drawMuzzleFlashAt(f, anchor + r_prime, assets, &boost);
    }

    // ----- Hit effects -----
    // On enemies: ride with the enemy that was hit (transformed, contracted,
    // Doppler-tinted like the enemy).  On the player: ride with the ship, which
    // is the observer, so drawn at rest and unshifted.
    for (const auto& h : sim.hitEffects()) {
        if (!h.alive) continue;
        if (h.onPlayer) {
            drawHitEffectAt(h, arena::SHIP_SCREEN + h.offset, PLAYER_HIT_FX_COLOR,
                            assets.fxHitPlayer, assets, nullptr);
        } else {
            Vec2  r_prime = transformedPos(h.pos, h.vel, t_lab, t_prime, boost);
            Color col     = render::hueShiftFromDoppler(ENEMY_HIT_FX_COLOR,
                                                        dopplerAt(r_prime));
            drawHitEffectAt(h, anchor + r_prime, col, assets.fxHitEnemy,
                            assets, &boost);
        }
    }

    EndBlendMode();
}

// ---- Public entry point ----------------------------------------------------

void Renderer::draw(const Simulation& sim,
                    const BoostFrame& boost,
                    bool lorentzianMode,
                    float c_game,
                    const Assets& assets) const {
    (void)c_game;

    if (!lorentzianMode) {
        drawNewtonian(sim, assets);
    } else {
        drawLorentzian(sim, boost, assets);
    }

    // Ship sprite: 26 px wide × 52 px tall, nose at top, always at rest at
    // SHIP_SCREEN.  Blinks red after a hit.
    Color shipTint = WHITE;
    float hitT = sim.playerHitTimer();
    if (hitT > 0.0f && (int)(hitT * 20.0f) % 2 == 0)
        shipTint = Color{255, 80, 80, 255};

    const Vec2 sp = arena::SHIP_SCREEN;
    if (sim.isGameOver()) {
        // Ship destroyed — only the explosion remains.
    } else if (assets.ship.id > 0) {
        Rectangle src = { 0, 0, (float)assets.ship.width, (float)assets.ship.height };
        Rectangle dst = { sp.x - 13.0f, sp.y - 35.0f, 26.0f, 52.0f };
        DrawTexturePro(assets.ship, src, dst, { 0, 0 }, 0.0f, shipTint);
    } else {
        Vector2 apex   = { sp.x,          sp.y - 35.0f };
        Vector2 bLeft  = { sp.x - 13.0f,  sp.y + 17.0f };
        Vector2 bRight = { sp.x + 13.0f,  sp.y + 17.0f };
        DrawTriangle(apex, bLeft, bRight, shipTint);
        DrawRectangle((int)(sp.x - 4), (int)(sp.y + 17), 8, 4, ORANGE);
    }

    // Brief red vignette at the screen edges when the hull is hit.
    if (hitT > 0.0f) {
        float a = 0.45f * hitT / Simulation::PLAYER_HIT_FLASH;
        Color edge = ColorAlpha(RED, a);
        Color none = ColorAlpha(RED, 0.0f);
        const int w = 800, h = 600, d = 36;
        DrawRectangleGradientV(0, 0,     w, d, edge, none);
        DrawRectangleGradientV(0, h - d, w, d, none, edge);
        DrawRectangleGradientH(0, 0,     d, h, edge, none);
        DrawRectangleGradientH(w - d, 0, d, h, none, edge);
    }
}
