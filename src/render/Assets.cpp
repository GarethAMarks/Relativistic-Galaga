#include "Assets.h"
#include <raylib.h>
#include <algorithm>
#include <cmath>
#include <string>

#ifndef ASSETS_DIR
#define ASSETS_DIR "assets/"
#endif

static Texture2D tryLoad(const char* filename) {
    std::string path = std::string(ASSETS_DIR) + filename;
    if (FileExists(path.c_str()))
        return LoadTexture(path.c_str());
    return {};
}

// Load a sprite converted to (brightened) greyscale, keeping alpha, so that a
// draw-time tint fully determines its colour (used for Doppler-tinted effects).
static Texture2D tryLoadGrey(const char* filename) {
    std::string path = std::string(ASSETS_DIR) + filename;
    if (!FileExists(path.c_str())) return {};
    Image img = LoadImage(path.c_str());
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    auto* px = static_cast<unsigned char*>(img.data);
    for (int i = 0; i < img.width * img.height; ++i) {
        unsigned char* p = px + 4 * i;
        float l = 0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2];
        auto  g = static_cast<unsigned char>(std::min(255.0f, l * 1.3f));
        p[0] = p[1] = p[2] = g;
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    return tex;
}

// White texture whose alpha is a radial profile f(r), r in [0,1] from the centre.
template <typename F>
static Texture2D makeRadial(int size, F profile) {
    Image img = GenImageColor(size, size, BLANK);
    auto* px = static_cast<unsigned char*>(img.data);   // R8G8B8A8
    float h = 0.5f * (size - 1);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float r = std::sqrt((x - h) * (x - h) + (y - h) * (y - h)) / h;
            float a = (r >= 1.0f) ? 0.0f : std::clamp(profile(r), 0.0f, 1.0f);
            unsigned char* p = px + 4 * (y * size + x);
            p[0] = p[1] = p[2] = 255;
            p[3] = static_cast<unsigned char>(255.0f * a);
        }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    return tex;
}

// ---- Procedural planets -------------------------------------------------------

static float hashf(int x, int y, int s) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xFFFFFF) / 16777216.0f;
}

// Smooth value noise and a two-octave sum of it, roughly in [0, 1].
static float valueNoise(float x, float y, int s) {
    int   xi = (int)std::floor(x), yi = (int)std::floor(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);  fy = fy * fy * (3 - 2 * fy);
    float a = hashf(xi, yi, s),     b = hashf(xi + 1, yi, s);
    float c = hashf(xi, yi + 1, s), d = hashf(xi + 1, yi + 1, s);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}
static float fbm(float x, float y, int s) {
    return 0.65f * valueNoise(x, y, s) + 0.35f * valueNoise(2.1f * x, 2.1f * y, s + 7);
}

// Shaded greyscale planet; colour comes from the draw-time tint.
static Texture2D makePlanet(int variant) {
    const float R = Assets::PLANET_TEX_RADIUS;
    const bool  ringed = (variant == 3);
    const int   W = ringed ? 512 : 256, H = 256;
    const float cx = 0.5f * (W - 1), cy = 0.5f * (H - 1);
    // Light from the upper left, slightly in front.
    const float Lx = -0.55f, Ly = -0.5f, Lz = 0.67f;

    // A few craters for the rocky variant.
    struct Crater { float u, v, r; };
    Crater craters[7];
    for (int k = 0; k < 7; ++k) {
        float a = hashf(k, 1, 77) * 6.2831853f, d = 0.75f * std::sqrt(hashf(k, 2, 77));
        craters[k] = { d * std::cos(a), d * std::sin(a), 0.07f + 0.13f * hashf(k, 3, 77) };
    }

    Image img = GenImageColor(W, H, BLANK);
    auto* px = static_cast<unsigned char*>(img.data);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float u = (x - cx) / R, v = (y - cy) / R;
            float r2 = u * u + v * v, r = std::sqrt(r2);
            float val = 0.0f, alpha = 0.0f;

            if (r < 1.0f) {
                float z     = std::sqrt(1.0f - r2);
                float shade = 0.16f + 0.84f * std::max(0.0f, u * Lx + v * Ly + z * Lz);
                float base;
                switch (variant) {
                case 0:  // banded gas giant
                    base = 0.70f + 0.30f * std::sin(v * 11.0f + 2.0f * fbm(u * 3, v * 3, 1));
                    break;
                case 1: {  // cratered rock
                    base = 0.62f + 0.38f * fbm(u * 4 + 10, v * 4, 2);
                    for (const Crater& c : craters) {
                        float d = std::hypot(u - c.u, v - c.v) / c.r;
                        if (d < 1.0f)       base *= 0.72f + 0.18f * d;
                        else if (d < 1.25f) base *= 1.12f;    // bright rim
                    }
                    break;
                }
                case 2:  // icy world with polar caps
                    base = 0.82f + 0.18f * fbm(u * 6, v * 6, 3);
                    {   // soft-edged polar caps
                        float cap = std::clamp((std::fabs(v) - 0.66f) / 0.12f, 0.0f, 1.0f);
                        base += (1.0f - base) * cap * cap * (3.0f - 2.0f * cap);
                    }
                    break;
                default:  // ringed giant: broad, soft bands
                    base = 0.74f + 0.26f * std::sin(v * 6.0f + 1.5f * fbm(u * 2, v * 2, 4));
                    break;
                }
                val   = std::min(1.0f, shade * base);
                alpha = std::clamp((1.0f - r) / 0.03f, 0.0f, 1.0f);   // anti-aliased edge
            }

            if (ringed) {
                // Tilted ring plane: in front of the planet on the lower half,
                // hidden behind it on the upper half.
                float rv = v / 0.28f, rr = std::sqrt(u * u + rv * rv);
                if (rr > 1.3f && rr < 1.95f && (v > 0.0f || r >= 1.0f)) {
                    float ringA = 0.8f * std::clamp((rr - 1.3f) / 0.05f, 0.0f, 1.0f)
                                       * std::clamp((1.95f - rr) / 0.05f, 0.0f, 1.0f);
                    float ringV = 0.55f + 0.3f * std::sin(rr * 30.0f);
                    val   = ringV * ringA + val * alpha * (1.0f - ringA);
                    alpha = ringA + alpha * (1.0f - ringA);
                    if (alpha > 0.0f) val /= alpha;
                }
            }

            unsigned char* p = px + 4 * (y * W + x);
            p[0] = p[1] = p[2] = (unsigned char)(255.0f * std::clamp(val, 0.0f, 1.0f));
            p[3] = (unsigned char)(255.0f * alpha);
        }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    return tex;
}

