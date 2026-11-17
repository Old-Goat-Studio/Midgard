// SPDX-License-Identifier: Apache-2.0
#include "midgard/world_home.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "midgard/scene_physics.h"  // euler_degrees
#include "midgard/terrain.h"
#include "midgard/world_type.h"

namespace midgard {
namespace {

constexpr Shape::Kind kKinds[] = {Shape::Kind::BoundedArea, Shape::Kind::FlatCylinder,
                                  Shape::Kind::CurvedCylinder, Shape::Kind::SphereOutside,
                                  Shape::Kind::SphereInside};

std::optional<Shape::Kind> kind_named(const std::string& name) {
    for (const Shape::Kind k : kKinds)
        if (name == shape_name(k)) return k;
    return std::nullopt;
}

bool is_sphere(Shape::Kind k) {
    return k == Shape::Kind::SphereOutside || k == Shape::Kind::SphereInside;
}

// A shape's length beside its size (a bounded area's, a cylinder's), for one that had none.
double usual_length(Shape::Kind k, double size) {
    switch (k) {
        case Shape::Kind::BoundedArea:
            return size;  // (square)
        case Shape::Kind::FlatCylinder:
            return 0.5 * size;
        case Shape::Kind::CurvedCylinder:
            return 4.0 * size;
        default:
            return 0.0;
    }
}

// A shape's sizes as midgard/body.h allows them: its size (width, circumference or radius) and
// its length.
void fit_to_shape(Shape::Kind k, double& size, double& length) {
    switch (k) {
        case Shape::Kind::BoundedArea:
            size = std::clamp(size, 1.0, 200000.0);
            length = std::clamp(length, 1.0, 200000.0);
            break;
        case Shape::Kind::FlatCylinder:
            size = std::clamp(size, 6000.0, 32000.0);
            length = std::clamp(length, 5000.0, 50000.0);
            break;
        case Shape::Kind::CurvedCylinder:
            size = std::clamp(size, 1000.0, 5000.0);
            length = std::clamp(length, 5000.0, 50000.0);
            break;
        default:
            size = std::clamp(size, 1000.0, 20000.0);
    }
}

// The body's frame at a point as a matrix: columns east, up, north.
glm::dmat3 frame_matrix(const Body& body, const glm::dvec3& p) {
    const SurfaceFrame f = body.frame(p);
    return glm::dmat3(f.east, f.up, f.north);
}

// Where the start goes on the new world when the shape changes: the middle of its first face
// (a curved cylinder's floor, not its ceiling).
SurfacePoint middle_of(Shape::Kind k) {
    if (k == Shape::Kind::CurvedCylinder) return {0, 0.0, 0.5, 0.0};
    return {0, 0.5, 0.5, 0.0};
}

// Only a name and a place: a folder (its children are what's placed).
bool is_folder(const Scene& scene, entt::entity e) {
    const entt::id_type info = entt::type_id<EntityInfo>().hash();
    const entt::id_type transform = entt::type_id<Transform>().hash();
    for (auto [id, storage] : scene.registry.storage()) {
        if (id == info || id == transform) continue;
        if (storage.contains(e)) return false;
    }
    return true;
}

}  // namespace

std::optional<Body> home_body(const SceneSettings& settings, const WorldHome& home) {
    if (!settings.body || !settings.world) return std::nullopt;
    const Body& old = *settings.body;
    const Shape::Kind old_kind = old.shape.kind();
    const WorldRecipe* recipe = settings.recipe ? &*settings.recipe : nullptr;
    Shape::Kind kind = old_kind;
    if (const auto wanted = kind_named(home.shape)) {
        const bool allowed = !recipe || recipe->shapes.empty() ||
                             std::find(recipe->shapes.begin(), recipe->shapes.end(), *wanted) !=
                                 recipe->shapes.end();
        if (allowed) kind = *wanted;
    }
    const double old_size = world_size(old);
    double size = home.size.value_or(old_size);
    if (recipe && recipe->size_min && recipe->size_max)
        size = std::clamp(size, *recipe->size_min, *recipe->size_max);
    const double ratio = is_sphere(old_kind) ? usual_length(kind, size) / std::max(size, 1.0)
                                             : old.shape.face_size().y / std::max(old_size, 1.0);
    double length = size * ratio;
    fit_to_shape(kind, size, length);
    nlohmann::json j = {{"id", old.id},
                        {"shape", shape_name(kind)},
                        {"gravity", old.shape.surface_gravity()},
                        {"seed", home.seed},
                        {"origin", {old.origin.x, old.origin.y, old.origin.z}}};
    switch (kind) {
        case Shape::Kind::BoundedArea:
            j["width"] = size;
            j["length"] = length;
            break;
        case Shape::Kind::FlatCylinder:
            j["circumference"] = size;
            j["length"] = length;
            break;
        case Shape::Kind::CurvedCylinder:
            j["radius"] = size;
            j["length"] = length;
            break;
        default:
            j["radius"] = size;
    }
    try {
        return body_from_json(j);
    } catch (const BodyError&) {  // (a size past the shape's limits: as the scene had it)
        Body same = old;
        same.seed = home.seed;
        return same;
    }
}

bool make_home(Scene& scene, const WorldHome& home) {
    SceneSettings& settings = scene.settings;
    const auto made = home_body(settings, home);
    if (!made) return false;
    const Body old_body = *settings.body;
    const std::optional<TerrainSettings> old_ground = settings.terrain;
    const Body& body = *made;
    const bool same_shape = body.shape.kind() == old_body.shape.kind();
    if (same_shape && body.seed == old_body.seed &&
        std::abs(world_size(body) - world_size(old_body)) < 1e-6 &&
        std::abs(body.shape.face_size().y - old_body.shape.face_size().y) < 1e-6 &&
        settings.world->seed == home.seed)
        return false;

    // The new world: its body, seed and terrain.
    settings.body = body;
    settings.world->seed = home.seed;
    if (settings.recipe) settings.terrain = world_terrain(*settings.recipe, *settings.world);
    const std::optional<TerrainSettings>& ground = settings.terrain;

    // The ground as it was (with its brushes), and as it is now (without them, until they move).
    std::optional<Terrain> was, now;
    if (old_ground) was.emplace(old_body, *old_ground, scene.terrain_stamps);
    if (ground) now.emplace(body, *ground);
    const auto old_height = [&](const glm::dvec3& p) {
        return was ? was->above_ground(p) : old_body.surface(p).height;
    };

    // The start: the player's place (else the middle of the old world's first face).
    glm::dvec3 start_old = old_body.position(middle_of(old_body.shape.kind()));
    for (const entt::entity e : scene.registry.view<const Player>()) {
        start_old = scene.world_position(e);
        break;
    }
    if (was) start_old = was->ground(start_old);
    SurfacePoint start = old_body.surface(start_old);
    if (!same_shape) start = middle_of(body.shape.kind());
    start.height = 0.0;
    glm::dvec3 start_new = body.position(start);
    // Under the sea: the nearest dry land, in rings round it (out to 20 km).
    if (now && now->height(start.face, start.u, start.v) < ground->sea_level + 0.5) {
        const SurfaceFrame f = body.frame(start_new);
        bool found = false;
        for (double r = 100.0; r <= 20000.0 && !found; r *= 1.25) {
            for (int i = 0; i < 32 && !found; ++i) {
                const double a = 6.283185307179586 * i / 32.0;
                SurfacePoint s = body.surface(start_new + (f.east * std::cos(a) +
                                                           f.north * std::sin(a)) * r);
                if (now->height(s.face, s.u, s.v) > ground->sea_level + 1.5) {
                    s.height = 0.0;
                    start = s;
                    start_new = body.position(s);
                    found = true;
                }
            }
        }
    }
    const glm::dmat3 frame_old = frame_matrix(old_body, start_old);
    const glm::dmat3 frame_new = frame_matrix(body, start_new);

    // Where a point goes (on the new surface, without its height).
    const double far = is_sphere(old_body.shape.kind()) ? 0.25 * old_body.shape.radius() : 1e18;
    const auto moved = [&](const glm::dvec3& p) -> SurfacePoint {
        const glm::dvec3 d = p - start_old;
        const double east = glm::dot(d, frame_old[0]), north = glm::dot(d, frame_old[2]);
        if (same_shape && std::hypot(east, north) > std::max(far, 2000.0)) {
            SurfacePoint s = old_body.surface(p);  // (far off: the same spot on the surface)
            s.height = 0.0;
            return s;
        }
        SurfacePoint s = body.surface(start_new + frame_new[0] * east + frame_new[2] * north);
        s.height = 0.0;
        return s;
    };

    // The ground brushes, along with the things they were for.
    std::vector<TerrainStamp> stamps;
    for (const TerrainStamp& old_stamp : scene.terrain_stamps) {
        if (old_stamp.points.empty()) continue;
        TerrainStamp s = old_stamp;
        s.points.clear();
        bool first = true;
        for (const glm::dvec2& uv : old_stamp.points) {
            const glm::dvec3 p = old_body.position({old_stamp.face, uv.x, uv.y, 0.0});
            const SurfacePoint to = moved(p);
            if (first) {
                s.face = to.face;
                if (s.tool == StampTool::Flatten && was && now)  // (as high above the new ground)
                    s.height += now->base_height(to.face, to.u, to.v) -
                                was->base_height(old_stamp.face, uv.x, uv.y);
                first = false;
            }
            if (to.face == s.face) {
                s.points.emplace_back(to.u, to.v);
            } else if (is_sphere(body.shape.kind())) {  // (carried on past its face's edge)
                if (const auto at = cube_face_point(s.face, glm::normalize(body.position(to) -
                                                                           body.origin)))
                    s.points.push_back(*at);
            }
        }
        if (!s.points.empty()) stamps.push_back(std::move(s));
    }
    scene.terrain_stamps = std::move(stamps);
    if (ground) now.emplace(body, *ground, scene.terrain_stamps);

    // The things placed by hand (not folders: what's in them), each as high above the ground.
    std::vector<entt::entity> placed;
    for (const entt::entity e : scene.registry.view<const EntityInfo, const Transform>()) {
        if (is_folder(scene, e)) continue;
        bool in_folders = true;
        for (entt::entity p = scene.registry.get<EntityInfo>(e).parent;
             p != entt::null && in_folders; p = scene.registry.get<EntityInfo>(p).parent)
            in_folders = scene.registry.valid(p) && is_folder(scene, p);
        if (in_folders) placed.push_back(e);
    }
    struct Move {
        entt::entity e;
        glm::dvec3 position;
        glm::dquat rotation;
    };
    std::vector<Move> moves;
    for (const entt::entity e : placed) {
        const glm::dmat4 w = scene.world_matrix(e);
        const glm::dvec3 p(w[3]);
        const double h = old_height(p);
        SurfacePoint s = moved(p);
        s.height = (now ? now->height(s.face, s.u, s.v) : 0.0) + h;
        const glm::dvec3 to = body.position(s);
        glm::dmat3 r(w);
        for (int i = 0; i < 3; ++i)
            if (glm::length(r[i]) > 0.0) r[i] = glm::normalize(r[i]);
        const glm::dmat3 turn = frame_matrix(body, to) * glm::transpose(frame_matrix(old_body, p));
        moves.push_back({e, to, glm::quat_cast(turn * r)});
    }
    for (const Move& m : moves) {
        Transform& t = scene.registry.get<Transform>(m.e);
        const entt::entity parent = scene.registry.get<EntityInfo>(m.e).parent;
        glm::dvec3 local = m.position;
        glm::dquat rotation = m.rotation;
        if (parent != entt::null && scene.registry.valid(parent)) {  // (in its folders' terms)
            const glm::dmat4 pw = scene.world_matrix(parent);
            local = glm::dvec3(glm::inverse(pw) * glm::dvec4(m.position, 1.0));
            glm::dmat3 pr(pw);
            for (int i = 0; i < 3; ++i)
                if (glm::length(pr[i]) > 0.0) pr[i] = glm::normalize(pr[i]);
            rotation = glm::inverse(glm::quat_cast(pr)) * rotation;
        }
        t.position = local;
        t.rotation = euler_degrees(glm::quat(rotation));
    }
    return true;
}

}  // namespace midgard
