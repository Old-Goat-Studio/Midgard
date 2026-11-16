// SPDX-License-Identifier: Apache-2.0
#include "midgard/terrain_streamer.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace midgard {

namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr size_t kUploadsPerUpdate = 24;  // chunk meshes sent to the GPU in one update
constexpr size_t kMaxJobs = 32;           // chunks being generated at once

struct KeyLess {
    bool operator()(const ChunkKey& a, const ChunkKey& b) const {
        return std::tie(a.face, a.level, a.x, a.y) < std::tie(b.face, b.level, b.x, b.y);
    }
};
using KeySet = std::set<ChunkKey, KeyLess>;

render::Vertex vertex(const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv) {
    render::Vertex v{};
    v.position[0] = p.x;
    v.position[1] = p.y;
    v.position[2] = p.z;
    v.normal[0] = n.x;
    v.normal[1] = n.y;
    v.normal[2] = n.z;
    v.uv[0] = uv.x;
    v.uv[1] = uv.y;
    v.tangent[0] = 1.0f;
    v.tangent[3] = 1.0f;
    return v;
}

// A disc of radius r in the XY plane, facing +Z (facing = 1) or -Z (-1).
render::MeshData disc(double r, float facing) {
    constexpr int segments = 128;
    render::MeshData m;
    const glm::vec3 n(0.0f, 0.0f, facing);
    m.vertices.push_back(vertex(glm::vec3(0.0f), n, glm::vec2(0.0f)));
    for (int i = 0; i <= segments; ++i) {
        const double a = kTwoPi * i / segments;
        const glm::vec3 p(float(r * std::sin(a)), float(-r * std::cos(a)), 0.0f);
        m.vertices.push_back(vertex(p, n, glm::vec2(p.x, p.y) / 16.0f));
    }
    for (std::uint32_t i = 1; i <= segments; ++i) {
        if (facing > 0)
            m.indices.insert(m.indices.end(), {0u, i, i + 1});
        else
            m.indices.insert(m.indices.end(), {0u, i + 1, i});
    }
    return m;
}

// A wall across x from -w/2 to w/2 and up from `low` to `high`, facing +Z or -Z.
render::MeshData wall(double w, double low, double high, float facing) {
    render::MeshData m;
    const glm::vec3 n(0.0f, 0.0f, facing);
    const float x0 = float(-w / 2), x1 = float(w / 2), y0 = float(low), y1 = float(high);
    m.vertices = {
        vertex({x0, y0, 0}, n, {x0 / 16, y0 / 16}), vertex({x1, y0, 0}, n, {x1 / 16, y0 / 16}),
        vertex({x0, y1, 0}, n, {x0 / 16, y1 / 16}), vertex({x1, y1, 0}, n, {x1 / 16, y1 / 16})};
    if (facing > 0)
        m.indices = {0, 1, 2, 2, 1, 3};
    else
        m.indices = {0, 2, 1, 1, 2, 3};
    return m;
}

}  // namespace

render::MeshData ground_mesh_data(const ChunkMesh& mesh) {
    render::MeshData out;
    out.vertices.reserve(mesh.positions.size());
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const glm::vec4 b =
            i < mesh.biome.size() ? mesh.biome[i] : glm::vec4(0.5f, 0.0f, 0.0f, 0.0f);
        render::Vertex v = vertex(mesh.positions[i], mesh.normals[i], glm::vec2(b.x, b.y));
        // ("Up" the shader works out from the world's shape: TerrainLook.)
        v.tangent[0] = i < mesh.temperatures.size() ? mesh.temperatures[i] : 0.0f;
        v.tangent[1] = b.w;  // the paint layers: -1 paint layer 2 to 1 paint layer 1
        v.tangent[2] = b.z;  // painted ground: -1 sand to 1 rock
        v.tangent[3] = float(mesh.heights[i]);
        out.vertices.push_back(v);
    }
    out.indices = mesh.indices;
    return out;
}

// round: on a sphere, where the waves come from each point's place in the body (tangent xyz)
// rather than its face's uv, which doesn't meet the next face's at the edge.
render::MeshData water_mesh_data(const ChunkMesh& mesh, bool round) {
    render::MeshData out = chunk_mesh_data(mesh);
    for (size_t i = 0; i < out.vertices.size(); ++i) {  // the depth below, for the water shader
        render::Vertex& v = out.vertices[i];
        v.tangent[3] = float(mesh.heights[i]);
        if (round) {
            const glm::dvec3 p = mesh.origin + glm::dvec3(mesh.positions[i]);
            v.tangent[0] = float(p.x);
            v.tangent[1] = float(p.y);
            v.tangent[2] = float(p.z);
        }
    }
    return out;
}

