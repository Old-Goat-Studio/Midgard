// SPDX-License-Identifier: Apache-2.0
// A scene built with EnTT from a package database's scene and entity tables. The component
// shapes are defined in schema/components.md.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <entt/entity/registry.hpp>
#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include "midgard/ambience.h"
#include "midgard/body.h"
#include "midgard/environment.h"
#include "midgard/footsteps.h"
#include "midgard/music.h"
#include "midgard/physics.h"
#include "midgard/render/renderer.h"
#include "midgard/screen.h"
#include "midgard/sound_events.h"
#include "midgard/stats.h"
#include "midgard/sunlight.h"
#include "midgard/terrain.h"
#include "midgard/weather_sim.h"
#include "midgard/world_type.h"

namespace midgard {

class SceneError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ---- components -------------------------------------------------------------------------
struct EntityInfo {
    std::string id;
    std::string name;
    entt::entity parent = entt::null;
};

struct Transform {
    glm::dvec3 position{0.0};  // metres, double precision (worlds are tens of kilometres across)
    glm::vec3 rotation{0.0f};  // Euler degrees, R = Ry * Rx * Rz
    glm::vec3 scale{1.0f};
};

// A simpler version of a mesh, drawn from a distance on.
struct MeshLod {
    std::string asset;
    float distance = 0.0f;  // metres from the camera
};

struct MeshRef {
    std::string asset;          // content id in the manifest
    std::vector<MeshLod> lods;  // simpler versions for far away, nearest first

