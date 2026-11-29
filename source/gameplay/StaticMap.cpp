#include <run3/gameplay/StaticMap.hpp>
#include <run3/rendering/Environment.hpp>
#include <run3/rendering/OgreLighting.hpp>
#include <run3/rendering/OgreResourceCleanup.hpp>
#include <OgreLight.h>

#include <run3/content/MapDefinition.hpp>
#include <run3/core/Log.hpp>
#include <run3/gameplay/EntityRegistry.hpp>
#include <run3/gameplay/LegacyMaterialCatalog.hpp>
#include <run3/gameplay/MapRuntimeAdapter.hpp>
#include <run3/gameplay/ImportedAssetLoader.hpp>

#include <OgreAxisAlignedBox.h>
#include <OgreEntity.h>
#include <OgreDataStream.h>
#include <OgreHardwareBufferManager.h>
#include <OgreHardwareIndexBuffer.h>
#include <OgreHardwareVertexBuffer.h>
#include <OgreLogManager.h>
#include <OgreLog.h>
#include <OgreMaterial.h>
#include <OgreMaterialManager.h>
#include <OgreMesh.h>
#include <OgreMeshManager.h>
#include <OgreMeshSerializer.h>
#include <OgrePass.h>
#include <OgreParticleSystem.h>
#include <OgreParticleSystemManager.h>
#include <OgreResourceGroupManager.h>
#include <OgreSceneManager.h>
#include <OgreSceneNode.h>
#include <OgreScriptCompiler.h>
#include <OgreSubEntity.h>
#include <OgreSubMesh.h>
#include <OgreTechnique.h>
#include <OgreTextureUnitState.h>
#include <OgreShaderGenerator.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace run3::gameplay {
namespace fs = std::filesystem;
namespace {

class OgreConsoleSilencer final {
public:
  OgreConsoleSilencer() : log_(Ogre::LogManager::getSingleton().getDefaultLog()) {
    if (log_ != nullptr) {
      previous_ = log_->isDebugOutputEnabled();
      log_->setDebugOutputEnabled(false);
    }
  }
  ~OgreConsoleSilencer() {
    if (log_ != nullptr) {
      log_->setDebugOutputEnabled(previous_);
    }
  }

private:
  Ogre::Log *log_{};
  bool previous_{};
};

std::string trim(std::string value) {
  const auto first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    return {};
  }
  return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::unordered_map<std::string, std::string>
attributes(const content::AuthoredElement &element) {
  std::unordered_map<std::string, std::string> result;
  for (const auto &[name, value] : element.attributes) {
    result[name] = value;
  }
  return result;
}

double number(const std::unordered_map<std::string, std::string> &values,
              const char *key, double fallback) {
  const auto found = values.find(key);
  if (found == values.end()) {
    return fallback;
  }
  try {
    return std::stod(found->second);
  } catch (...) {
    return fallback;
  }
}

physics::Vec3 vector(const std::unordered_map<std::string, std::string> &values,
                     physics::Vec3 fallback = {}) {
  const double multiplier = number(values, "m", 1.0);
  return {number(values, "x", fallback.x) * multiplier,
          number(values, "y", fallback.y) * multiplier,
          number(values, "z", fallback.z) * multiplier};
}

physics::Quaternion quaternion(
    const std::unordered_map<std::string, std::string> &values) {
  return {number(values, "qw", 1.0), number(values, "qx", 0.0),
          number(values, "qy", 0.0), number(values, "qz", 0.0)};
}

Ogre::Vector3 toOgre(physics::Vec3 value) {
  return {static_cast<Ogre::Real>(value.x), static_cast<Ogre::Real>(value.y),
          static_cast<Ogre::Real>(value.z)};
}

Ogre::Quaternion toOgre(physics::Quaternion value) {
  return {static_cast<Ogre::Real>(value.w), static_cast<Ogre::Real>(value.x),
          static_cast<Ogre::Real>(value.y), static_cast<Ogre::Real>(value.z)};
}

physics::Vec3 fromOgre(const Ogre::Vector3 &value) {
  return {value.x, value.y, value.z};
}

physics::Quaternion fromOgre(const Ogre::Quaternion &value) {
  return {value.w, value.x, value.y, value.z};
}

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

struct MeshGeometry {
  std::vector<physics::Vec3> vertices;
  std::vector<std::uint32_t> indices;
};

bool vertexDataHasNormals(const Ogre::VertexData *vertexData) {
  return vertexData != nullptr &&
         vertexData->vertexDeclaration->findElementBySemantic(
             Ogre::VES_NORMAL) != nullptr;
}

const Ogre::VertexData *subEntityVertexData(const Ogre::SubEntity *subEntity) {
  const Ogre::SubMesh *subMesh = subEntity->getSubMesh();
  const Ogre::MeshPtr mesh = subEntity->getParent()->getMesh();
  return subMesh->useSharedVertices ? mesh->sharedVertexData
                                    : subMesh->vertexData;
}

bool subEntityHasNormals(const Ogre::SubEntity *subEntity) {
  return vertexDataHasNormals(subEntityVertexData(subEntity));
}

bool subEntityHasTextureCoordinates(const Ogre::SubEntity *subEntity) {
  const Ogre::VertexData *vertices = subEntityVertexData(subEntity);
  return vertices != nullptr &&
         vertices->vertexDeclaration->findElementBySemantic(
             Ogre::VES_TEXTURE_COORDINATES) != nullptr;
}

std::optional<std::string> unsafeMeshReason(const Ogre::Mesh *mesh) {
  if (mesh == nullptr || mesh->getNumSubMeshes() == 0) {
    return "mesh has no submeshes";
  }
  for (unsigned subIndex = 0; subIndex < mesh->getNumSubMeshes(); ++subIndex) {
    const Ogre::SubMesh *subMesh = mesh->getSubMesh(subIndex);
    const Ogre::VertexData *vertices =
        subMesh->useSharedVertices ? mesh->sharedVertexData
                                   : subMesh->vertexData;
    if (vertices == nullptr || vertices->vertexCount == 0 ||
        vertices->vertexDeclaration->findElementBySemantic(
            Ogre::VES_POSITION) == nullptr) {
      return "submesh " + std::to_string(subIndex) +
             " has no readable position vertices";
    }
    if (subMesh->indexData == nullptr ||
        !subMesh->indexData->indexBuffer ||
        subMesh->indexData->indexCount == 0) {
      return "submesh " + std::to_string(subIndex) +
             " has no readable indices";
    }
    const Ogre::HardwareIndexBufferSharedPtr buffer =
        subMesh->indexData->indexBuffer;
    if (subMesh->indexData->indexStart > buffer->getNumIndexes() ||
        subMesh->indexData->indexCount >
            buffer->getNumIndexes() - subMesh->indexData->indexStart) {
      return "submesh " + std::to_string(subIndex) +
             " index range exceeds its buffer";
    }
    const bool use32 = buffer->getType() == Ogre::HardwareIndexBuffer::IT_32BIT;
    const void *raw = buffer->lock(Ogre::HardwareBuffer::HBL_READ_ONLY);
    bool outOfRange = false;
    for (std::size_t index = 0; index < subMesh->indexData->indexCount;
         ++index) {
      const std::size_t offset = subMesh->indexData->indexStart + index;
      const std::uint32_t value =
          use32 ? static_cast<const std::uint32_t *>(raw)[offset]
                : static_cast<std::uint32_t>(
                      static_cast<const std::uint16_t *>(raw)[offset]);
      if (value >= vertices->vertexCount) {
        outOfRange = true;
        break;
      }
    }
    buffer->unlock();
    if (outOfRange) {
      return "submesh " + std::to_string(subIndex) +
             " has an out-of-range index";
    }
  }
  return std::nullopt;
}

MeshGeometry extractMesh(const Ogre::MeshPtr &mesh, const Ogre::Vector3 &scale) {
  MeshGeometry result;
  for (unsigned subIndex = 0; subIndex < mesh->getNumSubMeshes(); ++subIndex) {
    Ogre::SubMesh *subMesh = mesh->getSubMesh(subIndex);
    Ogre::VertexData *vertexData =
        subMesh->useSharedVertices ? mesh->sharedVertexData : subMesh->vertexData;
    if (vertexData == nullptr || subMesh->indexData == nullptr) {
      continue;
    }
    const Ogre::VertexElement *positionElement =
        vertexData->vertexDeclaration->findElementBySemantic(Ogre::VES_POSITION);
    if (positionElement == nullptr) {
      continue;
    }
    const Ogre::HardwareVertexBufferSharedPtr vertexBuffer =
        vertexData->vertexBufferBinding->getBuffer(positionElement->getSource());
    auto *vertexBytes = static_cast<unsigned char *>(
        vertexBuffer->lock(Ogre::HardwareBuffer::HBL_READ_ONLY));
    const std::uint32_t base = static_cast<std::uint32_t>(result.vertices.size());
    for (std::size_t index = 0; index < vertexData->vertexCount; ++index) {
      float *position{};
      positionElement->baseVertexPointerToElement(
          vertexBytes + (vertexData->vertexStart + index) *
                            vertexBuffer->getVertexSize(),
          &position);
      result.vertices.push_back({position[0] * scale.x, position[1] * scale.y,
                                 position[2] * scale.z});
    }
    vertexBuffer->unlock();

    const Ogre::HardwareIndexBufferSharedPtr indexBuffer =
        subMesh->indexData->indexBuffer;
    const bool use32 = indexBuffer->getType() == Ogre::HardwareIndexBuffer::IT_32BIT;
    const void *raw = indexBuffer->lock(Ogre::HardwareBuffer::HBL_READ_ONLY);
    const bool mirrored = scale.x * scale.y * scale.z < 0;
    for (std::size_t index = 0; index + 2 < subMesh->indexData->indexCount;
         index += 3) {
      const std::size_t offset = subMesh->indexData->indexStart + index;
      const auto read = [&](std::size_t at) {
        return use32 ? static_cast<const std::uint32_t *>(raw)[at]
                     : static_cast<std::uint32_t>(
                           static_cast<const std::uint16_t *>(raw)[at]);
      };
      std::uint32_t first = base + read(offset);
      std::uint32_t second = base + read(offset + 1);
      std::uint32_t third = base + read(offset + 2);
      if (mirrored) {
        std::swap(second, third);
      }
      result.indices.insert(result.indices.end(), {first, second, third});
    }
    indexBuffer->unlock();
  }
  return result;
}

} // namespace