void Assets::load() {
    ship         = tryLoad("ship.png");
    drone        = tryLoad("drone.png");
    fighter      = tryLoad("enemy_fighter.png");
    heavy        = tryLoad("enemy_heavy.png");
    enemy        = tryLoad("enemy.png");
    boltPlayer   = tryLoadGrey("bolt_player.png");
    boltEnemy    = tryLoadGrey("bolt_enemy.png");
    boltHeavy    = tryLoadGrey("bolt_heavy.png");
    fxFlash      = tryLoadGrey("fx_explosion_flash.png");
    glow = makeRadial(64,  [](float r) { float s = 1.0f - r; return s * s; });
    ring = makeRadial(128, [](float r) { float d = (r - 0.82f) / 0.09f;
                                         return std::exp(-d * d); });
    powerupBoost = tryLoad("powerup_boost.png");
    powerupHeal  = tryLoad("powerup_heal.png");
    powerupTwin  = tryLoad("powerup_twin.png");
    fxHitEnemy   = tryLoadGrey("fx_hit_enemy.png");
    fxHitPlayer  = tryLoadGrey("fx_hit_player.png");

    const char* rocks[ASTEROID_COUNT] = {
        "asteroid_big_1.png", "asteroid_big_2.png", "asteroid_big_3.png", "asteroid_big_4.png",
        "asteroid_med_1.png", "asteroid_med_2.png",
        "asteroid_small_1.png", "asteroid_small_2.png", "asteroid_tiny_1.png" };
    for (int i = 0; i < ASTEROID_COUNT; ++i) {
        asteroids[i] = tryLoad(rocks[i]);
        if (asteroids[i].id > 0) SetTextureFilter(asteroids[i], TEXTURE_FILTER_BILINEAR);
    }

    for (int i = 0; i < PLANET_COUNT; ++i) planets[i] = makePlanet(i);

    for (Texture2D* t : { &fighter, &heavy, &powerupBoost, &powerupHeal,
                          &powerupTwin, &fxHitEnemy, &fxHitPlayer,
                          &boltPlayer, &boltEnemy, &boltHeavy, &fxFlash,
                          &glow, &ring })
        if (t->id > 0) SetTextureFilter(*t, TEXTURE_FILTER_BILINEAR);
}

void Assets::unload() {
    auto u = [](Texture2D& t) { if (t.id > 0) { UnloadTexture(t); t = {}; } };
    u(ship);  u(drone);  u(fighter);  u(heavy);  u(enemy);
    u(boltPlayer);  u(boltEnemy);  u(boltHeavy);  u(fxFlash);
    u(glow);  u(ring);
    u(powerupBoost);  u(powerupHeal);  u(powerupTwin);
    u(fxHitEnemy);  u(fxHitPlayer);
    for (Texture2D& t : asteroids) u(t);
    for (Texture2D& t : planets) u(t);
}
