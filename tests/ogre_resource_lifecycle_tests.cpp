#include <run3/rendering/OgreResourceCleanup.hpp>
#include <run3/rendering/OgreOverlayCleanup.hpp>
#include <run3/rendering/OgreLogNoiseFilter.hpp>
#include <run3/rendering/Run3SceneManager.hpp>
#include <OgreFrustum.h>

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

TEST_CASE("Shared shadow caster drops alpha texture and generated state between maps", "[step9b][lifecycle][shadow]") {
  OgreResources fixture;
  auto &materials = Ogre::MaterialManager::getSingleton();
  auto &generator = Ogre::RTShader::ShaderGenerator::getSingleton();
  auto caster = materials.create("PersistentCaster", Ogre::RGN_DEFAULT);
  if (caster->getNumTechniques() == 0) caster->createTechnique();
  auto *technique = caster->getTechnique(0);
  if (technique->getNumPasses() == 0) technique->createPass();
  auto *pass = technique->getPass(0);
  pass->setLightingEnabled(false);
  for (int cycle = 0; cycle < 4; ++cycle) {
    // An empty sampler exercises pass/RTSS ownership without requiring a
    // GPU TextureManager or opening a window in this CPU lifecycle test.
    pass->createTextureUnitState();
    pass->setSceneBlending(Ogre::SBT_TRANSPARENT_ALPHA);
    pass->setAlphaRejectSettings(Ogre::CMPF_GREATER_EQUAL, 128);
    caster->setTransparencyCastsShadows(true);
    REQUIRE(generator.createShaderBasedTechnique(pass->getParent(), Ogre::MSN_SHADERGEN));
    run3::rendering::retireShadowCasterMaterial(*caster);
    CHECK(generator.getRenderState(Ogre::MSN_SHADERGEN, *caster) == nullptr);
    CHECK(pass->getNumTextureUnitStates() == 0);
    CHECK(pass->getAlphaRejectFunction() == Ogre::CMPF_ALWAYS_PASS);
    CHECK(pass->getSourceBlendFactor() == Ogre::SBF_ONE);
    CHECK(pass->getDestBlendFactor() == Ogre::SBF_ZERO);
    CHECK_FALSE(caster->getTransparencyCastsShadows());
  }
}

TEST_CASE("Texture log filtering retains warnings and failures", "[step9b][log]") {
  OgreResources fixture;
  run3::rendering::OgreLogNoiseFilter filter;
  for (const auto level : {Ogre::LML_NORMAL, Ogre::LML_WARNING, Ogre::LML_CRITICAL}) {
    bool skip = false;
    filter.messageLogged("Texture 'test.dds': Loading 1 faces ...", level, false, "", skip);
    CHECK(skip == (level == Ogre::LML_NORMAL));
  }
  bool skip = false;
  filter.messageLogged("Error loading texture missing.dds", Ogre::LML_NORMAL, false, "", skip);
  CHECK_FALSE(skip);
}

TEST_CASE("Map shadow teardown clears every shader projector slot", "[step9b][lifecycle][shadow]") {
  OgreResources fixture;
  run3::rendering::Run3SceneManager scene("ShadowReset", 4);
  Ogre::Frustum previousMapCamera;
  auto *parameters = const_cast<Ogre::AutoParamDataSource *>(scene._getAutoParamDataSource());
  for (std::size_t slot = 0; slot < OGRE_MAX_SIMULTANEOUS_LIGHTS; ++slot)
    parameters->setTextureProjector(&previousMapCamera, slot);
  scene.releaseMapShadows();
  // Null projectors resolve to identity without touching a retired camera.
  // In particular, slots above zero must not survive the transition.
  for (std::size_t slot = 0; slot < OGRE_MAX_SIMULTANEOUS_LIGHTS; ++slot)
    CHECK(parameters->getTextureViewProjMatrix(slot) == Ogre::Matrix4::IDENTITY);
}