render::MeshData chunk_mesh_data(const ChunkMesh& mesh) {
    render::MeshData out;
    out.vertices.reserve(mesh.positions.size());
    for (size_t i = 0; i < mesh.positions.size(); ++i)
        out.vertices.push_back(vertex(mesh.positions[i], mesh.normals[i],
                                      i < mesh.uvs.size() ? mesh.uvs[i] : glm::vec2(0.0f)));
    out.indices = mesh.indices;
    return out;
}

// A chunk's ground, and the water over it (if any of it is below the sea).
struct ChunkMeshes {
    render::MeshData ground;
    std::optional<render::MeshData> water;
};

struct TerrainStreamer::Entry {
    TerrainLeaf leaf;
    JobHandle job;                       // generating
    std::shared_ptr<ChunkMeshes> made;   // written by the job, read once it is done
    std::optional<ChunkMeshes> data;     // generated, not yet on the GPU
    std::optional<render::MeshId> mesh;  // on the GPU
    std::optional<render::MeshId> water;
    bool stale = false;  // the stamps changed it: made again, its old meshes drawn till then
    std::uint64_t last_wanted = 0;
    bool ready(bool gpu) const { return gpu ? mesh.has_value() : data.has_value() || mesh; }
};

TerrainStreamer::TerrainStreamer(const Body& body, const TerrainSettings& settings, JobSystem* jobs)
    : terrain_(body, settings), jobs_(jobs) {}

TerrainStreamer::~TerrainStreamer() {
    for (auto& [key, e] : cache_)
        if (e->job && jobs_) jobs_->wait(e->job);
}

TerrainStreamer::MeshKey TerrainStreamer::mesh_key(const TerrainLeaf& l) {
    std::uint64_t flags = 0;
    for (int i = 0; i < 4; ++i)
        if (l.coarser[size_t(i)]) flags |= std::uint64_t(1) << i;
    // (Levels from -16, a sphere's coarsest, to 47.)
    return (std::uint64_t(l.key.face) << 60) | (std::uint64_t(l.key.level + 16) << 54) |
           (std::uint64_t(std::uint32_t(l.key.x)) << 31) |
           (std::uint64_t(std::uint32_t(l.key.y)) << 4) | flags;
}

render::TerrainLook TerrainStreamer::look() const {
    render::TerrainLook out;
    const Body& body = terrain_.body();
    switch (body.shape.kind()) {
        case Shape::Kind::CurvedCylinder:
            out.shape = 1;
            break;
        case Shape::Kind::SphereOutside:
            out.shape = 2;
            break;
        case Shape::Kind::SphereInside:
            out.shape = 3;
            break;
        default:
            break;
    }
    out.center = body.origin;
    const TerrainSettings& t = terrain_.settings();
    if (t.climate) {
        out.climate = true;
        // Summer warmer, winter colder: half the swing either way.
        out.season_offset = float(std::clamp(summer_, -1.0, 1.0) * t.climate->season_swing * 0.5);
    }
    for (const Biome& b : t.biomes)
        out.biomes.push_back({float(b.temperature_min), float(b.temperature_max),
                              float(b.moisture_min), float(b.moisture_max), b.color, b.dry_color,
                              float(b.latitude_min), float(b.latitude_max)});
    // The layers' picture textures (6.0b), their maps in a material's order.
    const auto add = [&](int slot, const GroundTexture& g) {
        if (g.textures().empty()) return;  // (none, or all switched off)
        out.ground.push_back({slot,
                              float(g.tile),
                              {g.map("base_color"), g.map("metallic_roughness"), g.map("normal"),
                               g.map("occlusion"), g.map("emissive")}});
    };
    const std::pair<const char*, int> layers[] = {
        {"grass", render::kGroundSlotGrass},   {"dry_grass", render::kGroundSlotDryGrass},
        {"sand", render::kGroundSlotSand},     {"rock", render::kGroundSlotRock},
        {"snow", render::kGroundSlotSnow},     {"paint_1", render::kGroundSlotPaint1},
        {"paint_2", render::kGroundSlotPaint2}};
    for (const auto& [name, slot] : layers)
        if (const auto it = t.ground.find(name); it != t.ground.end()) add(slot, it->second);
    for (size_t i = 0; i < t.biomes.size() && i < size_t(render::kMaxTerrainBiomes); ++i) {
        add(render::ground_slot_biome(int(i), false), t.biomes[i].texture);
        add(render::ground_slot_biome(int(i), true), t.biomes[i].dry_texture);
    }
    return out;
}

