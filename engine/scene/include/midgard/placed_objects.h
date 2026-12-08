// SPDX-License-Identifier: Apache-2.0
// Objects placed over the ground by a world type's rules (milestone 5.11): the placements
// (midgard/terrain.h's Terrain::placements_in) near a point, kept in the scene as instances of
// their object templates, so they are drawn, lit and solid like any other instance. They are
// made as the point comes within each rule's distance, a few tiles at a time, nearest first,
// and taken away once well beyond it. They are the game's own (ids "~placed:..."): never saved
// or shown in the editor's lists.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include <glm/glm.hpp>

#include "midgard/scene.h"
#include "midgard/terrain.h"

namespace midgard {

class PlacedObjects {
public:
    explicit PlacedObjects(const Terrain& terrain) : terrain_(terrain) {}

    // Places what is missing near `around` (at most `max_tiles` tiles this time) and takes away
    // what is well beyond it. `added` is told each new instance (after it is in the scene);
    // `removing` each one about to go.
    // No more than kMaxInstances are kept: when the point moves, the farthest tiles go to make
    // room for nearer ones. (Each is drawn and has up to a few solid parts; the physics world
    // holds 65,536 bodies, and the game would be slow long before.)
    static constexpr size_t kMaxInstances = 10000;
    void update(Scene& scene, const glm::dvec3& around, int max_tiles,
                const std::function<void(entt::entity)>& added = {},
                const std::function<void(entt::entity)>& removing = {});
    // Nothing is placed within `radius` metres of `at` (where the player starts, or arrives): a
    // dense forest would otherwise grow round them, and a third-person camera starts inside a
    // trunk. Set before the first update (what is placed already stays).
    void keep_clear(const glm::dvec3& at, double radius) { clearings_.push_back({at, radius}); }
    // Takes them all away (the terrain or its rules changed).
    void clear(Scene& scene, const std::function<void(entt::entity)>& removing = {});
    size_t count() const;  // instances in the scene
    size_t tiles() const { return tiles_.size(); }

    static bool is_placed(const std::string& entity_id);  // "~placed:..."

private:
    using Tile = std::tuple<int, int, int, int>;  // face, level, x, y
    // What a tile holds, a rule at a time: each rule is placed when the tile comes within its
    // own Distance, and taken away when it is well beyond it (so a short-range rule, grass, is
    // placed round the player wherever they walk, not only where they started).
    struct TileState {
        std::vector<std::vector<std::string>> by_rule;  // each rule's instances' ids
        std::vector<bool> placed;                       // the rule was placed here (maybe none)
        size_t count() const;
    };
    double reach() const;  // the furthest rule's distance
    Terrain terrain_;
    std::map<Tile, TileState> tiles_;
    std::vector<std::pair<glm::dvec3, double>> clearings_;
};

}  // namespace midgard