    // The mesh to draw at a distance from the camera.
    const std::string& at(double distance) const {
        const std::string* out = &asset;
        for (const MeshLod& lod : lods)
            if (distance >= lod.distance) out = &lod.asset;
        return *out;
    }
    // The mesh and its levels of detail.
    std::vector<std::string> assets() const {
        std::vector<std::string> out{asset};
        for (const MeshLod& lod : lods) out.push_back(lod.asset);
        return out;
    }
};

// glTF's metal/roughness material: factors, and textures (content ids of KTX2 textures in the
// package, multiplied by the factors) in the order base colour, metal/roughness, normal,
// occlusion, emissive.
struct Material {
    glm::vec4 color{1.0f};  // base colour, sRGB, and alpha
    float metallic = 0.0f;
    float roughness = 0.8f;
    glm::vec3 emissive{0.0f};  // sRGB
    float emissive_strength = 1.0f;
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    std::array<std::string, 5> textures;  // empty: none
    // A surface shader (milestone 5.17): its content id ("shd:<name>", compiled SPIR-V in the
    // package), drawn with the material's own colour, maps and settings as its starting point.
    // Empty: Midgard's own material.
    std::string shader;
    // Its settings (5.17 step 3), as the editor laid them out from the shader's own: numbers
    // in vec4 slots (at most 16) and textures (at most 4, by content id; empty: white).
    std::vector<glm::vec4> shader_values;
    std::array<std::string, 4> shader_textures;
    // False: lit and shadowed, but it leaves no shadow of its own (see-through things: force
    // fields, water, ghosts; a shadow doesn't follow a surface shader's cutouts).
    bool casts_shadow = true;
    // A cut-out (glTF alpha MASK: leaves, grass): where the base colour's alpha (its texture's
    // times `color`'s) is below this, nothing is drawn or shadowed. 0: solid.
    float alpha_cutoff = 0.0f;
    // Whether it needs a renderer material of its own (it has textures of either kind).
    bool textured() const {
        for (const std::string& t : textures)
            if (!t.empty()) return true;
        for (const std::string& t : shader_textures)
            if (!t.empty()) return true;
        return false;
    }
    // Whether it uses a content id (a texture of either kind, or its shader).
    bool uses(const std::string& id) const {
        if (id.empty()) return false;
        if (shader == id) return true;
        for (const std::string& t : textures)
            if (t == id) return true;
        for (const std::string& t : shader_textures)
            if (t == id) return true;
        return false;
    }
};

// The player's camera views (midgard/camera_rig.h).
enum class CameraView { First, Third, Top };
const char* view_name(CameraView view);  // "first", "third", "top"
std::optional<CameraView> view_from_name(const std::string& name);

// One view's settings. Heights are above the player's centre; distances, the shoulder offset
// and the radius are in metres; angles in degrees.
struct ViewSettings {
    float fov = 55.0f;      // vertical
    float distance = 6.0f;  // starting distance from the player (third, top)
    float min_distance = 1.5f, max_distance = 30.0f;  // the zoom range
    float height = 0.5f;    // what the camera looks at (the eyes, first person)
    float shoulder = 0.0f;  // third person: to the right (left if negative)
    float min_pitch = -10.0f, max_pitch = 80.0f;  // up and down limits
    float radius = 0.25f;                         // the sphere kept out of walls
    float smoothing = 0.0f;                       // seconds of lag following the player
};

struct CameraRigSettings {
    ViewSettings first{70.0f, 0.0f, 0.0f, 0.0f, 0.35f, 0.0f, -80.0f, 80.0f, 0.1f, 0.0f};
    ViewSettings third{};  // its fov is the lens's; its distance where the camera was placed
    ViewSettings top{45.0f, 18.0f, 8.0f, 40.0f, 0.0f, 0.0f, 60.0f, 60.0f, 0.25f, 0.0f};
    float blend = 0.35f;  // seconds to blend between views
    CameraView start = CameraView::Third;
    bool third_distance_set = false;  // false: from where the camera was placed
};

struct CameraLens {
    float fov = 55.0f;  // vertical, degrees (the third-person view's)
    float near_plane = 0.05f;
    float far_plane = 500.0f;
    CameraRigSettings rig;
};

struct DirectionalLight {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    // The clock moves it (Scene::solar_phase): its placed direction is where it is at solar
    // noon, and it rises and sets on the great circle through there, dimming through twilight.
    bool follows_clock = false;
};

// A point or spot light (a spot shines along the entity's local -Z).
// An entity that plays a sound event (milestone 5.14): from where it is (3D, step 4), when the
// scene starts or the entity appears (autoplay), at its own volume times the event's.
struct SoundSource {
    std::string event;  // a sound event's id (or name)
    bool autoplay = true;
    float volume = 1.0f;
};

// A place that echoes (milestone 5.14): a box (in the entity's units, centred on it) where the
// listener hears effects, voice and ambience with a reverb preset's echo ("room", "hall",
// "cave", "cathedral", "tunnel"), fading in over `edge` metres outside it. `wet` overrides the
// preset's amount when set.
struct ReverbZone {
    std::string preset = "room";
    glm::vec3 size{4.0f};
    float edge = 2.0f;
    std::optional<float> wet;
};

// Something that warms those near it (milestone 5.15): a campfire, a stove, a brazier. `heat`
// degrees warmer at its middle, less further out, none from `radius` metres
// (midgard/survival.h's warmth).
struct HeatSource {
    float heat = 15.0f;
    float radius = 3.0f;
};

struct LocalLightSource {
    bool spot = false;
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    float inner_angle = 20.0f, outer_angle = 30.0f;  // degrees
    // A flame's flicker: how much it dims at most (0 steady, 1 down to a quarter) and how fast
    // (1: a candle's; a torch about 1.5, a campfire about 2).
    float flicker = 0.0f;
    float flicker_speed = 1.0f;
};

// How bright a flickering light is at `time` seconds (a share of its intensity, 1 at most):
// a few waves at unrelated rates, so it never visibly repeats, each light its own (`seed`,
// from its entity id), the same on every machine.
float flicker_brightness(float amount, float speed, double time, uint32_t seed);

// The entity the player controls: a character in the physics world (an upright capsule centred
// on the entity) that walks on the ground. The first camera follows it in third person.
struct Player {
    float speed = 4.0f;        // metres per second
    float run = 2.0f;          // the speed times this while the run action is held (1 to 5)
    float radius = 0.3f;       // the capsule
    float height = 1.0f;       // end to end, along "up"
    float max_slope = 50.0f;   // degrees: steeper ground is a wall
    float step_height = 0.3f;  // steps up to this high are walked up
    float jump = 4.5f;         // metres per second upwards (about 1 m high); 0: no jumping
    // Flies instead (milestone 5.16's system space): no gravity and nothing solid in its way;
    // it goes where the camera looks (move), up (jump) and down (descend), faster the higher
    // it is above the world's ground (Game).
    bool fly = false;
};

// A Python module in the package's scripts/ folder that drives this entity ("door" is
// scripts/door.py, "enemies.wolf" is scripts/enemies/wolf.py).
struct ScriptRef {
    std::string module;
};

// A box around the entity (size in its local units, so the entity's scale applies) that reports
// when the player enters or leaves it: a sensor in the physics world, so nothing bumps into
// it. It moves with the entity, and is separate from any collider the entity has.
struct Trigger {
    glm::vec3 size{1.0f};
};

// Moving between scenes (milestone 5.11a). An arrival is a place players arrive at through a
// scene exit: where its entity stands, facing along its -Z (as cameras look). A scene exit takes
// the player to another scene's arrival (none: that scene's player start), when they walk into
// its box (enter), press Use inside it (use), or only when a script says (script).
struct Arrival {
    std::string name;
};
// A character (milestone 5.13; midgard/characters.h): a skinned model playing a clip.
struct CharacterRef {
    std::string model;  // a skinned glTF's content id
    std::string clips;  // where its clips come from (empty: the model)
    std::string clip;   // the clip it plays (empty: the first)
    float speed = 1.0f;
    bool loop = true;
    // The model's humanoid bones where its joint names don't say (bone name -> joint name; an
    // empty joint name: it hasn't that bone). Clips from another file are retargeted to it.
    std::map<std::string, std::string> rig;
    // Its animation graph (midgard/anim_graph.h) as JSON text; empty: it plays `clip`.
    std::string graph;
    // Inverse kinematics (midgard/ik.h): its feet on the ground under them (along its own up),
    // and what it looks at ("player", an entity's id, or nothing), at most look_limit degrees
    // from where its animation has its head.
    bool feet = false;
    std::string look;
    float look_limit = 70.0f;
    // First-person arms (the player's, seen in first person): cut from its own model and posed
    // as its body is (model empty), or a separate rig with its own clips and graph kept in step
    // with the body's; held at the camera by its eye joint (empty: its head), moved by offset
    // (metres, the camera's right, up and back).
    struct FirstPerson {
        bool on = false;
        std::string model, clips, graph, eye;
        glm::vec3 offset{0.0f};
    } first_person;
    // Sounds its animation graph's events play (milestone 5.14): event -> sound event, from
    // the character (a sword's "swing", a horse's "snort"; footsteps have their own component).
    std::map<std::string, std::string> sounds;
};

enum class ExitActivation { Enter, Use, Script };
const char* exit_activation_name(ExitActivation a);
struct SceneExit {
    std::string scene;    // the target scene's id
    std::string arrival;  // an arrival's entity id in it; empty: its player start
    ExitActivation activation = ExitActivation::Enter;
    glm::vec3 size{2.0f, 2.5f, 1.0f};  // the box, centred on the entity (in its local units)
    float fade = 0.5f;                 // seconds to fade out, and in again
};

// A portal: each of the game's portals leads to every other, in any scene. Pressing Use inside
// its box shows the others by name (midgard/game.h: the portal menu), and the player can rename
// this one there; choosing one takes them to it. Its front is its -Z (the way it faces, as an
// arrival's): players arrive kPortalStep metres beyond the front of its box, facing away (in
// the third person, further by the camera's distance and a metre, so the camera behind them
// is in front of the portal too).
struct Portal {
    std::string name;                  // empty: the entity's name
    glm::vec3 size{2.4f, 3.0f, 3.0f};  // the box, centred on the entity (in its local units)
    float fade = 0.8f;                 // seconds to fade out, and in again
};
inline constexpr double kPortalStep = 1.5;

// How the entity moves in the physics world. An entity with a collider and no rigid body is
// static scenery.
struct RigidBody {
    physics::Motion motion = physics::Motion::Dynamic;
    float mass = 0.0f;  // kilograms; 0: from the collider's volume at the density of water
    int layer = 0;      // the project's collision layer (0 to 15)
    // How the water lifts it (physics::BodyDesc::buoyancy): below 1 it sinks, above 1 floats.
    float buoyancy = 0.5f;
};

// The entity's shape for physics, in its local units (its scale applies). Convex and mesh
// colliders take the entity's own mesh unless `mesh` names another.
struct ColliderShape {
    physics::Collider::Kind kind = physics::Collider::Kind::Box;
    glm::vec3 size{1.0f};
    float radius = 0.5f;
    float height = 2.0f;
    glm::vec3 offset{0.0f};
    std::string mesh;  // a content id, for convex and mesh colliders
    // Heightfield: samples x samples heights, `spacing` metres apart.
    std::uint32_t samples = 0;
    std::vector<float> heights;
    float spacing = 1.0f;
};

// A group: an entity whose children are the parts of one thing. It has its own transform (its
// centre, which the editor keeps evenly scaled), so moving it moves them all. With a dynamic or
// kinematic rigid body, its parts' colliders make one compound body that moves as a whole.
struct Group {};

// An instance of an object (a template in the package's object table): the scene fills in
// the template's parts as this entity's children. It acts as a group.
struct ObjectRef {
    std::string id;
};

// A part filled in from an instance's template (not in the database; made again whenever the
// instance or its template changes).
struct ObjectPart {
    entt::entity instance = entt::null;
};

struct PhysicsMaterial {
    float friction = 0.5f;
    float bounciness = 0.0f;
    std::string surface;  // what footsteps on it sound like ("wood", "stone"...; none: default)
};

// How far a game camera sees over terrain (metres), however near its lens's far plane is.
inline constexpr float kTerrainViewDistance = 8000.0f;

struct SceneSettings {
    glm::vec3 sky{0.08f, 0.11f, 0.18f};
    glm::vec3 ambient{0.18f, 0.2f, 0.26f};
    // The world's shape: where "up" is and how gravity pulls (midgard/body.h). None: flat
    // ground, +Y up, gravity 9.81 m/s^2 down.
    std::optional<Body> body;
    // How day and night work on a planet (midgard/sunlight.h): Uniform (the calendar's daylight
    // everywhere) or Latitude (tilt and seasons, polar day and night).
    SunMode sun_mode = SunMode::Uniform;
    // The world's ground (midgard/terrain.h), on its body: none, no terrain.
    std::optional<TerrainSettings> terrain;
    // The world type and version it is made from, with its seed (midgard/world_type.h; from
    // migration 12), and that version's recipe. Packages from before hold the terrain settings
    // themselves, without these.
    std::optional<WorldRef> world;
    std::optional<WorldRecipe> recipe;
    // The scene's own weather settings (midgard/weather_sim.h), as JSON: a scene without a world
    // type can have weather too. Empty: its world type's (none: no weather of its own).
    std::string weather;
    // A planet's atmosphere ceiling (milestone 5.16): metres above its sea level where space
    // begins (none: a fifth of its radius, at least 300 m).
    std::optional<double> ceiling;
};

// The weather of a scene's world (milestone 5.15): from the scene's own weather settings, else
// its world type's, with its world's seed, on its shape (a flat 100 km square round the origin
// without one); none without settings (or with settings that can't be read). `terrain` gives
// the world's ground, for each weather cell's biome (none: no biomes). The game and the editor's
// forecast preview both make it so.
std::unique_ptr<weather::WeatherSim> scene_weather(const SceneSettings& settings,
                                                   const weather::WeatherTypes& types,
                                                   const Calendar& calendar,
                                                   std::function<const Terrain*()> terrain);
// Where a point of the scene is on its weather's surface.
SurfacePoint weather_point(const SceneSettings& settings, const glm::dvec3& at);

// The scene's sky: an entity with this component sets the scene's sky and ambient colours
// (the scene table's settings are only the fallback, for scenes without one).
struct Sky {
    glm::vec3 color = SceneSettings{}.sky;
    glm::vec3 ambient = SceneSettings{}.ambient;
    // An environment (midgard/environment.h) by id: the sky, sunlight, ambient light and fog
    // through the day, and the scene's sun follows the clock. Empty: the colours above, flat.
    std::string environment;
};

// One row of the entity table.
struct EntityRow {
    std::string id;
    std::string name;
    std::string parent;           // empty: no parent
    std::string components_json;  // the components column
};

// ---- the scene --------------------------------------------------------------------------
class Scene {
public:
    // Reads the scene and its entities from a package database (read-only). Throws SceneError.
    static Scene load(const std::filesystem::path& database, const std::string& scene_id);

