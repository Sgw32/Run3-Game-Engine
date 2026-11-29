#include <run3/gameplay/ImportedMaterial.hpp>
#include <AssimpLoader.h>
#include <assimp/material.h>
#include <assimp/GltfMaterial.h>
#include <OgreRoot.h>
#include <OgreDefaultHardwareBufferManager.h>
#include <OgreMaterialManager.h>
#include <OgreMeshManager.h>
#include <OgreSkeleton.h>
#include <OgreSubMesh.h>
#include <OgreLogManager.h>
#include <OgreResourceGroupManager.h>
#include <OgreTextureManager.h>
#include <OgreDataStream.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <filesystem>
#include <memory>

namespace {
struct Resources {
  Ogre::LogManager logs;
  std::unique_ptr<Ogre::Root> root;
  std::unique_ptr<Ogre::DefaultHardwareBufferManager> buffers;
  std::unique_ptr<Ogre::DefaultTextureManager> textures;
  Resources() {
    const auto evidence = std::filesystem::path(RUN3_TEST_SOURCE_DIR) / "build/verification";
    std::filesystem::create_directories(evidence);
    logs.createLog((evidence / "assimp-import-tests.log").string(), true, false);
    root = std::make_unique<Ogre::Root>("", "", "");
    buffers = std::make_unique<Ogre::DefaultHardwareBufferManager>();
    textures = std::make_unique<Ogre::DefaultTextureManager>();
    Ogre::ResourceGroupManager::getSingleton().createResourceGroup("ImportTests");
  }
  ~Resources() {
    Ogre::ResourceGroupManager::getSingleton().destroyResourceGroup("ImportTests");
  }
};
}

TEST_CASE("Modern Assimp converts FBX geometry and animated skeletons into Ogre resources", "[assimp]") {
  Resources resources;
  AssimpLoader loader;
  AssimpLoader::Options options;
  options.params = AssimpLoader::LP_QUIET_MODE;
  options.materialResolver = [](unsigned index, const aiMaterial&, const aiScene&) {
    auto &manager = Ogre::MaterialManager::getSingleton();
    auto name = "Material/" + std::to_string(index);
    auto material = manager.getByName(name, "ImportTests");
    return material ? material : manager.create(name, "ImportTests");
  };
  unsigned number = 0;
  for (const auto *model : {"box.fbx", "animation_with_skeleton.fbx", "cubes_nonames.fbx",
                             "cubes_with_mirroring_and_pivot.fbx", "box.fbx"}) {
    CAPTURE(model);
    auto mesh = Ogre::MeshManager::getSingleton().createManual(
        "FBX/" + std::to_string(number++), "ImportTests");
    Ogre::SkeletonPtr skeleton;
    const auto source = std::filesystem::path(RUN3_TEST_SOURCE_DIR) / "assimp/test/models/FBX" / model;
    REQUIRE(loader.load(source.string(), mesh.get(), skeleton, options));
    REQUIRE(mesh->getNumSubMeshes() > 0);
    CHECK_FALSE(mesh->getBounds().isNull());
    CHECK(mesh->getBoundingSphereRadius() >=
          Ogre::Math::boundingRadiusFromAABB(mesh->getBounds()));
    CHECK(mesh->getSubMesh(0)->indexData->indexCount > 0);
    if (std::string(model) == "animation_with_skeleton.fbx") {
      REQUIRE(skeleton);
      CHECK(skeleton->getGroup() == "ImportTests");
      CHECK(skeleton->getNumBones() > 0);
      CHECK(skeleton->getNumAnimations() > 0);
    } else CHECK_FALSE(skeleton);
  }
}

TEST_CASE("Assimp resource streams resolve OBJ material sidecars safely", "[assimp]") {
  Resources resources;
  auto &groups = Ogre::ResourceGroupManager::getSingleton();
  const auto folder = std::filesystem::path(RUN3_TEST_SOURCE_DIR) / "tests/fixtures/assimp/models";
  groups.addResourceLocation(folder.string(), "FileSystem", "ImportTests");
  AssimpLoader loader;
  AssimpLoader::Options options;
  bool foundSidecar = false;
  options.materialResolver = [&](unsigned, const aiMaterial &material, const aiScene&) {
    aiString name, texture;
    material.Get(AI_MATKEY_NAME, name);
    if (std::string(name.C_Str()) == "SharedName") {
      REQUIRE(material.GetTexture(aiTextureType_DIFFUSE, 0, &texture) == AI_SUCCESS);
      CHECK(std::string(texture.C_Str()) == "textures/checker.png");
      foundSidecar = true;
    }
    auto result = Ogre::MaterialManager::getSingleton().getByName(name.C_Str(), "ImportTests");
    return result ? result : Ogre::MaterialManager::getSingleton().create(name.C_Str(), "ImportTests");
  };
  auto mesh = Ogre::MeshManager::getSingleton().createManual("StreamOBJ", "ImportTests");
  Ogre::SkeletonPtr skeleton;
  REQUIRE(loader.load(groups.openResource("triangle.obj", "ImportTests"), "obj", mesh.get(), skeleton, options));
  CHECK(foundSidecar);
  REQUIRE(mesh->getNumSubMeshes() == 1);
  CHECK(mesh->getSubMesh(0)->indexData->indexCount == 3);
  // Ogre pads mesh bounds; inspect the converted vertex positions directly.
  auto *vertices = mesh->getSubMesh(0)->vertexData;
  const auto *position = vertices->vertexDeclaration->findElementBySemantic(Ogre::VES_POSITION);
  auto buffer = vertices->vertexBufferBinding->getBuffer(position->getSource());
  auto *bytes = static_cast<unsigned char*>(buffer->lock(Ogre::HardwareBuffer::HBL_READ_ONLY));
  Ogre::AxisAlignedBox bounds;
  for (std::size_t i = 0; i < vertices->vertexCount; ++i) {
    float *point = nullptr;
    position->baseVertexPointerToElement(bytes + i * buffer->getVertexSize(), &point);
    bounds.merge(Ogre::Vector3(point));
  }
  buffer->unlock();
  CHECK(bounds.getMinimum().x == Catch::Approx(-50));
  CHECK(bounds.getMaximum().y == Catch::Approx(100));
}

