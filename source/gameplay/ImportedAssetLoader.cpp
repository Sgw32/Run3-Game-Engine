#include <run3/gameplay/ImportedAssetLoader.hpp>
#include <run3/gameplay/ImportedMaterial.hpp>
#include <run3/rendering/OgreLighting.hpp>
#include <AssimpLoader.h>
#include <assimp/material.h>
#include <assimp/GltfMaterial.h>
#include <OgreArchive.h>
#include <OgreImage.h>
#include <OgreDataStream.h>
#include <OgreLogManager.h>
#include <OgreMaterialManager.h>
#include <OgreMeshManager.h>
#include <OgreResourceGroupManager.h>
#include <OgreSubMesh.h>
#include <OgreHardwareVertexBuffer.h>
#include <OgreTextureManager.h>
#include <OgreSkeletonManager.h>
#include <OgreSkeleton.h>
#include <cctype>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace run3::gameplay {
namespace fs = std::filesystem;
struct ImportedAssetLoader::Impl {
  const AppPaths &paths;
  std::string group;
  rendering::LightingSettings lighting;
  std::unordered_map<std::string, Ogre::MeshPtr> meshes;
  std::unordered_set<std::string> materials;
  unsigned nextImport{};

  fs::path physicalFile(const std::string &name) const {
    auto file = paths.contentPath(fs::u8path(name));
    if (fs::is_regular_file(file)) return file;
    auto info = Ogre::ResourceGroupManager::getSingleton().findResourceFileInfo(group, name);
    for (const auto &item : *info)
      if (item.archive->getType() == "FileSystem") {
        file = fs::u8path(item.archive->getName()) / fs::u8path(item.filename);
        if (fs::is_regular_file(file)) return file;
      }
    return {};
  }

