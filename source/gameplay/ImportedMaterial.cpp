#include <run3/gameplay/ImportedMaterial.hpp>
#include <assimp/material.h>
#include <assimp/GltfMaterial.h>
#include <algorithm>
#include <cmath>

namespace run3::gameplay {
rendering::MaterialDescription importedMaterial(
    const aiMaterial &material, const ImportedTextureResolver &resolve) {
  rendering::MaterialDescription result;
  aiString name;
  material.Get(AI_MATKEY_NAME, name);
  result.name = name.C_Str();
  aiColor4D colour(1, 1, 1, 1);
  if (material.Get(AI_MATKEY_BASE_COLOR, colour) != AI_SUCCESS)
    material.Get(AI_MATKEY_COLOR_DIFFUSE, colour);
  result.diffuse = {colour.r, colour.g, colour.b, colour.a};
  float opacity = 1;
  // Assimp's glTF importer also exposes baseColor.a as OPACITY. It is an
  // authoritative alpha value, not a second multiplier of the same factor.
  if (material.Get(AI_MATKEY_OPACITY, opacity) == AI_SUCCESS)
    result.diffuse[3] = opacity;
  aiColor3D specular(0.025F, 0.025F, 0.025F), emissive(0, 0, 0);
  material.Get(AI_MATKEY_COLOR_SPECULAR, specular);
  material.Get(AI_MATKEY_COLOR_EMISSIVE, emissive);
  result.specular = {specular.r, specular.g, specular.b};
  result.emissive = {emissive.r, emissive.g, emissive.b};
  material.Get(AI_MATKEY_SHININESS, result.shininess);
  result.roughness = rendering::roughnessFromShininess(result.shininess);
  if (material.Get(AI_MATKEY_ROUGHNESS_FACTOR, result.roughness) != AI_SUCCESS &&
      material.GetTextureCount(aiTextureType_DIFFUSE_ROUGHNESS)) result.roughness = 1;
  if (material.Get(AI_MATKEY_METALLIC_FACTOR, result.metallic) != AI_SUCCESS &&
      material.GetTextureCount(aiTextureType_METALNESS)) result.metallic = 1;
  result.roughness = std::clamp(result.roughness, 0.045F, 1.0F);
  result.metallic = std::clamp(result.metallic, 0.0F, 1.0F);
  int twoSided = 0, shading = aiShadingMode_Phong;
  material.Get(AI_MATKEY_TWOSIDED, twoSided);
  material.Get(AI_MATKEY_SHADING_MODEL, shading);
  result.doubleSided = twoSided != 0;
  result.lighting = shading != aiShadingMode_Unlit;
  const auto texture = [&](aiTextureType type, bool srgb = false) {
    aiString path;
    unsigned uv = 0;
    if (material.GetTexture(type, 0, &path, nullptr, &uv) != AI_SUCCESS)
      return std::string{};
    if (uv != 0)
      result.compatibilityNotes.push_back("imported texture uses UV" + std::to_string(uv) +
          "; material sampling currently uses UV0");
    return resolve(path.C_Str(), srgb);
  };
  result.diffuseMap.name = texture(aiTextureType_BASE_COLOR, true);
  if (result.diffuseMap.name.empty()) result.diffuseMap.name = texture(aiTextureType_DIFFUSE, true);
  result.normalMap.name = texture(aiTextureType_NORMALS);
  if (result.normalMap.name.empty()) result.normalMap.name = texture(aiTextureType_NORMAL_CAMERA);
  result.specularMap.name = texture(aiTextureType_SPECULAR);
  result.aoMap.name = texture(aiTextureType_AMBIENT_OCCLUSION);
  if (result.aoMap.name.empty()) result.aoMap.name = texture(aiTextureType_LIGHTMAP);
  result.emissiveMap.name = texture(aiTextureType_EMISSION_COLOR, true);
  if (result.emissiveMap.name.empty()) result.emissiveMap.name = texture(aiTextureType_EMISSIVE, true);
  aiString alphaMode;
  material.Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode);
  if (std::string(alphaMode.C_Str()) == "MASK") {
    result.surface = rendering::Surface::Cutout;
    material.Get(AI_MATKEY_GLTF_ALPHACUTOFF, result.alphaCutoff);
  } else if (std::string(alphaMode.C_Str()) == "BLEND" || result.diffuse[3] < 0.999F) {
    result.surface = rendering::Surface::Transparent;
  }
  return result;
}
}