    // Hot reload: one scene's settings, or one entity row (nothing if it was deleted), read
    // again from the package database. Throw SceneError.
    static SceneSettings read_settings(const std::filesystem::path& database,
                                       const std::string& scene_id);
    static std::optional<EntityRow> read_entity(const std::filesystem::path& database,
                                                const std::string& entity_id);

    entt::registry registry;
    SceneSettings settings;
    std::string id;
    // The object templates by id: each a JSON array of parts ({"name", "components"}).
    std::unordered_map<std::string, std::string> objects;
    // The environments by id (the environment table, migration 10).
    std::unordered_map<std::string, EnvironmentDef> environments;
    // The game's sound events (migration 14; midgard/sound_events.h), by id.
    std::map<std::string, audio::SoundEvent> sound_events;
    // Its music playlists (migration 15; midgard/music.h), by id.
    std::map<std::string, audio::Playlist> playlists;
    // Its ambience sets (migration 16; midgard/ambience.h), by id.
    std::map<std::string, audio::AmbienceSet> ambience;
    // The buses' volumes as a game starts (migration 17): a bus not here is at 1.
    std::map<std::string, float> bus_volumes;
    // Its weather types (migration 18; midgard/weather.h), by id.
    weather::WeatherTypes weather_types;
    // The player's stats, scores and counters (migration 19; midgard/stats.h), in order.
    std::vector<stats::StatDef> stats;
    // The Menu editor's screens (migration 21; midgard/screen.h), in the designer's order.
    std::vector<ScreenDef> screens;
    // The terrain's sculpting and painting (midgard/terrain.h), in order (migration 11).
    std::vector<TerrainStamp> terrain_stamps;
    // The environment the scene's Sky links to, if it's there.
    const EnvironmentDef* active_environment() const;
    // The sky and fog for the renderer, seen from `origin` (the camera): the active environment
    // at the solar phase, or a flat sky without one (or without a clock).
    render::Environment environment(const glm::dvec3& origin) const;
    // How far below level the visible horizon is from `origin` (radians): above a planet its
    // ground falls away; 0 elsewhere.
    float horizon_dip(const glm::dvec3& origin) const;