bool TerrainStreamer::casts_shadow(const ChunkKey& key, const glm::dvec3& camera) const {
    const Shape::Kind kind = terrain_.body().shape.kind();
    if (kind == Shape::Kind::BoundedArea || kind == Shape::Kind::FlatCylinder) return true;
    // Within about 25 degrees of the camera's own frame.
    const Body& b = terrain_.body();
    return glm::dot(b.up(terrain_.chunk_origin(key)), b.up(camera)) > 0.9;
}

bool TerrainStreamer::sphere() const {
    const Shape::Kind kind = terrain_.body().shape.kind();
    return kind == Shape::Kind::SphereOutside || kind == Shape::Kind::SphereInside;
}

double TerrainStreamer::wrap_length() const {
    return terrain_.body().shape.kind() == Shape::Kind::FlatCylinder
               ? terrain_.body().shape.face_size().x
               : 0.0;
}

std::vector<TerrainLeaf> TerrainStreamer::choose(const glm::dvec3& camera) const {
    const Terrain& t = terrain_;
    const Shape& shape = t.body().shape;
    const glm::dvec2 size = shape.face_size();
    const double circumference = wrap_length();
    double range = range_;
    if (shape.kind() == Shape::Kind::CurvedCylinder ||
        shape.kind() == Shape::Kind::SphereInside)  // the far side is the sky
        range = std::max(range, 2.2 * shape.radius());

    // Where a chunk is drawn, and how big it is.
    const auto centre = [&](const ChunkKey& k, int wrap) {
        const double u = (double(k.x) + 0.5) / double(t.chunks_u(k.level));
        const double v = (double(k.y) + 0.5) / double(t.chunks_v(k.level));
        glm::dvec3 p = t.position(k.face, u, v, t.height(k.face, u, v));
        p.x += wrap * circumference;
        return p;
    };
    const auto extent = [&](const ChunkKey& k) {
        return std::max(size.x / double(t.chunks_u(k.level)), size.y / double(t.chunks_v(k.level)));
    };
    const auto distance = [&](const ChunkKey& k, int wrap) {
        return std::max(0.0, glm::length(camera - centre(k, wrap)) - 0.75 * extent(k));
    };

    // Split while near; the coarsest chunks out of range aren't drawn. (A sphere's coarsest
    // are whole faces, so the far side of a hollow world comes in a few big chunks.)
    const int top = t.min_level();
    std::vector<std::pair<ChunkKey, int>> stack;
    for (int f = 0; f < shape.faces(); ++f)
        for (int y = 0; y < t.chunks_v(top); ++y)
            for (int x = 0; x < t.chunks_u(top); ++x) {
                const ChunkKey k{f, top, x, y};
                int wrap = 0;
                if (circumference > 0.0) {
                    const double cx = centre(k, 0).x;
                    wrap = int(std::lround((camera.x - cx) / circumference));
                }
                if (distance(k, wrap) <= range) stack.emplace_back(k, wrap);
            }
    KeySet leaves;
    std::unordered_map<std::uint64_t, int> wrap_of_root;  // coarsest (x, y, face) -> wrap
    const auto root_id = [&](const ChunkKey& k) {
        const int shift = k.level - top;
        return (std::uint64_t(k.face) << 48) | (std::uint64_t(k.x >> shift) << 24) |
               std::uint64_t(k.y >> shift);
    };
    while (!stack.empty()) {
        const auto [k, wrap] = stack.back();
        stack.pop_back();
        wrap_of_root[root_id(k)] = wrap;
        if (k.level < t.max_level() && distance(k, wrap) < detail_ * extent(k)) {
            for (const ChunkKey& c : t.children(k)) stack.emplace_back(c, wrap);
        } else {
            leaves.insert(k);
        }
    }

    // The leaf covering a chunk's place (it or an ancestor), if any.
    const auto covering = [&](ChunkKey k) -> std::optional<ChunkKey> {
        while (true) {
            if (leaves.contains(k)) return k;
            if (k.level == t.min_level()) return std::nullopt;
            k = t.parent(k);
        }
    };
    // No two touching leaves more than one level apart: split the coarser until so.
    for (bool changed = true; changed;) {
        changed = false;
        for (const ChunkKey& leaf : std::vector<ChunkKey>(leaves.begin(), leaves.end())) {
            if (!leaves.contains(leaf)) continue;
            for (int e = 0; e < 4; ++e) {
                const std::optional<ChunkKey> n = t.neighbour(leaf, ChunkEdge(e));
                if (!n) continue;
                const std::optional<ChunkKey> c = covering(*n);
                if (c && c->level < leaf.level - 1) {
                    leaves.erase(*c);
                    for (const ChunkKey& child : t.children(*c)) leaves.insert(child);
                    changed = true;
                }
            }
        }
    }

    std::vector<TerrainLeaf> out;
    out.reserve(leaves.size());
    for (const ChunkKey& k : leaves) {
        TerrainLeaf leaf{k, {}, wrap_of_root[root_id(k)]};
        for (int e = 0; e < 4; ++e) {
            const std::optional<ChunkKey> n = t.neighbour(k, ChunkEdge(e));
            if (!n || n->level == t.min_level() || leaves.contains(*n)) continue;
            const ChunkKey p = t.parent(*n);
            leaf.coarser[size_t(e)] = leaves.contains(p);
        }
        out.push_back(leaf);
    }
    return out;
}