bool AxisAlignedVolume::contains(physics::Vec3 point) const noexcept {
  return point.x >= minimum.x && point.x <= maximum.x &&
         point.y >= minimum.y && point.y <= maximum.y &&
         point.z >= minimum.z && point.z <= maximum.z;
}

class StaticMap::Impl {
public:
  Impl(Ogre::SceneManager &sceneManager, physics::PhysicsWorld &world)
      : sceneManager_(&sceneManager), world_(&world),
        environment_(rendering::createPortableOgreEnvironment(sceneManager)) {}
  ~Impl() { unload(); }

  StaticMapStats load(const StaticMapOptions &options) {
    unload();
    progress_ = options.progress;
    reportProgress(0.01F);
    lightingSettings_ = options.lighting;
    OgreConsoleSilencer silenceBulkLoad;
    if (options.paths == nullptr) {
      throw std::invalid_argument("StaticMapOptions.paths is required");
    }
    definition_ = content::loadMapDefinition(*options.paths, options.mapName,
                                             options.quality);
    reportProgress(0.10F);
    for (const content::AuthoredElement *element :
         activeMapRenderables(*definition_)) {
      activeRenderables_.insert(element);
    }
    const std::string &map = definition_->mapName;
    const RegistryPopulationResult population =
        populateEntityRegistry(*definition_, registry_, false);
    reportProgress(0.16F);
    for (const content::DefinitionIssue &issue : definition_->issues) {
      Ogre::LogManager::getSingleton().logMessage(
          issue.source.file.generic_string() + ":" +
          std::to_string(issue.source.line) + ": " + issue.message);
    }
    for (const content::DefinitionIssue &issue : population.issues) {
      Ogre::LogManager::getSingleton().logMessage(
          issue.source.file.generic_string() + ":" +
          std::to_string(issue.source.line) + ": " + issue.message);
    }

    registerResources(*options.paths, options.resourceProfile);
    importedAssets_ = std::make_unique<ImportedAssetLoader>(*options.paths, resourceGroup_, options.lighting);
    reportProgress(0.24F);
    meshLodBias_ = options.meshLodBias;
    const std::string materialDirectory =
        options.textureQuality == "medium" ? "med" : options.textureQuality;
    materialCatalog_.scan(options.paths->contentRoot(),
                          options.paths->contentRoot() / "run3" / "mats" /
                              materialDirectory,
                          options.paths->contentOverlay().empty() ? fs::path{} :
                              options.paths->contentOverlay() / "run3/core");
    reportProgress(0.34F);
    // Dynamic sequence meshes are deserialized after the static-map listener
    // is gone. Publish each resolvable legacy material name as an Ogre alias
    // now, so MeshSerializer can resolve it without noisy/fatal missing-
    // material diagnostics (notably air01.mesh on tlwstations01/03).
    for (const std::string &legacyName : materialCatalog_.names()) {
      const std::optional<LegacyMaterialInfo> legacy =
          materialCatalog_.find(legacyName);
      const Ogre::MaterialPtr compatible = compatibleMaterial(
          legacyName, true, true, false);
      if (compatible &&
          !Ogre::MaterialManager::getSingleton().resourceExists(
              legacyName, resourceGroup_)) {
        Ogre::MaterialPtr alias = compatible->clone(legacyName);
        alias->changeGroupOwnership(resourceGroup_);
      }
    }
    reportProgress(0.52F);
    // Particle templates bind their material names while being parsed, so
    // load them only after the compatibility aliases above are published.
    loadParticleTemplates(*options.paths, options.textureQuality);
    configureEnvironment(definition_->scene);
    reportProgress(0.60F);
    class CompatibilityListener final : public Ogre::MeshSerializerListener {
    public:
      explicit CompatibilityListener(Impl &owner) : owner_(&owner) {}
      void processMaterialName(Ogre::Mesh *mesh,
                               Ogre::String *name) override {
        static_cast<void>(mesh);
        if (const Ogre::MaterialPtr material =
                owner_->compatibleMaterial(*name, false, false, false)) {
          *name = material->getName();
        }
      }
      void processSkeletonName(Ogre::Mesh *, Ogre::String *) override {}
      void processMeshCompleted(Ogre::Mesh *mesh) override {
        // processMaterialName runs before Ogre has exposed the completed
        // submesh declaration, so its position-only material is necessarily
        // provisional. Replace it as soon as vertex semantics are known.
        // Otherwise any entity creation path which does not immediately call
        // applyCompatibleMaterials inherits an opaque, textureless material;
        // this was visible as white boxes on legacy transparent meshes.
        for (unsigned index = 0; index < mesh->getNumSubMeshes(); ++index) {
          Ogre::SubMesh *subMesh = mesh->getSubMesh(index);
          const auto source = owner_->generatedMaterialSources_.find(
              subMesh->getMaterialName());
          if (source == owner_->generatedMaterialSources_.end()) continue;
          const Ogre::VertexData *vertices = subMesh->useSharedVertices
              ? mesh->sharedVertexData : subMesh->vertexData;
          const bool normals = vertexDataHasNormals(vertices);
          const bool textured = vertices != nullptr &&
              vertices->vertexDeclaration->findElementBySemantic(
                  Ogre::VES_TEXTURE_COORDINATES) != nullptr;
          if (const Ogre::MaterialPtr material = owner_->compatibleMaterial(
                  source->second, normals, textured, false, false)) {
            subMesh->setMaterialName(material->getName());
          }
        }
      }

    private:
      Impl *owner_{};
    } materialListener(*this);
    Ogre::MeshManager &meshManager = Ogre::MeshManager::getSingleton();
    Ogre::MeshSerializerListener *previousListener = meshManager.getListener();
    meshManager.setListener(&materialListener);
    struct ListenerRestore final {
      Ogre::MeshManager *manager{};
      Ogre::MeshSerializerListener *listener{};
      ~ListenerRestore() { manager->setListener(listener); }
    } restoreListener{&meshManager, previousListener};
    rootNode_ = sceneManager_->getRootSceneNode()->createChildSceneNode(
        "Run3Step6BMapRoot");
    const double sceneMultiplier =
        number(attributes(definition_->scene), "multiplier", 1.0);
    bool firstPlayer = true;
    sequence_ = 0;
    progressElementsDone_ = 0;
    const auto countElements = [](const auto &self,
                                  const content::AuthoredElement &element)
        -> std::size_t {
      std::size_t result = 1;
      for (const content::AuthoredElement &child : element.children)
        result += self(self, child);
      return result;
    };
    progressElementsTotal_ = countElements(countElements, definition_->scene);
    processSceneElement(definition_->scene, rootNode_, "Run3Step6BMapRoot",
                        sceneMultiplier, firstPlayer);
    reportProgress(0.96F);
    if (lightingSettings_.shadows != rendering::ShadowQuality::Off) {
      const auto budget = rendering::shadowBudget(lightingSettings_.shadows,
                                                   lightingSettings_.pipeline);
      const auto casters = static_cast<unsigned>(std::count_if(
          mapLights_.begin(), mapLights_.end(),
          [](const Ogre::Light *light) { return light->getCastShadows(); }));
      if (casters > budget.textures) {
        throw std::runtime_error(
            "Map '" + map + "' has " + std::to_string(casters) +
            " shadow-casting lights but the renderer supports " +
            std::to_string(budget.textures) +
            "; no authored shadow light may be silently dropped");
      }
      // IntegratedPSSM3 is configured globally for the atlas capacity. On a
      // map with no authored shadow light, however, there is no valid
      // light-to-projector mapping for compositor scene passes. Ogre 14.5 can
      // then index past its shadow-camera list while resolving
      // texture_worldviewproj_matrix (tlwdelusion05). There is no shadow to
      // render in this case, so disable the scene shadow path entirely. A
      // subsequent map load restores it as soon as it has a real caster.
      sceneManager_->setShadowTechnique(casters == 0
          ? Ogre::SHADOWTYPE_NONE
          : Ogre::SHADOWTYPE_TEXTURE_MODULATIVE_INTEGRATED);
      Ogre::LogManager::getSingleton().logMessage(
          "Step 9B: map local-light shadows=" + std::to_string(casters) +
          "/" + std::to_string(budget.textures) +
          (casters == 0 ? "; shadow projector stage disabled" : ""));
    }
    Ogre::LogManager::getSingleton().logMessage(
        "Step 6C map " + map + ": visuals=" +
        std::to_string(stats_.visualSections) + " collision=" +
        std::to_string(stats_.collisionSections) + " triangles=" +
        std::to_string(stats_.triangles) + " skipped=" +
        std::to_string(stats_.skippedSections) + " textured-materials=" +
        std::to_string(compatibleMaterials_.size()) +
        " unresolved-materials=" +
        std::to_string(unresolvedMaterials_.size()));
    reportProgress(1.0F);
    progress_ = {};
    return stats_;
  }