    // A template changed (or arrived): every instance of it is filled in again. Returns them.
    std::vector<entt::entity> set_object(const std::string& object_id,
                                         const std::string& parts_json);

    // The entity with this id, or entt::null.
    entt::entity find(const std::string& entity_id) const;

    // Live editing. put_entity adds an entity or replaces all of its components, keeping its
    // handle; `components` has the shape of the entity table's components column. A component
    // value of null in set_component removes it. Throw SceneError on malformed components.
    entt::entity put_entity(const std::string& entity_id, const std::string& name,
                            const std::string& parent_id, const nlohmann::json& components);
    void set_component(entt::entity e, const std::string& component, const nlohmann::json& value);
    // `lone`: nothing but its own parts has it as a parent (a placed instance), so the search
    // for children to let go is skipped.
    bool remove_entity(const std::string& entity_id, bool lone = false);
    // Every entity gone (the viewport's scene being reloaded).
    void clear_entities();
    // A new entity that is certainly not in the scene yet and has no parent (the game's placed
    // objects, thousands at a time): put_entity without the searches. The parts are made too.
    entt::entity put_new_entity(const std::string& entity_id, const std::string& name,
                                const nlohmann::json& components);
    // An instance's parts (made from its template), in order.
    std::vector<entt::entity> parts_of(entt::entity instance) const;