void TerrainStreamer::update(const glm::dvec3& camera, render::Renderer* renderer, bool wait) {
    ++tick_;
    wanted_ = choose(camera);
    const bool gpu = renderer != nullptr;
    if (renderer && !walls_uploaded_) upload_walls(*renderer);

    // Start what's missing, nearest first, with a bounded number of jobs in flight (so fast
    // travel doesn't queue up chunks it has long left behind).
    size_t in_flight = 0;
    for (const auto& [key, e] : cache_)
        if (e->job) ++in_flight;
    std::vector<std::pair<double, Entry*>> missing;
    const double circumference = wrap_length();
    for (const TerrainLeaf& leaf : wanted_) {
        std::unique_ptr<Entry>& e = cache_[mesh_key(leaf)];
        if (!e) {
            e = std::make_unique<Entry>();
            e->leaf = leaf;
        }
        e->last_wanted = tick_;
        if (e->job || (!e->stale && (e->data || e->mesh))) continue;
        const glm::dvec3 at =
            terrain_.chunk_origin(leaf.key) + glm::dvec3(leaf.wrap * circumference, 0.0, 0.0);
        missing.emplace_back(glm::length(at - camera), e.get());
    }
    std::sort(missing.begin(), missing.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [distance, e] : missing) {
        if (jobs_ && !wait && in_flight >= kMaxJobs) break;
        e->made = std::make_shared<ChunkMeshes>();
        auto made = e->made;
        const Terrain* terrain = &terrain_;
        const TerrainLeaf l = e->leaf;
        const bool round = sphere();
        auto make = [terrain, l, made, round] {
            made->ground = ground_mesh_data(terrain->mesh(l.key, l.coarser));
            if (const auto water = terrain->water_mesh(l.key, l.coarser))
                made->water = water_mesh_data(*water, round);
        };
        if (jobs_) {
            e->job = jobs_->submit([make](const JobContext&) { make(); });
            ++in_flight;
        } else {
            make();
            e->data = std::move(*e->made);
            e->made.reset();
        }
    }
    for (const TerrainLeaf& leaf : drawn_)  // kept while the new choice isn't ready
        if (const auto it = cache_.find(mesh_key(leaf)); it != cache_.end())
            it->second->last_wanted = tick_;

    // Collect finished jobs, and upload.
    size_t uploads = 0;
    for (auto& [key, e] : cache_) {
        if (e->job) {
            if (wait && e->last_wanted == tick_) jobs_->wait(e->job);
            if (!e->job->done()) continue;
            jobs_->wait(e->job);  // (rethrows a job's exception)
            e->job.reset();
            e->data = std::move(*e->made);
            e->made.reset();
            e->stale = false;
        }
        if (renderer && e->data && e->last_wanted == tick_ &&
            (wait || uploads < kUploadsPerUpdate)) {
            if (e->mesh) renderer->free_mesh(*e->mesh);  // made again (the stamps changed)
            if (e->water) renderer->free_mesh(*e->water);
            e->water.reset();
            e->mesh = renderer->upload_mesh(e->data->ground);
            if (e->data->water) e->water = renderer->upload_mesh(*e->data->water);
            e->data.reset();
            ++uploads;
        }
    }

    // Draw the new choice once all of it is ready.
    const bool complete = std::all_of(wanted_.begin(), wanted_.end(), [&](const TerrainLeaf& l) {
        return cache_.at(mesh_key(l))->ready(gpu);
    });
    if (complete) drawn_ = wanted_;

    // Forget the longest-unwanted beyond the limit (never what's wanted or drawn).
    if (cache_.size() > cache_limit_) {
        std::vector<std::pair<std::uint64_t, MeshKey>> old;
        for (const auto& [key, e] : cache_)
            if (e->last_wanted < tick_ && !e->job) old.emplace_back(e->last_wanted, key);
        std::sort(old.begin(), old.end());
        for (const auto& [when, key] : old) {
            if (cache_.size() <= cache_limit_) break;
            Entry& e = *cache_.at(key);
            if (e.mesh && renderer) renderer->free_mesh(*e.mesh);
            if (e.water && renderer) renderer->free_mesh(*e.water);
            cache_.erase(key);
        }
    }
}