  void reportProgress(const float value) {
    if (progress_) progress_(std::clamp(value, 0.0F, 1.0F));
  }

  std::optional<EntityHandle>
  registryHandleFor(const content::AuthoredElement &element) const {
    const std::string *name = element.attribute("name");
    if (name == nullptr) {
      return std::nullopt;
    }
    for (const EntityHandle handle : registry_.findAll(*name)) {
      const EntityRecord &record = registry_.get(handle);
      if (record.descriptor.authoredOrder == element.order &&
          record.descriptor.source.file == element.source.file) {
        return handle;
      }
    }
    return std::nullopt;
  }

  void processSceneElement(const content::AuthoredElement &element,
                           Ogre::SceneNode *parent,
                           const std::string &parentName,
                           const double sceneMultiplier, bool &firstPlayer) {
    ++progressElementsDone_;
    if (progressElementsTotal_ != 0) {
      reportProgress(0.60F + 0.35F *
          static_cast<float>(progressElementsDone_) /
          static_cast<float>(progressElementsTotal_));
    }
    if (element.tag == "integratedSequence" || element.tag == "nodev") {
      return;
    }
    const auto values = attributes(element);
    if (element.tag == "player" && firstPlayer) {
      spawn_ = vector(values);
      spawn_.x *= sceneMultiplier;
      spawn_.y *= sceneMultiplier;
      spawn_.z *= sceneMultiplier;
      firstPlayer = false;
      return;
    }
    if (element.tag == "node") {
      const auto name = values.find("name");
      const std::string nodeName =
          name == values.end() ? "Run3MapNode" : name->second;
      Ogre::SceneNode *node = parent->createChildSceneNode(
          "Run3Step8B/" + std::to_string(sequence_++) + "/" + nodeName);
      if (const content::AuthoredElement *position =
              element.firstChild("position")) {
        physics::Vec3 value = vector(attributes(*position));
        value.x *= sceneMultiplier;
        value.y *= sceneMultiplier;
        value.z *= sceneMultiplier;
        node->setPosition(toOgre(value));
      }
      if (const content::AuthoredElement *rotation =
              element.firstChild("rotation")) {
        node->setOrientation(toOgre(quaternion(attributes(*rotation))));
      }
      if (const content::AuthoredElement *scale = element.firstChild("scale")) {
        const physics::Vec3 value =
            vector(attributes(*scale), {1.0, 1.0, 1.0});
        node->setScale(toOgre(physics::Vec3{value.x * sceneMultiplier,
                                           value.y * sceneMultiplier,
                                           value.z * sceneMultiplier}));
      }
      for (const content::AuthoredElement &child : element.children) {
        if (child.tag != "position" && child.tag != "rotation" &&
            child.tag != "scale") {
          processSceneElement(child, node, nodeName, sceneMultiplier,
                              firstPlayer);
        }
      }
      return;
    }

    if (element.tag == "particleSystem") {
      const auto name = values.find("name");
      const auto file = values.find("file");
      if (name == values.end() || name->second.empty() ||
          file == values.end() || file->second.empty()) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 8C skipped particle system without name/template at " +
            element.source.file.generic_string() + ":" +
            std::to_string(element.source.line));
        return;
      }
      try {
        Ogre::ParticleSystem *system =
            sceneManager_->createParticleSystem(name->second, file->second);
        prepareParticleSystem(*system);
        parent->attachObject(system);
        mapParticles_.push_back(system);
      } catch (const Ogre::Exception &error) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 8C skipped particle system '" + name->second +
            "' using template '" + file->second + "': " +
            error.getDescription());
      }
      return;
    }

    if (element.tag == "light") {
      const auto authoredName = values.find("name");
      const std::string name = authoredName == values.end()
          ? "Run3/MapLight/" + std::to_string(sequence_++) : authoredName->second;
      if (sceneManager_->hasLight(name))
        throw std::runtime_error("Duplicate authored light: " + name);
      auto *light = sceneManager_->createLight(name);
      mapLights_.push_back(light);
      const auto type = values.find("type");
      const std::string kind = type == values.end() ? "point" : type->second;
      if (kind == "directional") light->setType(Ogre::Light::LT_DIRECTIONAL);
      else if (kind == "spot") light->setType(Ogre::Light::LT_SPOTLIGHT);
      else if (kind != "point" && kind != "omni")
        throw std::runtime_error("Unsupported light type '" + kind + "' at " + name);
      auto *node = parent->createChildSceneNode();
      node->attachObject(light);
      if (const auto *position = element.firstChild("position"))
        node->setPosition(toOgre(vector(attributes(*position))) * static_cast<Ogre::Real>(sceneMultiplier));
      if (const auto *direction = element.firstChild("direction"))
        node->setDirection(toOgre(vector(attributes(*direction), {0,0,-1})));
      for (const auto &[tag, specular] : {std::pair{"colourDiffuse",false}, {"colourSpecular",true}}) {
        if (const auto *entry = element.firstChild(tag)) {
          const auto a=attributes(*entry);
          const Ogre::ColourValue c(static_cast<float>(number(a,"r",1)),
              static_cast<float>(number(a,"g",1)),static_cast<float>(number(a,"b",1)));
          if(specular) light->setSpecularColour(c); else light->setDiffuseColour(c);
        }
      }
      if (const auto *entry=element.firstChild("lightAttenuation")) {
        const auto a=attributes(*entry);
        light->setAttenuation(static_cast<float>(number(a,"range",100000)),
            static_cast<float>(number(a,"constant",1)),static_cast<float>(number(a,"linear",0)),
            static_cast<float>(number(a,"quadratic",0)));
      }
      if (light->getType()==Ogre::Light::LT_SPOTLIGHT) {
        if (const auto *entry=element.firstChild("lightRange")) {
          const auto a=attributes(*entry);
          light->setSpotlightRange(Ogre::Degree(static_cast<float>(number(a,"inner",30))),
              Ogre::Degree(static_cast<float>(number(a,"outer",45))),
              static_cast<float>(number(a,"falloff",1)));
        }
      }
      const bool shadow = values.find("castShadows") == values.end() || values.at("castShadows") != "false";
      const bool point = light->getType() == Ogre::Light::LT_POINT;
      const bool shadowsEnabled =
          lightingSettings_.shadows != rendering::ShadowQuality::Off;
      // Ogre Classic's default texture-shadow camera represents a point light
      // as a single 120-degree projector aimed at the viewing camera. It is
      // not an omnidirectional point shadow: rotating the view rotates its
      // frustum and visibly clips the light contribution. Keep point-light
      // illumination genuinely omnidirectional until a six-face cubemap (or
      // dual-paraboloid) shadow implementation is available.
      light->setCastShadows(shadow && shadowsEnabled && !point);
      if (point && shadow && shadowsEnabled) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 9B: point light '" + name +
            "' uses stable omnidirectional lighting without texture shadows; "
            "Ogre's camera-facing single-map approximation is disabled");
      }
      if (light->getCastShadows() && light->getType() != Ogre::Light::LT_DIRECTIONAL) {
        const auto budget = rendering::shadowBudget(lightingSettings_.shadows,
                                                     lightingSettings_.pipeline);
        light->setShadowFarDistance(budget.distance);
        light->setShadowFarClipDistance(
            std::min(light->getAttenuationRange(), budget.distance));
      }
      return;
    }

    if (isMapRenderableTag(element.tag)) {
      if (activeRenderables_.count(&element) != 0) {
        processRenderable(element, parent, parentName);
      }
      return;
    }
    for (const content::AuthoredElement &child : element.children) {
      processSceneElement(child, parent, parentName, sceneMultiplier,
                          firstPlayer);
    }
  }

  void configureEnvironment(const content::AuthoredElement &root) {
    const content::AuthoredElement *sky{};
    const content::AuthoredElement *water{};
    const content::AuthoredElement *ambient{};
    const auto visit = [&](const auto &self,
                           const content::AuthoredElement &element) -> void {
      if (element.tag == "skyBox" && sky == nullptr) sky = &element;
      if (element.tag == "water" && water == nullptr) water = &element;
      if (element.tag == "colourAmbient" && ambient == nullptr) ambient = &element;
      for (const auto &child : element.children) self(self, child);
    };
    visit(visit, root);
    sceneManager_->setAmbientLight(Ogre::ColourValue(0.25F, 0.25F, 0.25F));
    if (ambient) {
      const auto values = attributes(*ambient);
      sceneManager_->setAmbientLight(Ogre::ColourValue(
          static_cast<float>(number(values, "r", 0.25)),
          static_cast<float>(number(values, "g", 0.25)),
          static_cast<float>(number(values, "b", 0.25))));
    }
    if (sky != nullptr) {
      const auto values = attributes(*sky);
      const auto material = values.find("material");
      environment_->setSky({true,
                            material == values.end() ? std::string{} : material->second,
                            static_cast<float>(number(values, "distance", 5000.0))});
    } else {
      environment_->setSky({true, {}, 5000.0F});
    }
    if (water != nullptr) {
      const auto values = attributes(*water);
      rendering::WaterSettings settings;
      settings.enabled = true;
      settings.height = static_cast<float>(number(values, "height", 0.0));
      settings.width = static_cast<float>(number(values, "width", 100000.0));
      settings.depth = static_cast<float>(number(values, "depth", 100000.0));
      environment_->setWater(settings);
    } else {
      environment_->setWater({});
    }
  }

  void processRenderable(const content::AuthoredElement &element,
                         Ogre::SceneNode *node, const std::string &nodeName) {
    // A dynamic body bound here would make syncDynamicTransforms move the
    // complete map.  activeMapRenderables() should make this unreachable, but
    // keep the invariant local to the unsafe operation as a second defence.
    if (node == rootNode_) {
      Ogre::LogManager::getSingleton().logMessage(
          "Step 8B ignored root-level renderable at " +
          element.source.file.generic_string() + ":" +
          std::to_string(element.source.line));
      return;
    }
    const auto values = attributes(element);
    const auto meshIt = values.find("meshFile");
    if (meshIt == values.end() || meshIt->second.empty()) {
      ++stats_.skippedSections;
      return;
    }
    const std::string &tag = element.tag;
    try {
      const std::uint64_t objectKey = sequence_++;
      Ogre::Entity *entity = sceneManager_->createEntity(
          "Run3Step8BEntity/" + std::to_string(objectKey), importedAssets_->load(meshIt->second));
      entity->setMeshLodBias(static_cast<Ogre::Real>(meshLodBias_));
      if (const auto unsafe = unsafeMeshReason(entity->getMesh().get())) {
        sceneManager_->destroyEntity(entity);
        ++stats_.skippedSections;
        Ogre::LogManager::getSingleton().logMessage(
            "Step 8C skipped unsafe D3D mesh '" + meshIt->second + "': " +
            *unsafe);
        return;
      }
      for (unsigned subIndex = 0; subIndex < entity->getNumSubEntities();
           ++subIndex) {
        Ogre::SubEntity *subEntity = entity->getSubEntity(subIndex);
        const auto legacy = generatedMaterialSources_.find(
            subEntity->getMaterialName());
        if (legacy != generatedMaterialSources_.end()) {
          const std::string legacyName = legacy->second;
          assignCompatibleMaterial(subEntity, legacyName);
        } else if (!importedAssets_->ownsMaterial(subEntity->getMaterialName()) &&
                   !subEntityHasNormals(subEntity)) {
          subEntity->setMaterialName("BaseWhiteNoLighting");
        }
      }
      const auto entityMaterial = values.find("materialFile");
      if (entityMaterial != values.end()) {
        for (unsigned subIndex = 0; subIndex < entity->getNumSubEntities();
             ++subIndex) {
          assignCompatibleMaterial(entity->getSubEntity(subIndex),
                                   entityMaterial->second);
        }
      }
      for (const auto *entry : mapSubmeshOverrides(*definition_, element)) {
        const auto &child = *entry;
        const auto childValues = attributes(child);
        const auto material = childValues.find("materialName");
        const auto index = childValues.find("index");
        if (material == childValues.end() || index == childValues.end()) {
          continue;
        }
        try {
          const auto subIndex = static_cast<unsigned>(std::stoul(index->second));
          if (subIndex < entity->getNumSubEntities()) {
            assignCompatibleMaterial(entity->getSubEntity(subIndex),
                                     material->second);
          }
        } catch (const std::exception &) {
          Ogre::LogManager::getSingleton().logMessage(
              "Step 8B ignored invalid subentity index at " +
              child.source.file.generic_string() + ":" +
              std::to_string(child.source.line));
        }
      }
      node->attachObject(entity);
      if (tag == "pblock" || tag == "blockbox") {
        entity->setVisible(false);
      }
      entities_.push_back(entity);
      if (const auto authoredName = values.find("name");
          authoredName != values.end() && !authoredName->second.empty()) {
        namedEntities_.emplace(authoredName->second, entity);
      }
      debugNodes_.push_back(node);
      ++stats_.visualSections;
      if (const auto handle = registryHandleFor(element)) {
        registry_.bindPresentation(*handle, objectKey);
      }

      if (tag != "nocollide") {
        node->_update(true, true);
        const Ogre::Vector3 derivedScale = node->_getDerivedScale();
        const Ogre::MeshPtr mesh = entity->getMesh();
        const bool dynamic = tag == "phys" || tag == "breakable";
        if (dynamic) {
          const Ogre::AxisAlignedBox bounds = entity->getBoundingBox();
          Ogre::Vector3 half = bounds.getHalfSize();
          half.x = std::abs(half.x * derivedScale.x);
          half.y = std::abs(half.y * derivedScale.y);
          half.z = std::abs(half.z * derivedScale.z);
          constexpr Ogre::Real minimumHalfExtent = 0.01F;
          half.makeCeil(Ogre::Vector3(minimumHalfExtent));
          const Ogre::Quaternion orientation = node->_getDerivedOrientation();
          const Ogre::Vector3 localCenter = bounds.getCenter() * derivedScale;
          physics::BodyDesc body(physics::Shape::box(fromOgre(half)));
          body.motion = physics::BodyMotion::Dynamic;
          body.massKg =
              number(values, "mass", tag == "breakable" ? 40.0 : 10.0);
          if (body.massKg <= 0.0) {
            body.massKg = 10.0;
          }
          body.group = physics::CollisionGroup::Dynamic;
          body.mask = physics::collisionMask(physics::CollisionGroup::All);
          body.transform.position = fromOgre(node->_getDerivedPosition() +
                                             orientation * localCenter);
          body.transform.rotation = fromOgre(orientation);
          body.metadata.entityId = objectKey;
          body.metadata.type = tag == "breakable"
                                   ? physics::BodyType::Breakable
                                   : physics::BodyType::PhysicalObject;
          BodyBinding binding;
          binding.node = node;
          binding.localCenter = localCenter;
          binding.body = world_->createBody(body);
          if (const auto handle = registryHandleFor(element)) {
            registry_.bindPhysics(*handle, binding.body.id());
          }
          bodies_.push_back(std::move(binding));
          ++stats_.collisionSections;
        } else {
          MeshGeometry geometry = extractMesh(mesh, derivedScale);
          if (geometry.indices.empty()) {
            ++stats_.skippedSections;
            return;
          }
          physics::BodyDesc body(physics::Shape::triangleMesh(
              std::move(geometry.vertices), std::move(geometry.indices)));
          body.motion = physics::BodyMotion::Static;
          body.group = physics::CollisionGroup::World;
          body.mask = physics::collisionMask(physics::CollisionGroup::Player) |
                      physics::collisionMask(physics::CollisionGroup::Dynamic) |
                      physics::collisionMask(physics::CollisionGroup::Npc) |
                      physics::collisionMask(
                          physics::CollisionGroup::Projectile);
          body.transform.position = fromOgre(node->_getDerivedPosition());
          body.transform.rotation = fromOgre(node->_getDerivedOrientation());
          body.metadata.entityId = objectKey;
          body.metadata.type = physics::BodyType::World;
          BodyBinding binding;
          binding.body = world_->createBody(body);
          if (const auto handle = registryHandleFor(element)) {
            registry_.bindPhysics(*handle, binding.body.id());
          }
          bodies_.push_back(std::move(binding));
          stats_.triangles += body.shape.indices().size() / 3;
          ++stats_.collisionSections;
        }
      }

      if (lower(nodeName).find("ladder") != std::string::npos) {
        const Ogre::AxisAlignedBox bounds = entity->getWorldBoundingBox(true);
        if (!bounds.isNull() && !bounds.isInfinite()) {
          ladders_.push_back({fromOgre(bounds.getMinimum()),
                              fromOgre(bounds.getMaximum()), nodeName});
        }
      }
    } catch (const Ogre::Exception &error) {
      ++stats_.skippedSections;
      Ogre::LogManager::getSingleton().logMessage(
          "Step 8B skipped '" + meshIt->second + "' at " +
          element.source.file.generic_string() + ":" +
          std::to_string(element.source.line) + ": " +
          error.getDescription());
    }
  }

  Ogre::MaterialPtr compatibleMaterial(const std::string &legacyName,
                                       const bool lighting = true,
                                       const bool textured = true,
                                       const bool logFallback = true,
                                       const bool tangents = false) {
    if (legacyName.empty() || legacyName == "BaseWhite") {
      return {};
    }
    const std::string cacheKey = legacyName + (lighting ? "#lit" : "#unlit") +
                                 (textured ? "#textured" : "#solid") + (tangents ? "#tangents" : "");
    if (const auto cached = compatibleMaterials_.find(cacheKey);
        cached != compatibleMaterials_.end()) {
      return cached->second;
    }
    const std::optional<LegacyMaterialInfo> legacy =
        materialCatalog_.find(legacyName);
    if (!legacy) {
      if (unresolvedMaterials_.insert(legacyName).second) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 6C texture fallback: no diffuse texture for material '" +
            legacyName + "'");
      }
      return {};
    }

    const std::string generatedName =
        "Run3/CompatTexture/" + std::to_string(compatibleMaterials_.size()) + "/" + legacyName;
    Ogre::MaterialPtr generated = Ogre::MaterialManager::getSingleton().create(
        generatedName, resourceGroup_);
    auto surface = legacy->surface;
    if (!lighting) {
      surface.lighting = false;
      // Environment mapping consumes a normal too, even on unlit glass.
      surface.reflectionMap.name.clear();
    }
    if (!textured) {
      surface.diffuseMap.name.clear(); surface.normalMap.name.clear();
      surface.specularMap.name.clear(); surface.aoMap.name.clear(); surface.metalRoughnessMap.name.clear();
        surface.lightmap.name.clear();
      // Ogre's Cook-Torrance stage requires UV0 even without a map.
      if (lightingSettings_.pipeline == rendering::LightingPipeline::Pbr)
        surface.lighting = false;
    }
    std::vector<std::string> available;
    auto &resources = Ogre::ResourceGroupManager::getSingleton();
    for (const auto &frame : surface.diffuseAnimationFrames)
      if (resources.resourceExists(resourceGroup_, frame))
        available.push_back(frame);
      for (const auto *slot : {&surface.diffuseMap,&surface.normalMap,&surface.specularMap,&surface.aoMap,&surface.metalRoughnessMap,&surface.reflectionMap,&surface.lightmap}) {
      if (slot->name.empty()) continue;
      bool present = resources.resourceExists(resourceGroup_, slot->name);
      if (!present && slot == &surface.reflectionMap &&
          (surface.reflectionMapping == rendering::ReflectionMapping::Cube ||
           surface.reflectionMapping == rendering::ReflectionMapping::CubeDirection)) {
        // Ogre supports either a single DDS cubemap or six base-name faces.
        const auto dot = slot->name.find_last_of('.');
        if (dot != std::string::npos) {
          present = true;
          for (const auto *face : {"_rt", "_lf", "_up", "_dn", "_fr", "_bk"})
            present = resources.resourceExists(resourceGroup_, slot->name.substr(0, dot) + face + slot->name.substr(dot)) && present;
        }
      }
      if (present) available.push_back(slot->name);
    }
    for (const auto &warning : rendering::resolveMaterial(surface, available))
      Ogre::LogManager::getSingleton().logMessage("Step 9B: "+warning);
    rendering::OgreLighting::configureMaterial(*generated,surface,lightingSettings_,tangents);
    if (logFallback && !lighting) {
      Ogre::LogManager::getSingleton().logMessage(
          "Step 8C unlit fallback: material '" + legacyName +
          "' is used by a mesh without vertex normals");
    }
    if (logFallback && !textured) {
      Ogre::LogManager::getSingleton().logMessage(
          "Step 8C solid fallback: material '" + legacyName +
          "' is used by a mesh without texture coordinates");
    }
    generatedMaterialSources_[generatedName] = legacyName;
    compatibleMaterials_[cacheKey] = generated;
    return generated;
  }

  void assignCompatibleMaterial(Ogre::SubEntity *subEntity,
                                const std::string &legacyName) {
    if (importedAssets_ && importedAssets_->ownsMaterial(legacyName)) {
      subEntity->setMaterialName(legacyName, resourceGroup_);
      return;
    }
    bool tangents = false;
    const auto material = materialCatalog_.find(legacyName);
    if (material && !material->surface.normalMap.name.empty() &&
        subEntityHasNormals(subEntity) && subEntityHasTextureCoordinates(subEntity)) {
      try {
        const auto mesh = subEntity->getParent()->getMesh();
        unsigned short source{}, destination{};
        if (!mesh->suggestTangentVectorBuildParams(Ogre::VES_TANGENT, source, destination))
          mesh->buildTangentVectors(Ogre::VES_TANGENT, source, destination);
        tangents = true;
      } catch (const Ogre::Exception &error) {
        Ogre::LogManager::getSingleton().logMessage("Step 9B: tangent generation fallback: " + error.getDescription());
      }
    }
    const Ogre::MaterialPtr generated =
        compatibleMaterial(legacyName, subEntityHasNormals(subEntity),
                           subEntityHasTextureCoordinates(subEntity),true,tangents);
    if (generated) {
      subEntity->setMaterial(generated);
    } else {
      subEntity->setMaterialName(subEntityHasNormals(subEntity) ? "BaseWhite" : "BaseWhiteNoLighting");
    }
  }

  void releaseResources() {
    auto &manager = Ogre::ResourceGroupManager::getSingleton();
    if (manager.resourceGroupExists(resourceGroup_)) {
      // RTSS owns generated pass state separately from Ogre's resources. Drop
      // those references before the group destroys/reuses material names.
      rendering::retireResourceGroupShaders(resourceGroup_);
      manager.destroyResourceGroup(resourceGroup_);
    }
  }

  void registerResources(const AppPaths &paths,
                         const std::string &profile) {
    const auto &contentRoot = paths.contentRoot();
    auto &manager = Ogre::ResourceGroupManager::getSingleton();
    releaseResources();
    manager.createResourceGroup(resourceGroup_);
    const fs::path configPath = contentRoot / profile;
    std::ifstream stream(configPath);
    if (!stream) {
      throw std::runtime_error("missing resource profile: " +
                               configPath.string());
    }
    std::set<fs::path> added;
    std::string line;
    while (std::getline(stream, line)) {
      line = trim(line);
      if (line.empty() || line.front() == '#' || line.front() == '[') {
        continue;
      }
      const auto equals = line.find('=');
      if (equals == std::string::npos) {
        continue;
      }
      const std::string type = trim(line.substr(0, equals));
      const fs::path relative = trim(line.substr(equals + 1));
      fs::path path = paths.contentPath(relative);
      if ((type != "FileSystem" && type != "Zip") || !fs::exists(path) ||
          !added.insert(path).second) {
        continue;
      }
      try {
        manager.addResourceLocation(path.string(), type, resourceGroup_, false,
                                    true);
        // contentPath() gives an overlay file precedence, but a resource
        // location represents a whole directory. Keep the original directory
        // behind an overlaid directory so files absent from TLWRM (for
        // example the authored TTF files beside console2.fontdef) still obey
        // the overlay's documented file-level fallback semantics. Ogre keeps
        // the first indexed resource, so overlay files continue to win.
        const fs::path original = (contentRoot / relative).lexically_normal();
        if (type == "FileSystem" && !paths.contentOverlay().empty() &&
            path != original && fs::is_directory(original) &&
            added.insert(original).second) {
          manager.addResourceLocation(original.string(), type, resourceGroup_,
                                      false, true);
        }
      } catch (const Ogre::Exception &error) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 6C resource skipped: " + path.string() + ": " +
            error.getDescription());
      }
    }
    // Do not initialise the full legacy script set: many programs target
    // D3D9-era profiles. Static-map materials are rebuilt as texture-preserving
    // RTSS materials instead.
  }

  void loadParticleTemplates(const AppPaths &paths,
                             const std::string &textureQuality) {
    Ogre::ParticleSystemManager &particles =
        Ogre::ParticleSystemManager::getSingleton();
    particles.removeTemplatesByResourceGroup(resourceGroup_);
    const std::array<fs::path, 3> roots{
        paths.contentPath(fs::path("run3") / "mats" / textureQuality),
        paths.contentPath("run3/game"), paths.contentPath("run3/particle")};
    std::set<fs::path> scripts;
    for (const fs::path &root : roots) {
      if (!fs::is_directory(root)) continue;
      for (const fs::directory_entry &entry :
           fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() && lower(entry.path().extension().string()) ==
                                           ".particle") {
          scripts.insert(entry.path());
        }
      }
    }
    for (const fs::path &script : scripts) {
      try {
        std::ifstream source(script, std::ios::binary);
        if (!source) continue;
        Ogre::DataStreamPtr data(OGRE_NEW Ogre::FileStreamDataStream(
            script.filename().string(), &source, false));
        Ogre::ScriptCompilerManager::getSingleton().parseScript(data,
                                                                 resourceGroup_);
      } catch (const Ogre::Exception &error) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 8C particle script skipped: " + script.string() + ": " +
            error.getDescription());
      }
    }
    Ogre::LogManager::getSingleton().logMessage(
        "Step 8C particle templates: parsed " +
        std::to_string(scripts.size()) + " selected-quality scripts");
  }

  void prepareParticleSystem(Ogre::ParticleSystem &system) {
    const std::string sourceName = system.getMaterialName();
    if (sourceName.empty()) return;
    Ogre::MaterialPtr source = Ogre::MaterialManager::getSingleton().getByName(
        sourceName, resourceGroup_);
    if (!source)
      source = Ogre::MaterialManager::getSingleton().getByName(sourceName);
    if (!source) {
      Ogre::LogManager::getSingleton().logMessage(
          "Step 8C particle material missing: '" + sourceName + "'");
      return;
    }

    const std::string materialName = "Run3/ParticleCompat/" +
        std::to_string(particleMaterialSequence_++) + "/" + sourceName;
    Ogre::MaterialPtr material =
        source->clone(materialName, true, resourceGroup_);
    auto *generator = Ogre::RTShader::ShaderGenerator::getSingletonPtr();
    if (generator)
      generator->removeAllShaderBasedTechniques(*material);

    // Material::clone also copies an RTSS destination technique that may have
    // already been generated for the source. That copied technique is not in
    // ShaderGenerator's material table, so removeAllShaderBasedTechniques()
    // cannot see it. The game viewport selects ShaderGeneratorDefaultScheme;
    // leaving the stale copy here is what made additive black-key textures
    // such as PE/explosion render as opaque black rectangles.
    for (std::size_t techniqueIndex = material->getNumTechniques();
         techniqueIndex-- > 0;) {
      if (material->getTechnique(
              static_cast<unsigned short>(techniqueIndex))->getSchemeName() !=
          Ogre::MaterialManager::DEFAULT_SCHEME_NAME)
        material->removeTechnique(static_cast<unsigned short>(techniqueIndex));
    }

    bool additiveBlend{};
    for (unsigned techniqueIndex = 0;
         techniqueIndex < material->getNumTechniques(); ++techniqueIndex) {
      Ogre::Technique *technique = material->getTechnique(techniqueIndex);
      if (technique->getSchemeName() !=
          Ogre::MaterialManager::DEFAULT_SCHEME_NAME)
        continue;
      for (unsigned passIndex = 0; passIndex < technique->getNumPasses();
           ++passIndex) {
        Ogre::Pass *pass = technique->getPass(passIndex);
        pass->setLightingEnabled(false);
        pass->setDepthWriteEnabled(false);
        // ParticleFX supplies colour and opacity per billboard vertex. The
        // compatibility material must consume that alpha or fades become
        // opaque rectangles even when the DDS itself has an alpha channel.
        pass->setVertexColourTracking(Ogre::TVC_DIFFUSE);
        if (pass->getSourceBlendFactor() == Ogre::SBF_ONE &&
            pass->getDestBlendFactor() == Ogre::SBF_ONE) {
          additiveBlend = true;
          // Preserve the destination alpha channel while adding RGB. Legacy
          // fixed-framebuffer rendering only cared about the colour result;
          // adding particle alpha into the modern compositor RTT can turn the
          // whole billboard quad into an opaque black rectangle in a later
          // fullscreen pass.
          pass->setSeparateSceneBlending(
              Ogre::SBF_ONE, Ogre::SBF_ONE,
              Ogre::SBF_ZERO, Ogre::SBF_ONE);
          pass->setSeparateSceneBlendingOperation(
              Ogre::SBO_ADD, Ogre::SBO_ADD);
        } else if (pass->getSourceBlendFactor() == Ogre::SBF_ONE &&
                   pass->getDestBlendFactor() == Ogre::SBF_ZERO) {
          pass->setSceneBlending(Ogre::SBT_TRANSPARENT_ALPHA);
        }
      }
    }
    material->setTransparencyCastsShadows(false);
    material->_notifyNeedsRecompile();
    material->compile();

    // Generate the active viewport technique from the corrected authored
    // pass. Besides preserving scene_blend add/alpha_blend, RTSS now sees
    // vertex-colour tracking while composing its shader, so ParticleFX colour
    // and alpha affect both RGB intensity and opacity.
    if (generator) {
      if (!generator->createShaderBasedTechnique(
              *material, Ogre::MaterialManager::DEFAULT_SCHEME_NAME,
              Ogre::MSN_SHADERGEN)) {
        Ogre::LogManager::getSingleton().logMessage(
            "Step 8C particle RTSS technique could not be created for '" +
            sourceName + "'; Ogre default-scheme fallback retained");
      } else {
        generator->validateMaterial(Ogre::MSN_SHADERGEN, *material);
        Ogre::Technique *authored = nullptr;
        for (unsigned index = 0; index < material->getNumTechniques(); ++index) {
          Ogre::Technique *candidate = material->getTechnique(index);
          if (candidate->getSchemeName() ==
              Ogre::MaterialManager::DEFAULT_SCHEME_NAME) {
            authored = candidate;
            break;
          }
        }
        if (authored != nullptr && authored->getNumPasses() != 0) {
          for (unsigned index = 0; index < material->getNumTechniques();
               ++index) {
            Ogre::Technique *generated = material->getTechnique(index);
            if (generated->getSchemeName() != Ogre::MSN_SHADERGEN) continue;
            for (unsigned passIndex = 0;
                 passIndex < generated->getNumPasses(); ++passIndex) {
              Ogre::Pass *sourcePass = authored->getPass(
                  static_cast<unsigned short>(std::min<std::size_t>(
                      passIndex, authored->getNumPasses() - 1)));
              Ogre::Pass *generatedPass = generated->getPass(passIndex);
              generatedPass->setSeparateSceneBlending(
                  sourcePass->getSourceBlendFactor(),
                  sourcePass->getDestBlendFactor(),
                  sourcePass->getSourceBlendFactorAlpha(),
                  sourcePass->getDestBlendFactorAlpha());
              generatedPass->setSeparateSceneBlendingOperation(
                  sourcePass->getSceneBlendingOperation(),
                  sourcePass->getSceneBlendingOperationAlpha());
              generatedPass->setDepthWriteEnabled(false);
            }
          }
        }
      }
    }
    // Blend-state changes on generated passes happen after RTSS validation;
    // rebuild Ogre's supported-technique/hash state before the first render.
    material->_notifyNeedsRecompile();
    material->compile();
    material->load();
    system.setMaterialName(materialName);
    Ogre::LogManager::getSingleton().logMessage(
        "Step 8C particle material '" + sourceName +
        "' rebuilt from its authored " +
        std::string(additiveBlend ? "additive RGB/preserved-alpha" :
                                    "alpha") +
        " blend pass as '" + materialName + "'");
  }

  void unload() noexcept {
    if (environment_) environment_->clear();
    bodies_.clear();
    registry_.clear();
    activeRenderables_.clear();
    definition_.reset();
    ladders_.clear();
    debugNodes_.clear();
    if (sceneManager_ != nullptr) {
      for (auto *light : mapLights_) sceneManager_->destroyLight(light);
      mapLights_.clear();
      for (Ogre::ParticleSystem *particle : mapParticles_) {
        try {
          sceneManager_->destroyParticleSystem(particle);
        } catch (...) {
        }
      }
      mapParticles_.clear();
      for (Ogre::Entity *entity : entities_) {
        try {
          sceneManager_->destroyEntity(entity);
        } catch (...) {
        }
      }
      entities_.clear();
      namedEntities_.clear();
      if (rootNode_ != nullptr) {
        try {
          rootNode_->removeAndDestroyAllChildren();
          sceneManager_->destroySceneNode(rootNode_);
        } catch (...) {
        }
        rootNode_ = nullptr;
      }
    }
    stats_ = {};
    importedAssets_.reset();
    compatibleMaterials_.clear();
    generatedMaterialSources_.clear();
    unresolvedMaterials_.clear();
    if (Ogre::ParticleSystemManager::getSingletonPtr() != nullptr) {
      try {
        Ogre::ParticleSystemManager::getSingleton()
            .removeTemplatesByResourceGroup(resourceGroup_);
      } catch (...) {
      }
    }
    // Retire generated shader state while its factories and Ogre are alive,
    // not at the next load or after lighting teardown.
    try {
      releaseResources();
    } catch (const std::exception &error) {
      Ogre::LogManager::getSingleton().logMessage(
          "StaticMap resource teardown failed: " + std::string(error.what()));
    }
  }

  void syncDynamicTransforms() {
    for (auto &binding : bodies_) {
      if (binding.node == nullptr || binding.node == rootNode_ ||
          !binding.body.valid() || !world_->isEnabled(binding.body)) {
        continue;
      }
      const physics::Transform transform =
          world_->interpolatedTransform(binding.body);
      const Ogre::Quaternion orientation = toOgre(transform.rotation);
      const Ogre::Vector3 derivedPosition =
          toOgre(transform.position) - orientation * binding.localCenter;
      Ogre::Node *parent = binding.node->getParent();
      if (parent != nullptr) {
        const Ogre::Quaternion parentOrientation =
            parent->_getDerivedOrientation();
        binding.node->setPosition(parentOrientation.Inverse() *
                                  (derivedPosition - parent->_getDerivedPosition()) /
                                  parent->_getDerivedScale());
        binding.node->setOrientation(parentOrientation.Inverse() * orientation);
      } else {
        binding.node->setPosition(derivedPosition);
        binding.node->setOrientation(orientation);
      }
    }
  }

  struct BodyBinding {
    Ogre::SceneNode *node{};
    Ogre::Vector3 localCenter{Ogre::Vector3::ZERO};
    physics::BodyHandle body;
  };

  Ogre::SceneManager *sceneManager_{};
  physics::PhysicsWorld *world_{};
  std::unique_ptr<rendering::IEnvironment> environment_;
  Ogre::SceneNode *rootNode_{};
  std::vector<Ogre::Entity *> entities_;
  std::vector<Ogre::ParticleSystem *> mapParticles_;
  std::vector<Ogre::Light *> mapLights_;
  rendering::LightingSettings lightingSettings_;
  std::unordered_map<std::string, Ogre::Entity *> namedEntities_;
  std::vector<Ogre::SceneNode *> debugNodes_;
  std::vector<BodyBinding> bodies_;
  std::vector<AxisAlignedVolume> ladders_;
  LegacyMaterialCatalog materialCatalog_;
  std::unordered_map<std::string, Ogre::MaterialPtr> compatibleMaterials_;
  std::unique_ptr<ImportedAssetLoader> importedAssets_;
  std::unordered_map<std::string, std::string> generatedMaterialSources_;
  std::set<std::string> unresolvedMaterials_;
  double meshLodBias_{1.0};
  std::optional<content::MapDefinition> definition_;
  std::unordered_set<const content::AuthoredElement *> activeRenderables_;
  EntityRegistry registry_;
  std::uint64_t sequence_{};
  std::uint64_t particleMaterialSequence_{};
  physics::Vec3 spawn_{};
  StaticMapStats stats_;
  std::function<void(float)> progress_;
  std::size_t progressElementsDone_{};
  std::size_t progressElementsTotal_{};
  const Ogre::String resourceGroup_{"Run3Step6BContent"};
};

