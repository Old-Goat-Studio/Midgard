// SPDX-License-Identifier: Apache-2.0
#include "midgard/materials.h"

#include <cstring>
#include <stdexcept>

namespace midgard {

std::string MaterialCache::key(const Material& material) {
    std::string key;
    for (const std::string& t : material.textures) key += t + '\n';
    for (const std::string& t : material.shader_textures) key += t + '\n';
    return key;
}

std::vector<std::string> MaterialCache::upload(const Scene& scene, render::Renderer& renderer,
                                               const Read& read) {
    std::vector<std::string> errors;
    for (entt::entity e : scene.registry.view<const Material>()) {
        const Material& m = scene.registry.get<Material>(e);
        if (!m.shader.empty() && !shaders_.contains(m.shader)) {
            // Made again after a change (forget): its pipelines replaced in place, so the last
            // working version stays if the new one can't be used.
            const auto old = stale_shaders_.find(m.shader);
            const render::ShaderId before =
                old != stale_shaders_.end() ? old->second : render::kErrorShader;
            render::ShaderId id = before;
            try {
                const std::vector<uint8_t> bytes = read(m.shader);
                if (bytes.size() % 4 != 0) throw std::runtime_error("it isn't SPIR-V");
                std::vector<uint32_t> words(bytes.size() / 4);
                std::memcpy(words.data(), bytes.data(), bytes.size());
                const bool made =
                    before != render::kErrorShader
                        ? renderer.replace_surface_shader(before, words)
                        : (id = renderer.create_surface_shader(words)) != render::kErrorShader;
                if (!made)
                    errors.push_back("surface shader '" + m.shader + "': the GPU can't use it" +
                                     (before != render::kErrorShader ? " (its last version is kept)"
                                                                     : " (drawn magenta)"));
            } catch (const std::exception& ex) {
                errors.push_back("surface shader '" + m.shader + "': " + ex.what() +
                                 (before != render::kErrorShader ? " (its last version is kept)"
                                                                 : " (drawn magenta)"));
            }
            shaders_.emplace(m.shader, id);
            if (old != stale_shaders_.end()) stale_shaders_.erase(old);
        }
        if (!m.textured() || materials_.contains(key(m))) continue;
        render::MaterialTextures set;
        render::TextureId* slots[9] = {
            &set.base_color,     &set.metallic_roughness, &set.normal,
            &set.occlusion,      &set.emissive,           &set.shader_maps[0],
            &set.shader_maps[1], &set.shader_maps[2],     &set.shader_maps[3]};
        for (size_t i = 0; i < 9; ++i) {
            const std::string& texture = i < 5 ? m.textures[i] : m.shader_textures[i - 5];
            if (texture.empty() || failed_.contains(texture)) continue;
            if (const auto it = textures_.find(texture); it != textures_.end()) {
                *slots[i] = it->second;
                continue;
            }
            try {
                const std::vector<uint8_t> bytes = read(texture);
                *slots[i] = textures_.emplace(texture, renderer.upload_ktx2(bytes)).first->second;
            } catch (const std::exception& ex) {
                failed_.insert(texture);
                errors.push_back("texture '" + texture + "': " + ex.what());
            }
        }
        materials_.emplace(key(m), renderer.create_material(set));
    }
    return errors;
}

void MaterialCache::apply(const Material& material, render::DrawItem& draw) const {
    draw.casts_shadow = draw.casts_shadow && material.casts_shadow;
    draw.alpha_cutoff = material.alpha_cutoff;
    if (!material.shader.empty()) {
        const auto it = shaders_.find(material.shader);
        draw.shader = it != shaders_.end() ? it->second : render::kErrorShader;
        draw.settings = material.shader_values;  // (the scene's own: kept while it draws)
    }
    if (!material.textured()) return;
    if (const auto it = materials_.find(key(material)); it != materials_.end())
        draw.material = it->second;
}

void MaterialCache::forget(const std::string& texture) {
    // (The old texture stays on the GPU until the renderer goes; edits are rare.)
    textures_.erase(texture);
    if (const auto it = shaders_.find(texture); it != shaders_.end()) {
        // A surface shader: made again on the next upload, in place of the one it had.
        if (it->second != render::kErrorShader) stale_shaders_[texture] = it->second;
        shaders_.erase(it);
    }
    failed_.erase(texture);
    const std::string line = texture + '\n';
    for (auto it = materials_.begin(); it != materials_.end();) {
        const std::string& k = it->first;
        bool uses = false;
        for (size_t at = 0; !uses && (at = k.find(line, at)) != std::string::npos; ++at)
            uses = at == 0 || k[at - 1] == '\n';
        it = uses ? materials_.erase(it) : std::next(it);
    }
}

void MaterialCache::clear() {
    textures_.clear();
    materials_.clear();
    shaders_.clear();
    stale_shaders_.clear();
    failed_.clear();
}

}  // namespace midgard