std::vector<render::DrawItem> TerrainStreamer::draws(const glm::dvec3& origin) const {
    std::vector<render::DrawItem> out;
    const double circumference = wrap_length();
    // The terrain's material: the season's snow, autumn and dryness, and its levels.
    const double summer = std::clamp(summer_, -1.0, 1.0), turn = std::clamp(autumn_, -1.0, 1.0);
    const auto smooth = [](double lo, double hi, double x) {
        const double t = std::clamp((x - lo) / (hi - lo), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    const double snow = smooth(0.25, 0.9, -summer);
    const double autumn = std::max(turn, 0.0) * (1.0 - snow);
    const double dry = smooth(0.3, 1.0, summer);
    const glm::vec4 look(float(snow), float(autumn), float(dry), 1.0f);
    const TerrainSettings& ts = terrain_.settings();
    const glm::vec3 levels(float(ts.snow_line), float(ts.sea_level), 0.0f);
    const bool round = sphere();
    // The ground nearest first, so the depth test turns away what is hidden behind it before
    // it is shaded; the water (blended) farthest first, after it.
    std::vector<std::pair<double, render::DrawItem>> ground, water;
    for (const TerrainLeaf& leaf : drawn_) {
        const auto it = cache_.find(mesh_key(leaf));
        if (it == cache_.end() || !it->second->mesh) continue;
        const glm::dvec3 at = terrain_.chunk_origin(leaf.key) +
                              glm::dvec3(leaf.wrap * circumference, 0.0, 0.0) - origin;
        const double distance = glm::length(at);
        render::DrawItem d;
        d.mesh = *it->second->mesh;
        d.model = glm::translate(glm::mat4(1.0f), glm::vec3(at));
        d.terrain = true;
        d.color = look;
        d.emissive = levels;
        d.casts_shadow = casts_shadow(leaf.key, origin);
        ground.emplace_back(distance, d);
        if (it->second->water) {
            render::DrawItem w;
            w.mesh = *it->second->water;
            w.model = d.model;
            w.water = true;
            w.casts_shadow = false;
            if (round) w.emissive.x = 1.0f;  // waves from each point's place (water_mesh_data)
            water.emplace_back(distance, w);
        }
    }
    const auto nearer = [](const auto& a, const auto& b) { return a.first < b.first; };
    std::sort(ground.begin(), ground.end(), nearer);
    std::sort(water.begin(), water.end(),
              [&](const auto& a, const auto& b) { return nearer(b, a); });
    for (const auto& [distance, d] : ground) out.push_back(d);
    for (const auto& [distance, w] : water) out.push_back(w);
    // The end walls (a flat-wrap cylinder's on either side of the camera too).
    const TerrainSettings& s = terrain_.settings();
    for (const Wall& w : walls_) {
        render::DrawItem d;
        d.mesh = w.mesh;
        d.roughness = 0.9f;
        switch (s.wall) {
            case WallLook::Cliff:
                d.color = {0.42f, 0.38f, 0.33f, 1.0f};
                break;
            case WallLook::Fortification:
                d.color = {0.66f, 0.63f, 0.57f, 1.0f};
                break;
            case WallLook::Barrier:
                d.color = {0.15f, 0.35f, 0.6f, 1.0f};
                d.emissive = {0.35f, 0.75f, 1.0f};
                d.emissive_strength = 1.5f;
                d.casts_shadow = false;
                break;
        }
        const int copies = circumference > 0.0 ? 1 : 0;
        const int centre =
            circumference > 0.0 ? int(std::lround((origin.x - w.at.x) / circumference)) : 0;
        for (int k = centre - copies; k <= centre + copies; ++k) {
            d.model = glm::translate(
                glm::mat4(1.0f), glm::vec3(w.at + glm::dvec3(k * circumference, 0, 0) - origin));
            out.push_back(d);
        }
    }
    return out;
}

TerrainStreamStats TerrainStreamer::stats() const {
    TerrainStreamStats s;
    s.wanted = wanted_.size();
    s.drawn = drawn_.size();
    s.cached = cache_.size();
    for (const auto& [key, e] : cache_)
        if (e->job) ++s.generating;
    s.complete = !wanted_.empty() && drawn_.size() == wanted_.size() &&
                 std::equal(wanted_.begin(), wanted_.end(), drawn_.begin(),
                            [](const TerrainLeaf& a, const TerrainLeaf& b) {
                                return a.key == b.key && a.coarser == b.coarser && a.wrap == b.wrap;
                            });
    return s;
}

void TerrainStreamer::set_stamps(std::vector<TerrainStamp> stamps) {
    const std::vector<TerrainStamp>& old = terrain_.stamps();
    size_t same = 0;
    while (same < old.size() && same < stamps.size() && old[same] == stamps[same]) ++same;
    if (same == old.size() && same == stamps.size()) return;
    // The stamps from the first that differs on change the ground (order matters).
    std::vector<TerrainStamp> changed(old.begin() + std::ptrdiff_t(same), old.end());
    changed.insert(changed.end(), stamps.begin() + std::ptrdiff_t(same), stamps.end());
    for (auto& [key, e] : cache_)  // jobs read the terrain being replaced
        if (e->job && jobs_) {
            jobs_->wait(e->job);
            e->job.reset();
            e->made.reset();
        }
    terrain_ = Terrain(terrain_.body(), terrain_.settings(), std::move(stamps));
    for (auto& [key, e] : cache_) {
        bool touched = false;
        for (const TerrainStamp& s : changed) touched = touched || terrain_.touches(e->leaf.key, s);
        if (!touched) continue;
        e->stale = true;
        e->data.reset();
    }
}

void TerrainStreamer::release(render::Renderer& renderer) {
    for (auto& [key, e] : cache_) {
        if (e->water) {
            renderer.free_mesh(*e->water);
            e->water.reset();
        }
        if (e->mesh) {
            renderer.free_mesh(*e->mesh);
            e->mesh.reset();
        }
    }
    for (const Wall& w : walls_) renderer.free_mesh(w.mesh);
    walls_.clear();
    walls_uploaded_ = false;
    drawn_.clear();
}

void TerrainStreamer::upload_walls(render::Renderer& renderer) {
    walls_uploaded_ = true;
    const Body& b = terrain_.body();
    const Shape& shape = b.shape;
    const double half = shape.face_size().y / 2.0;
    const TerrainSettings& s = terrain_.settings();
    if (shape.kind() == Shape::Kind::CurvedCylinder) {
        // Discs closing the tube, facing in.
        walls_.push_back({renderer.upload_mesh(disc(shape.radius(), 1.0f)),
                          b.origin + glm::dvec3(0.0, 0.0, -half)});
        walls_.push_back({renderer.upload_mesh(disc(shape.radius(), -1.0f)),
                          b.origin + glm::dvec3(0.0, 0.0, half)});
    } else if (shape.kind() == Shape::Kind::FlatCylinder) {
        const double w = shape.face_size().x;
        const double low = std::min(-s.ocean_depth, s.base - s.height_scale) - 20.0;
        const double high = s.wall_height + 60.0;
        walls_.push_back({renderer.upload_mesh(wall(w, low, high, 1.0f)),
                          b.origin + glm::dvec3(0.0, 0.0, -half)});
        walls_.push_back({renderer.upload_mesh(wall(w, low, high, -1.0f)),
                          b.origin + glm::dvec3(0.0, 0.0, half)});
    }
}

}  // namespace midgard