StaticMap::StaticMap(Ogre::SceneManager &sceneManager,
                     physics::PhysicsWorld &world)
    : implementation_(std::make_unique<Impl>(sceneManager, world)) {}
StaticMap::~StaticMap() = default;
StaticMap::StaticMap(StaticMap &&) noexcept = default;
StaticMap &StaticMap::operator=(StaticMap &&) noexcept = default;
StaticMapStats StaticMap::load(const StaticMapOptions &options) {
  return implementation_->load(options);
}
void StaticMap::unload() noexcept { implementation_->unload(); }
void StaticMap::setDebugDraw(bool enabled) {
  for (Ogre::SceneNode *node : implementation_->debugNodes_) {
    node->showBoundingBox(enabled);
  }
}
void StaticMap::syncDynamicTransforms() {
  implementation_->syncDynamicTransforms();
}
void StaticMap::shiftVisualOrigin(const physics::Vec3 offset) {
  if (implementation_->rootNode_ == nullptr) return;
  implementation_->rootNode_->setPosition(
      implementation_->rootNode_->getPosition() - toOgre(offset));
}
physics::Vec3 StaticMap::spawnPosition() const noexcept {
  return implementation_->spawn_;
}
const std::vector<AxisAlignedVolume> &StaticMap::ladderVolumes() const {
  return implementation_->ladders_;
}
const StaticMapStats &StaticMap::stats() const noexcept {
  return implementation_->stats_;
}
StaticMapResourceCounts StaticMap::resourceCounts() const noexcept {
  return {implementation_->entities_.size(),
          implementation_->mapParticles_.size(),
          implementation_->bodies_.size(),
          implementation_->rootNode_ != nullptr,
          implementation_->mapLights_.size()};
}
const content::MapDefinition &StaticMap::definition() const {
  if (!implementation_->definition_) {
    throw std::logic_error("StaticMap has no loaded definition");
  }
  return *implementation_->definition_;
}
EntityRegistry &StaticMap::registry() { return implementation_->registry_; }
const EntityRegistry &StaticMap::registry() const {
  return implementation_->registry_;
}
bool StaticMap::setNamedObjectVisible(std::string_view name,
                                      std::optional<bool> visible) {
  const auto found = implementation_->namedEntities_.find(std::string(name));
  if (found == implementation_->namedEntities_.end()) return false;
  found->second->setVisible(visible.value_or(!found->second->getVisible()));
  return true;
}

