#pragma once
#include "relativity/Vec2.h"

// Geometry of the play area.  All positions in the simulation are lab-frame
// coordinates in this space; the renderer keeps the ship fixed at SHIP_SCREEN
// and draws everything else relative to it.
namespace arena {

// ---- Screen -------------------------------------------------------------------
constexpr float SCREEN_W = 800.0f;
constexpr float SCREEN_H = 600.0f;
// Where the ship is pinned on screen (the observer's position).
constexpr Vec2  SHIP_SCREEN = { 400.0f, 530.0f };

// ---- Playable width, bounded by asteroid belts --------------------------------
// The playable lab-frame x range is [LEFT, RIGHT]; asteroid belts of thickness
// BELT_THICKNESS lie just outside it.
constexpr float WIDTH          = 2000.0f;           // 2.5 screen widths
constexpr float LEFT           = 0.0f;
constexpr float RIGHT          = LEFT + WIDTH;
constexpr float BELT_THICKNESS = 170.0f;
// The belts' rocks drift slowly down the screen in the lab frame (the ship's
// initial rest frame).  Purely visual: the belts' x extent never changes.
constexpr float ASTEROID_DRIFT = 18.0f;            // px/s

// Enemy/powerup spawn rates are scaled by this so their density per unit area
// matches the original single-screen game.
constexpr float DENSITY_SCALE  = WIDTH / SCREEN_W;

// ---- Ship limits --------------------------------------------------------------
constexpr Vec2  SHIP_START = { LEFT + 0.5f * WIDTH, 530.0f };

// Closest the ship's centre can get to a belt's inner edge.
constexpr float SHIP_BELT_MARGIN = 40.0f;
constexpr float SHIP_MIN_X = LEFT  + SHIP_BELT_MARGIN;
constexpr float SHIP_MAX_X = RIGHT - SHIP_BELT_MARGIN;
// Width of the zone in front of each belt in which the ship is braked to rest.
constexpr float BELT_BRAKE_ZONE = 160.0f;

// Vertical extent of the play area.  There is no upper limit; the lower limit
// (the "floor") starts at FLOOR_START and ratchets upward as the ship climbs,
// so the ship is never more than PLAY_HEIGHT above it.  The floor brakes the
// ship with the same smooth profile as the belts.  (Original game: ship band
// y = 30..570.)
constexpr float FLOOR_START   = 570.0f;
constexpr float PLAY_HEIGHT   = 540.0f;
constexpr float Y_BRAKE_ZONE  = 80.0f;
// Enemies and powerups appear on a line this far ahead of the ship, measured in
// the ship's own frame: just beyond the top of the game window (which shows
// SHIP_SCREEN.y = 530 px ahead), so arrivals always enter from the top edge.
constexpr float SPAWN_AHEAD = 560.0f;

// ---- Object lifetimes ---------------------------------------------------------
// Objects are removed once this far (lab px) below the ship, or this far from
// it in any direction (bolts).  Generous enough to cover the Lorentz-contracted
// view at the highest gamma the ship can reach.
constexpr float DESPAWN_BELOW = 420.0f;
constexpr float BOLT_RANGE    = 1800.0f;

} // namespace arena
