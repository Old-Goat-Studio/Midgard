// SPDX-License-Identifier: Apache-2.0
// A world's home as its player chose it (milestone 6.2): the game's home world (the World Type
// of the scene a new game starts in) made with the world's seed, and in the shape and size the
// player picked on New World, within what the World Type allows.
//
// The scene's own things (what was placed by hand: the player's start, portals, a village) move
// with it: those near where the player starts keep their places round it (so many metres east
// and north, so high above the ground), the start itself on the same spot of the new world if
// it has the same shape (else the middle of its first face), moved to the nearest dry land if
// the new ground there is under the sea. Things far off keep their spot on the surface. Its
// ground brushes (raise, flatten, paint) move with them. The game's other scenes keep theirs.
#pragma once

#include <optional>
#include <string>

#include "midgard/body.h"
#include "midgard/scene.h"
#include "midgard/world_save.h"

namespace midgard {

// The body a home world would have: the scene's, in the chosen shape and size (each kept as it
// is if the World Type doesn't allow it, or isn't chosen), with the home's seed. None if the
// scene has no body or no world type.
std::optional<Body> home_body(const SceneSettings& settings, const WorldHome& home);

// Remakes the scene's world as `home` (the body, its seed, its terrain, and the scene's things
// moved onto it). Nothing changes in a scene without a body and a world type. Returns whether
// anything did.
bool make_home(Scene& scene, const WorldHome& home);

}  // namespace midgard
