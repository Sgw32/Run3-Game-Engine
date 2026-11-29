#include <run3/rendering/OgreResourceCleanup.hpp>
#include <run3/rendering/OgreOverlayCleanup.hpp>

#include <OgreLogManager.h>
#include <OgreOverlaySystem.h>
#include <OgrePass.h>
#include <OgreResourceGroupManager.h>
#include <OgreRoot.h>
#include <OgreTechnique.h>
#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace {
struct OgreResources {
  Ogre::LogManager logs;
  std::unique_ptr<Ogre::Root> root;
  OgreResources() {
    logs.createLog("ResourceLifecycle", true, false, true);
    root = std::make_unique<Ogre::Root>("", "", "");
    Ogre::RTShader::ShaderGenerator::initialize();
  }
  ~OgreResources() { Ogre::RTShader::ShaderGenerator::destroy(); }
};
}

TEST_CASE("Map and loading shaders retire before material names are reused",
          "[step9b][lifecycle]") {
  OgreResources fixture;
  auto &groups = Ogre::ResourceGroupManager::getSingleton();
  auto &materials = Ogre::MaterialManager::getSingleton();
  auto &generator = Ogre::RTShader::ShaderGenerator::getSingleton();
  groups.createResourceGroup("Persistent");
  auto persistent = materials.create("Unrelated", "Persistent");
  persistent->createTechnique()->createPass();
  REQUIRE(generator.createShaderBasedTechnique(persistent->getTechnique(0),
                                               Ogre::MSN_SHADERGEN));
  for (int cycle = 0; cycle < 5; ++cycle) {
    for (const auto &group : {"Run3Step6BContent", "Run3LoadingScreen"}) {
      groups.createResourceGroup(group);
      auto material = materials.create("ReusedName", group);
      // Vary source state under the same name across loads. No renderer or
      // window is needed to check RTSS's material ownership table.
      material->createTechnique()->createPass()->setLightingEnabled(cycle % 2 == 0);
      REQUIRE(generator.createShaderBasedTechnique(material->getTechnique(0),
                                                   Ogre::MSN_SHADERGEN));
      REQUIRE(generator.getRenderState(Ogre::MSN_SHADERGEN, *material) != nullptr);
      run3::rendering::retireResourceGroupShaders(group);
      CHECK(generator.getRenderState(Ogre::MSN_SHADERGEN, *material) == nullptr);
      CHECK(generator.getRenderState(Ogre::MSN_SHADERGEN, *persistent) != nullptr);
      groups.destroyResourceGroup(group);
    }
  }
}

TEST_CASE("Map overlay teardown releases nested elements and allows recreation",
          "[step9b][lifecycle]") {
  OgreResources fixture;
  Ogre::OverlaySystem system;
  auto &overlays = Ogre::OverlayManager::getSingleton();
  auto *unrelated = overlays.create("PersistentOverlay");
  for (int cycle = 0; cycle < 5; ++cycle) {
    auto *overlay = overlays.create("MapOverlay");
    auto *panel = static_cast<Ogre::OverlayContainer *>(
        overlays.createOverlayElement("Panel", "MapPanel"));
    auto *nested = static_cast<Ogre::OverlayContainer *>(
        overlays.createOverlayElement("Panel", "NestedPanel"));
    auto *text = overlays.createOverlayElement("TextArea", "MapText");
    nested->addChild(text);
    panel->addChild(nested);
    overlay->add2D(panel);
    run3::rendering::destroyOverlayTree(*overlay);
    CHECK(overlays.getByName("MapOverlay") == nullptr);
    CHECK_FALSE(overlays.hasOverlayElement("MapPanel"));
    CHECK_FALSE(overlays.hasOverlayElement("NestedPanel"));
    CHECK_FALSE(overlays.hasOverlayElement("MapText"));
    CHECK(overlays.getByName("PersistentOverlay") == unrelated);
  }
}