std::optional<NamedObjectBounds>
StaticMap::namedObjectBounds(std::string_view name) const {
  const auto found = implementation_->namedEntities_.find(std::string(name));
  if (found == implementation_->namedEntities_.end()) return std::nullopt;
  const Ogre::AxisAlignedBox box = found->second->getWorldBoundingBox(true);
  if (box.isNull() || box.isInfinite()) return std::nullopt;
  const Ogre::Vector3 center = box.getCenter();
  const Ogre::Vector3 half = box.getHalfSize();
  return NamedObjectBounds{{center.x, center.y, center.z},
                           {half.x, half.y, half.z}};
}

Ogre::Entity *StaticMap::namedObject(std::string_view name) const {
  const auto found = implementation_->namedEntities_.find(std::string(name));
  return found == implementation_->namedEntities_.end() ? nullptr : found->second;
}

bool StaticMap::setNamedObjectPhysicsEnabled(std::string_view name,
                                              bool enabled,
                                              bool includeChildren) {
  Ogre::Entity *entity = namedObject(name);
  if (entity == nullptr) return false;
  Ogre::SceneNode *node = entity->getParentSceneNode();
  if (node == nullptr) return false;
  bool found = false;
  for (auto &binding : implementation_->bodies_) {
    auto *candidate = static_cast<Ogre::Node *>(binding.node);
    while (candidate != nullptr && candidate != node && includeChildren)
      candidate = candidate->getParent();
    if (candidate == node) {
      if (enabled && !implementation_->world_->isEnabled(binding.body)) {
        binding.node->_update(true, true);
        const auto rotation = binding.node->_getDerivedOrientation();
        implementation_->world_->setTransform(binding.body,
            {fromOgre(binding.node->_getDerivedPosition() +
                      rotation * binding.localCenter), fromOgre(rotation)});
        implementation_->world_->setFrozen(binding.body, false);
        implementation_->world_->setLinearVelocity(binding.body, {});
      }
      implementation_->world_->setEnabled(binding.body, enabled);
      found = true;
    }
  }
  return found;
}