    glm::dmat4 local_matrix(entt::entity e) const;
    glm::dmat4 world_matrix(entt::entity e) const;  // includes parents
    glm::dvec3 world_position(entt::entity e) const;
    // The entity's model matrix for drawing, relative to a camera's origin.
    glm::mat4 draw_matrix(entt::entity e, const glm::dvec3& origin) const;
    // How to draw the entity with this mesh: its matrix relative to `origin` and its material
    // (a plain light grey without one). The game and the editor's viewport share it.
    render::DrawItem draw_item(entt::entity e, render::MeshId mesh, const glm::dvec3& origin) const;

    // The time of day for suns that follow the clock (0 sunrise, 0.25 noon, 0.5 sunset), set by
    // the game's clock or the editor's scrubber. None: every sun stays where it was placed.
    std::optional<double> solar_phase;
    // The rest of the clock the sun follows (the game sets them from the calendar): the day's
    // daylight share and noon, the axial tilt and the time of year. Its time comes from
    // solar_phase, at the scene's start.
    SunClock sun_clock;
    // Seconds the water's waves have moved for (the game adds each frame's time).
    double water_time = 0.0;
    // Seconds the flames have flickered for (the game adds each frame's time; the editor's
    // views stay still).
    double light_time = 0.0;
    // The sun as seen from `origin` (its light model, midgard/sunlight.h): none when it doesn't
    // follow the clock (or there is no clock, or no sun).
    std::optional<LocalSun> local_sun(const glm::dvec3& origin) const;
    // Days since the calendar's start (the game sets it with the clock): where the moons are.
    double sky_days = 0.0;
    // The world's night sky (its world type's "sky", midgard/sky.h; none: stars, no moons), and
    // where its stars and moons are now (midgard/sunlight.h): none without a sun that follows
    // the clock.
    const SkySettings& sky_settings() const;
    std::optional<SkyNow> sky_now() const;

    // The first camera (by entity id order), for the given aspect ratio: its origin is its world
    // position and its view only turns (camera-relative rendering, see render::Camera).
    std::optional<render::Camera> camera(float aspect) const;
    // The lighting: the first directional light, the ambient colours, and the point and spot
    // lights nearest `origin` (the camera's), relative to it. "Up" is the world shape's there.
    render::Light light(const glm::dvec3& origin = glm::dvec3(0.0)) const;

    // The first Sky entity's colours become the scene's (after its settings were read again).
    void use_sky();

private:
    // A Sky component on e becomes the scene's sky and ambient colours.
    void apply_sky(entt::entity e);
    // An instance's parts made again from its template (removed if it isn't one any more).
    void expand(entt::entity e, bool fresh = false);
    // Every entity by its id (find's answer: kept up to date where entities are made and
    // destroyed; an entry whose entity has gone or been renumbered is simply not believed).
    std::unordered_map<std::string, entt::entity> ids_;
};

glm::mat4 rotation_matrix(const glm::vec3& euler_degrees);

}  // namespace midgard