TEST_CASE("Assimp stream imports report malformed data instead of succeeding", "[assimp]") {
  Resources resources;
  AssimpLoader loader;
  auto mesh = Ogre::MeshManager::getSingleton().createManual("Invalid", "ImportTests");
  const std::string text = "not a valid FBX document";
  Ogre::DataStreamPtr data(new Ogre::MemoryDataStream(
      const_cast<char*>(text.data()), text.size(), false, true));
  Ogre::SkeletonPtr skeleton;
  CHECK_FALSE(loader.load(data, "fbx", mesh.get(), skeleton));
}

TEST_CASE("glTF embedded textures UV1 and repeated node names survive conversion", "[assimp]") {
  Resources resources;
  AssimpLoader loader;
  AssimpLoader::Options options;
  unsigned embedded = 0;
  options.materialResolver = [&](unsigned index, const aiMaterial &material, const aiScene &scene) {
    aiString path;
    if (material.GetTexture(aiTextureType_DIFFUSE, 0, &path) == AI_SUCCESS) {
      const auto *image = scene.GetEmbeddedTexture(path.C_Str());
      REQUIRE(image != nullptr);
      CHECK(image->mHeight == 0);
      CHECK(image->mWidth > 0);
      ++embedded;
    }
    return Ogre::MaterialManager::getSingleton().create("GLTF/" + std::to_string(index), "ImportTests");
  };
  auto mesh = Ogre::MeshManager::getSingleton().createManual("GLTF", "ImportTests");
  Ogre::SkeletonPtr skeleton;
  auto source = std::filesystem::path(RUN3_TEST_SOURCE_DIR) / "tests/fixtures/assimp/models/surfaces.gltf";
  REQUIRE(loader.load(source.string(), mesh.get(), skeleton, options));
  REQUIRE(mesh->getNumSubMeshes() == 3);
  CHECK(embedded == 3);
  CHECK(mesh->getBounds().getMinimum().x < -1.5F);
  CHECK(mesh->getBounds().getMaximum().x > 1.5F);
  for (auto *sub : mesh->getSubMeshes())
    CHECK(sub->vertexData->vertexDeclaration->findElementBySemantic(Ogre::VES_TEXTURE_COORDINATES, 1) != nullptr);
}

TEST_CASE("Imported materials preserve PBR factors alpha and texture color spaces", "[assimp]") {
  aiMaterial input;
  aiColor4D base(0.2F, 0.4F, 0.6F, 0.8F);
  input.AddProperty(&base, 1, AI_MATKEY_BASE_COLOR);
  float opacity = 0.8F;
  input.AddProperty(&opacity, 1, AI_MATKEY_OPACITY);
  float rough = 0.7F, metal = 0.9F, cutoff = 0.3F;
  input.AddProperty(&rough, 1, AI_MATKEY_ROUGHNESS_FACTOR);
  input.AddProperty(&metal, 1, AI_MATKEY_METALLIC_FACTOR);
  input.AddProperty(&cutoff, 1, AI_MATKEY_GLTF_ALPHACUTOFF);
  aiString mode("MASK"), diffuse("textures/wood.png"), normal("*0");
  input.AddProperty(&mode, AI_MATKEY_GLTF_ALPHAMODE);
  input.AddProperty(&diffuse, AI_MATKEY_TEXTURE(aiTextureType_BASE_COLOR, 0));
  input.AddProperty(&normal, AI_MATKEY_TEXTURE(aiTextureType_NORMALS, 0));
  auto material = run3::gameplay::importedMaterial(input,
      [](const std::string &path, bool srgb) { return (srgb ? "color/" : "data/") + path; });
  CHECK(material.diffuse[0] == Catch::Approx(0.2F));
  CHECK(material.diffuse[3] == Catch::Approx(0.8F));
  CHECK(material.roughness == Catch::Approx(0.7F));
  CHECK(material.metallic == Catch::Approx(0.9F));
  CHECK(material.surface == run3::rendering::Surface::Cutout);
  CHECK(material.alphaCutoff == Catch::Approx(0.3F));
  CHECK(material.diffuseMap.name == "color/textures/wood.png");
  CHECK(material.normalMap.name == "data/*0");
}
