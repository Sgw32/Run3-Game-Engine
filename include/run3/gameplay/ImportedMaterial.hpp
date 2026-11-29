#pragma once
#include <run3/rendering/Lighting.hpp>
#include <functional>
struct aiMaterial;

namespace run3::gameplay {
using ImportedTextureResolver = std::function<std::string(const std::string&, bool srgb)>;
// Resolves source paths (including *N embedded textures) before Assimp releases
// the scene. Texture names returned by the resolver are scoped Ogre resources.
rendering::MaterialDescription importedMaterial(
    const aiMaterial &material, const ImportedTextureResolver &texture);
}