  Ogre::MeshPtr load(const std::string &source) {
    auto extension = fs::u8path(source).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".mesh")
      return Ogre::MeshManager::getSingleton().load(source, group);
    if (const auto found = meshes.find(source); found != meshes.end()) return found->second;
    const auto file = physicalFile(source);
    const auto prefix = "Run3/Imported/" + std::to_string(nextImport++) + "/" + source;
    auto mesh = Ogre::MeshManager::getSingleton().createManual(prefix, group);
    std::unordered_map<std::string, rendering::MaterialDescription> descriptions;
    std::unordered_map<std::string, Ogre::Image> images;
    std::unordered_map<std::string, std::string> textures;
    const auto image = [&](const std::string &reference, const aiScene &scene) -> Ogre::Image& {
      if (auto found = images.find(reference); found != images.end()) return found->second;
      Ogre::Image decoded;
      if (const auto *embedded = scene.GetEmbeddedTexture(reference.c_str())) {
        if (embedded->mHeight == 0) {
          Ogre::DataStreamPtr bytes(new Ogre::MemoryDataStream(
              embedded->pcData, embedded->mWidth, false, true));
          decoded.load(bytes, embedded->achFormatHint);
        } else {
          const auto count = static_cast<std::size_t>(embedded->mWidth) * embedded->mHeight;
          auto *pixels = OGRE_ALLOC_T(Ogre::uchar, count * 4, Ogre::MEMCATEGORY_GENERAL);
          for (std::size_t i = 0; i < count; ++i) {
            pixels[i * 4] = embedded->pcData[i].r;
            pixels[i * 4 + 1] = embedded->pcData[i].g;
            pixels[i * 4 + 2] = embedded->pcData[i].b;
            pixels[i * 4 + 3] = embedded->pcData[i].a;
          }
          decoded.loadDynamicImage(pixels, embedded->mWidth, embedded->mHeight,
                                   1, Ogre::PF_BYTE_RGBA, true);
        }
      } else {
        std::string normalized = reference;
        std::replace(normalized.begin(), normalized.end(), '\\', '/');
        const fs::path relative = fs::u8path(normalized);
        const fs::path adjacent = file.empty() ? fs::path{} : file.parent_path() / relative;
        if (!adjacent.empty() && fs::is_regular_file(adjacent)) {
          std::ifstream stream(adjacent, std::ios::binary);
          Ogre::DataStreamPtr bytes(new Ogre::FileStreamDataStream(
              adjacent.filename().string(), &stream, false));
          decoded.load(bytes, adjacent.extension().string().substr(1));
        } else {
          auto &resources = Ogre::ResourceGroupManager::getSingleton();
          auto name = (fs::u8path(source).parent_path() / relative).generic_string();
          if (!resources.resourceExists(group, name)) name = normalized;
          if (!resources.resourceExists(group, name)) name = relative.filename().string();
          decoded.load(resources.openResource(name, group), relative.extension().string().substr(1));
        }
      }
      return images.emplace(reference, std::move(decoded)).first->second;
    };
    const auto upload = [&](const std::string &key, const Ogre::Image &decoded, bool srgb) {
      const auto name = prefix + "/Texture/" + std::to_string(textures.size());
      Ogre::TextureManager::getSingleton().loadImage(
          name, group, decoded, Ogre::TEX_TYPE_2D, Ogre::MIP_DEFAULT, 1.0F, false,
          Ogre::PF_UNKNOWN, srgb && (lighting.pipeline == rendering::LightingPipeline::Pbr ||
                                   lighting.pipeline == rendering::LightingPipeline::Deferred));
      textures.emplace(key, name);
      return name;
    };
    AssimpLoader loader;
    AssimpLoader::Options options;
    options.params = AssimpLoader::LP_QUIET_MODE;
    options.materialResolver = [&](unsigned index, const aiMaterial &input, const aiScene &scene) {
      const auto name = prefix + "/Material/" + std::to_string(index);
      if (auto existing = Ogre::MaterialManager::getSingleton().getByName(name, group)) return existing;
      const auto resolve = [&](const std::string &reference, bool srgb) {
        const auto key = reference + (srgb ? "/srgb" : "/linear");
        if (auto found = textures.find(key); found != textures.end()) return found->second;
        try {
          return upload(key, image(reference, scene), srgb);
        } catch (const std::exception &error) {
          Ogre::LogManager::getSingleton().logWarning("Import '" + source + "': texture '" +
              reference + "' unavailable: " + error.what());
          return std::string{};
        }
      };
      auto description = importedMaterial(input, resolve);
      description.name = name;
      for (const auto &note : description.compatibilityNotes)
        Ogre::LogManager::getSingleton().logWarning("Import '" + source + "': " + note);
      // FBX/OBJ often supply opacity separately rather than in base-color A.
      aiString opacity, base;
      input.GetTexture(aiTextureType_OPACITY, 0, &opacity);
      if (input.GetTexture(aiTextureType_BASE_COLOR, 0, &base) != AI_SUCCESS)
        input.GetTexture(aiTextureType_DIFFUSE, 0, &base);
      aiString alphaMode;
      if (base.length && input.Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) != AI_SUCCESS &&
          description.surface == rendering::Surface::Opaque) {
        try {
          const auto &colour = image(base.C_Str(), scene);
          if (colour.getHasAlpha() && !Ogre::PixelUtil::isCompressed(colour.getFormat())) {
            bool transparent = false;
            for (unsigned y = 0; y < colour.getHeight() && !transparent; ++y)
              for (unsigned x = 0; x < colour.getWidth(); ++x)
                if (colour.getColourAt(x, y, 0).a < 0.999F) { transparent = true; break; }
            if (transparent) description.surface = rendering::Surface::Transparent;
          }
        } catch (const std::exception &) {} // Already diagnosed by the texture resolver.
      }
      if (opacity.length) {
        try {
          const auto &alpha = image(opacity.C_Str(), scene);
          const auto *colour = base.length ? &image(base.C_Str(), scene) : nullptr;
          Ogre::Image packed(Ogre::PF_BYTE_RGBA, alpha.getWidth(), alpha.getHeight());
          for (unsigned y = 0; y < packed.getHeight(); ++y)
            for (unsigned x = 0; x < packed.getWidth(); ++x) {
              auto c = colour ? colour->getColourAt(x * colour->getWidth() / packed.getWidth(),
                  y * colour->getHeight() / packed.getHeight(), 0) : Ogre::ColourValue::White;
              c.a *= alpha.getColourAt(x, y, 0).r;
              packed.setColourAt(c, x, y, 0);
            }
          description.diffuseMap.name = upload(name + "/RGBA", packed, true);
          if (description.surface != rendering::Surface::Cutout)
            description.surface = rendering::Surface::Transparent;
        } catch (const std::exception &error) {
          Ogre::LogManager::getSingleton().logWarning("Import opacity fallback: " + std::string(error.what()));
        }
      }
      // Ogre expects G=roughness, B=metallic, including their scalar factors.
      aiString metal, rough;
      input.GetTexture(aiTextureType_METALNESS, 0, &metal);
      input.GetTexture(aiTextureType_DIFFUSE_ROUGHNESS, 0, &rough);
      if (metal.length || rough.length) {
        try {
          const Ogre::Image *m = metal.length ? &image(metal.C_Str(), scene) : nullptr;
          const Ogre::Image *r = rough.length ? &image(rough.C_Str(), scene) : nullptr;
          const auto *size = r ? r : m;
          Ogre::Image packed(Ogre::PF_BYTE_RGBA, size->getWidth(), size->getHeight());
          const auto sample = [](const Ogre::Image *map, unsigned x, unsigned y,
                                 unsigned width, unsigned height, unsigned channel) {
            if (!map) return 1.0F;
            const auto c = map->getColourAt(x * map->getWidth() / width,
                                           y * map->getHeight() / height, 0);
            return channel == 1 ? c.g : channel == 2 ? c.b : c.r;
          };
          const bool combined = metal.length && rough.length && metal == rough;
          for (unsigned y = 0; y < packed.getHeight(); ++y)
            for (unsigned x = 0; x < packed.getWidth(); ++x)
              packed.setColourAt(Ogre::ColourValue(1,
                  sample(r, x, y, packed.getWidth(), packed.getHeight(), combined ? 1U : 0U) * description.roughness,
                  sample(m, x, y, packed.getWidth(), packed.getHeight(), combined ? 2U : 0U) * description.metallic), x, y, 0);
          description.metalRoughnessMap.name = upload(name + "/MR", packed, false);
        } catch (const std::exception &error) {
          Ogre::LogManager::getSingleton().logWarning("Import MR texture fallback: " + std::string(error.what()));
        }
      }
      descriptions.emplace(name, description);
      return Ogre::MaterialManager::getSingleton().create(name, group);
    };
    Ogre::SkeletonPtr skeleton;
    try {
      bool loaded;
      if (!file.empty()) loaded = loader.load(file.u8string(), mesh.get(), skeleton, options);
      else loaded = loader.load(Ogre::ResourceGroupManager::getSingleton().openResource(source, group),
                                extension.substr(1), mesh.get(), skeleton, options);
      if (!loaded || mesh->getNumSubMeshes() == 0)
        throw std::runtime_error("Assimp could not import model '" + source + "'");
      bool tangents = false;
      try {
        unsigned short src{}, dest{};
        if (!mesh->suggestTangentVectorBuildParams(Ogre::VES_TANGENT, src, dest))
          mesh->buildTangentVectors(Ogre::VES_TANGENT, src, dest);
        tangents = true;
      } catch (const Ogre::Exception &) {}
      std::unordered_set<std::string> configured;
      for (auto *sub : mesh->getSubMeshes()) {
        const auto original = sub->getMaterialName();
        auto description = descriptions.at(original);
        const auto *vertices = sub->useSharedVertices ? mesh->sharedVertexData : sub->vertexData;
        const bool normals = vertices->vertexDeclaration->findElementBySemantic(Ogre::VES_NORMAL) != nullptr;
        const bool uv = vertices->vertexDeclaration->findElementBySemantic(Ogre::VES_TEXTURE_COORDINATES) != nullptr;
        if (!normals || (!uv && lighting.pipeline == rendering::LightingPipeline::Pbr)) description.lighting = false;
        if (!uv) {
          description.diffuseMap.name.clear(); description.normalMap.name.clear();
          description.metalRoughnessMap.name.clear(); description.aoMap.name.clear();
          description.specularMap.name.clear(); description.emissiveMap.name.clear();
        }
        description.name += std::string(normals ? "/lit" : "/unlit") + (uv ? "/uv" : "/solid");
        if (configured.insert(description.name).second) {
          auto material = Ogre::MaterialManager::getSingleton().create(description.name, group);
          rendering::OgreLighting::configureMaterial(*material, description, lighting, tangents);
          materials.insert(description.name);
        }
        sub->setMaterialName(description.name, group);
      }
      mesh->load();
      meshes.emplace(source, mesh);
      Ogre::LogManager::getSingleton().logMessage("Assimp imported '" + source + "': " +
          std::to_string(mesh->getNumSubMeshes()) + " submeshes, pipeline=" +
          std::string(rendering::pipelineName(lighting.pipeline)));
      return mesh;
    } catch (...) {
      Ogre::MeshManager::getSingleton().remove(mesh);
      if (skeleton) Ogre::SkeletonManager::getSingleton().remove(skeleton);
      throw;
    }
  }
};

ImportedAssetLoader::ImportedAssetLoader(const AppPaths &paths, std::string group,
    rendering::LightingSettings lighting)
    : impl_(std::make_unique<Impl>(Impl{paths, std::move(group), lighting, {}, {}, 0})) {}
ImportedAssetLoader::~ImportedAssetLoader() = default;
Ogre::MeshPtr ImportedAssetLoader::load(const std::string &source) { return impl_->load(source); }
bool ImportedAssetLoader::ownsMaterial(const std::string &name) const { return impl_->materials.count(name) != 0; }
}