bool StaticMap::setNamedObjectFrozen(std::string_view name, bool frozen) {
  Ogre::Entity *entity = namedObject(name);
  if (entity == nullptr) return false;
  Ogre::SceneNode *node = entity->getParentSceneNode();
  if (node == nullptr) return false;
  for (auto &binding : implementation_->bodies_) {
    if (binding.node != node) continue;
    try {
      implementation_->world_->setFrozen(binding.body, frozen);
      return true;
    } catch (const std::invalid_argument &) {
      // Static triangle-map sections have no meaningful freeze state.
      continue;
    }
  }
  return false;
}

void StaticMap::prepareParticleSystem(Ogre::ParticleSystem &system) {
  implementation_->prepareParticleSystem(system);
}

Ogre::MeshPtr StaticMap::loadMesh(const std::string &source) {
  return implementation_->importedAssets_->load(source);
}

bool StaticMap::setNamedObjectMaterial(std::string_view name,
                                       std::string_view material) {
  Ogre::Entity *entity = namedObject(name);
  if (entity == nullptr || material.empty()) return false;
  applyCompatibleMaterials(*entity, material);
  return true;
}

void StaticMap::applyCompatibleMaterials(Ogre::Entity &entity,
                                         std::string_view overrideMaterial,
                                         std::optional<unsigned> overrideSubEntity) {
  for (unsigned index = 0; index < entity.getNumSubEntities(); ++index) {
    Ogre::SubEntity *subEntity = entity.getSubEntity(index);
    const bool overridden = !overrideMaterial.empty() &&
        (!overrideSubEntity || *overrideSubEntity == index);
    std::string legacy = overridden
        ? std::string(overrideMaterial) : subEntity->getMaterialName();
    // The mesh serializer listener may already have replaced the legacy name
    // while the shared mesh was loaded by a static section. Recover its source
    // name so dynamic instances reuse the same generated textured material
    // instead of looking up "Run3/CompatTexture/..." as legacy content.
    if (!overridden) {
      const auto generated =
          implementation_->generatedMaterialSources_.find(legacy);
      if (generated != implementation_->generatedMaterialSources_.end()) {
        legacy = generated->second;
      }
    }
    implementation_->assignCompatibleMaterial(subEntity, legacy);
  }
}

bool StaticMap::materialMatchesSource(
    const std::string_view runtimeMaterial,
    const std::string_view authoredMaterial) const noexcept {
  if (runtimeMaterial == authoredMaterial) return true;
  const auto found = implementation_->generatedMaterialSources_.find(
      std::string(runtimeMaterial));
  if (found != implementation_->generatedMaterialSources_.end() &&
      found->second == authoredMaterial) return true;
  // A mesh may have been loaded and rewritten by another scene section
  // before this StaticMap installed its serializer listener. Compatibility
  // materials deliberately retain the authored name after the last slash.
  return runtimeMaterial.size() > authoredMaterial.size() &&
         runtimeMaterial.compare(runtimeMaterial.size() - authoredMaterial.size(),
                                 authoredMaterial.size(), authoredMaterial) == 0 &&
         runtimeMaterial[runtimeMaterial.size() - authoredMaterial.size() - 1] == '/';
}

} // namespace run3::gameplay
