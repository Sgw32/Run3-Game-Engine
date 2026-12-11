#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <run3/rendering/Lighting.hpp>
#include <run3/rendering/StableShadowCamera.hpp>
#include <OgreRoot.h>
#include <run3/app/Configuration.hpp>
#include <run3/app/AppPaths.hpp>
#include <run3/gameplay/LegacyMaterialCatalog.hpp>
#include <run3/gameplay/SemiInfiniteWorld.hpp>
#include <run3/gameplay/OgreNodeAttachment.hpp>
#include <run3/gameplay/OgreFacialPoseLayout.hpp>
#include <run3/gameplay/OgreNpcBodyFit.hpp>
#include <run3/gameplay/OgreNpcAnimationBlend.hpp>
#include <OgreDefaultHardwareBufferManager.h>
#include <OgreMeshManager.h>
#include <OgreMaterialManager.h>
#include <OgreResourceGroupManager.h>
#include <OgreSceneManager.h>
#include <OgreEntity.h>
#include <OgreSubEntity.h>
#include <OgreSubMesh.h>
#include <limits>
#include <map>
#include <optional>
#include <set>

using namespace run3;
using namespace run3::rendering;

TEST_CASE("NPC animation crossfades preserve facial tracks and interrupted blends", "[npc][animation]") {
  Ogre::AnimationStateSet states;
  auto *idle = states.createAnimationState("Idle1", 0, 2);
  auto *walk = states.createAnimationState("Walk", 0, 2);
  auto *attack = states.createAnimationState("Attack", 0, 1);
  auto *face = states.createAnimationState("Run3/Facial/test", 0, 1);
  face->setEnabled(true); face->setWeight(0.7F);
  gameplay::detail::NpcAnimationBlend blend;
  blend.start(states, *idle, true);
  CHECK(idle->getWeight() == Catch::Approx(1));
  blend.start(states, *walk, true);
  blend.advance(0.1);
  CHECK(idle->getWeight() == Catch::Approx(0.5));
  CHECK(walk->getWeight() == Catch::Approx(0.5));
  blend.start(states, *attack, false);
  blend.advance(0.1);
  CHECK(idle->getWeight() + walk->getWeight() + attack->getWeight() == Catch::Approx(1));
  blend.advance(0.1);
  CHECK_FALSE(idle->getEnabled()); CHECK_FALSE(walk->getEnabled());
  CHECK(attack->getWeight() == Catch::Approx(1));
  CHECK_FALSE(attack->getLoop());
  CHECK(face->getEnabled()); CHECK(face->getWeight() == Catch::Approx(0.7));
}

TEST_CASE("NPC automatic body fit keeps the feet at the floor", "[npc][body-fit]") {
  const auto models = std::filesystem::path(RUN3_TEST_SOURCE_DIR) /
      "Games/The Long Way/TheLongWay/run3/models";
  if (!std::filesystem::exists(models / "mvd01.mesh")) SKIP("TLW content absent");
  Ogre::Root root("", "", "");
  Ogre::DefaultHardwareBufferManager buffers;
  Ogre::MaterialManager::getSingleton().initialise();
  auto &resources = Ogre::ResourceGroupManager::getSingleton();
  resources.addResourceLocation(models.string(), "FileSystem", "NpcBodyFit");
  auto *scene = root.createSceneManager();
  for (const auto *name : {"mvd01.mesh", "fac_soldier01.mesh"}) {
    CAPTURE(name);
    auto mesh = Ogre::MeshManager::getSingleton().load(name, "NpcBodyFit");
    gameplay::prepareFacialPoseLayout(*mesh);
    auto *entity = scene->createEntity(mesh);
    const float authoredScale = std::string(name) == "mvd01.mesh" ? 80.f : 2.f;
    const auto orientation = Ogre::Quaternion(Ogre::Degree(35), Ogre::Vector3::UNIT_Y);
    const auto base = gameplay::detail::automaticNpcBodyFit(*entity, "Walk", orientation,
        Ogre::Vector3(authoredScale), Ogre::Vector3::UNIT_SCALE);
    REQUIRE(base.has_value());
    for (const float scaleMultiplier : {1.f, 0.8f}) {
      const Ogre::Vector3 scale(authoredScale * scaleMultiplier);
      for (const float correctionY : {1.f, 0.85f}) {
        CAPTURE(scaleMultiplier, correctionY);
        const auto fit = gameplay::detail::automaticNpcBodyFit(*entity, "Walk", orientation,
            scale, Ogre::Vector3(1, correctionY, 1));
        REQUIRE(fit.has_value());
        CHECK(fit->halfExtents.y == Catch::Approx(
            base->halfExtents.y * scaleMultiplier * correctionY));
        const auto lifted = gameplay::detail::automaticNpcBodyFit(*entity, "Walk", orientation,
            scale, Ogre::Vector3(1, correctionY, 1), 30);
        REQUIRE(lifted.has_value());
        CHECK(lifted->halfExtents == fit->halfExtents);
        CHECK((lifted->visualOffset.y - fit->visualOffset.y) * scale.y ==
              Catch::Approx(30));
        float lowestFoot = std::numeric_limits<float>::max();
        auto states = entity->getAllAnimationStates()->getAnimationStateIterator();
        while (states.hasMoreElements()) {
          const auto animation = states.getNext()->getAnimationName();
          if (animation.find("Walk") == std::string::npos &&
              animation.find("Idle") == std::string::npos) continue;
          // Check twice the fitter's sampling rate, including between samples.
          for (int i = 0; i < 64; ++i) {
            const auto bounds = gameplay::detail::animationPoseBounds(*entity, animation,
                entity->getAnimationState(animation)->getLength() * i / 64);
            REQUIRE(bounds.has_value());
            const auto posed = gameplay::detail::scaledNpcPoseBounds(*bounds, orientation, scale);
            const auto foot = posed.getMinimum().y + fit->visualOffset.y * scale.y;
            // Body centre is placed halfExtents.y above the floor by settling.
            lowestFoot = std::min(lowestFoot, foot + fit->halfExtents.y);
          }
        }
        CHECK(lowestFoot >= -0.25f); // less than 2.5 mm between sampled poses
        CHECK(lowestFoot <= 0.25f);
      }
    }
    scene->destroyEntity(entity);
  }
}

TEST_CASE("Facial pose targets allocate blend buffers before NPC construction",
          "[npc][facial][regression]") {
  const auto models = std::filesystem::path(RUN3_TEST_SOURCE_DIR) /
      "Games/The Long Way/TheLongWay/run3/models";
  if (!std::filesystem::exists(models / "mvd01.mesh")) SKIP("TLW content absent");
  Ogre::Root root("", "", "");
  Ogre::DefaultHardwareBufferManager buffers;
  Ogre::MaterialManager::getSingleton().initialise();
  auto &resources = Ogre::ResourceGroupManager::getSingleton();
  resources.addResourceLocation(models.string(), "FileSystem", "FacialRegression");
  auto *scene = root.createSceneManager();
  for (const auto *name : {"mvd01.mesh", "director01fac.mesh", "alex_mezhin02.mesh"}) {
    CAPTURE(name);
    auto mesh = Ogre::MeshManager::getSingleton().load(name, "FacialRegression");
    // mvd01's original animations omit targets later used by speech. This
    // reproduces the null buffer at OgreEntity.cpp:1006 without dereferencing it.
    if (std::string(name) == "mvd01.mesh") {
      auto *before = scene->createEntity(mesh);
      bool missing = false;
      for (const auto *pose : mesh->getPoseList()) {
        if (pose->getTarget() != 0 &&
            before->getSubEntity(pose->getTarget() - 1)->_getSoftwareVertexAnimVertexData() == nullptr)
          missing = true;
      }
      CHECK(missing);
      scene->destroyEntity(before);
    }
    gameplay::prepareFacialPoseLayout(*mesh);
    gameplay::prepareFacialPoseLayout(*mesh); // shared NPC meshes reuse the layout
    auto *entity = scene->createEntity(mesh);
    for (const auto *pose : mesh->getPoseList()) {
      const auto target = pose->getTarget();
      if (target == 0) {
        REQUIRE(entity->_getSoftwareVertexAnimVertexData() != nullptr);
      } else {
        REQUIRE(target <= entity->getNumSubEntities());
        REQUIRE(entity->getSubEntity(target - 1)->_getSoftwareVertexAnimVertexData() != nullptr);
      }
    }
    auto *speech = mesh->createAnimation("speech-regression", 1.0F);
    std::map<unsigned short, Ogre::VertexPoseKeyFrame *> keyframes;
    for (std::size_t index = 0; index < mesh->getPoseList().size(); ++index) {
      const auto target = mesh->getPoseList()[index]->getTarget();
      if (keyframes.count(target) == 0)
        keyframes[target] = speech->createVertexTrack(target, Ogre::VAT_POSE)
                                ->createVertexPoseKeyFrame(0.0F);
      keyframes[target]->addPoseReference(static_cast<unsigned short>(index), 0.1F);
    }
    entity->refreshAvailableAnimationState();
    entity->addSoftwareAnimationRequest(false);
    entity->getAnimationState("speech-regression")->setEnabled(true);
    for (int frame = 0; frame < 3; ++frame) {
      entity->getAnimationState("speech-regression")->getParent()->_notifyDirty();
      CHECK_NOTHROW(entity->_updateAnimation());
    }
    entity->removeSoftwareAnimationRequest(false);
    scene->destroyEntity(entity);
  }
  root.destroySceneManager(scene);
  Ogre::MeshManager::getSingleton().removeAll();
}

TEST_CASE("Directional shadow tiles ignore viewer rotation and snap to texels",
          "[shadow][camera]") {
  // Frustum construction needs Ogre's CPU services, not a render system.
  Ogre::Root root("", "", "");
  Ogre::SceneNode viewerNode(nullptr), lightNode(nullptr), shadowNode(nullptr),
                  cullNode(nullptr);
  Ogre::Camera viewer("viewer", nullptr), shadow("shadow", nullptr),
               cull("cull", nullptr);
  Ogre::Light sun("sun");
  viewerNode.attachObject(&viewer);
  shadowNode.attachObject(&shadow);
  cullNode.attachObject(&cull);
  lightNode.attachObject(&sun);
  sun.setType(Ogre::Light::LT_DIRECTIONAL);
  shadow.setCullingFrustum(&cull);
  viewerNode.setPosition(100, 200, 300);
  lightNode.setDirection(Ogre::Vector3(0.3F, -1, -0.2F).normalisedCopy());
  StableShadowCamera setup({6000, 100000, 500000}, 2048);
  for (std::size_t tile = 0; tile < 3; ++tile) {
    setup.getShadowCamera(nullptr, &viewer, nullptr, &sun, &shadow, tile);
    const auto position = shadowNode.getPosition();
    const auto orientation = shadowNode.getOrientation();
    const auto width = shadow.getOrthoWindowWidth();
    CHECK(shadow.getFarClipDistance() > shadow.getNearClipDistance());
    CHECK(cull.getOrthoWindowWidth() == width);
    CHECK(cullNode.getPosition() == position);
    viewerNode.setOrientation(Ogre::Quaternion(Ogre::Degree(137), Ogre::Vector3::UNIT_Y));
    viewer.setFOVy(Ogre::Degree(95));
    setup.getShadowCamera(nullptr, &viewer, nullptr, &sun, &shadow, tile);
    CHECK(shadowNode.getPosition() == position);
    CHECK(shadowNode.getOrientation() == orientation);
    CHECK(shadow.getOrthoWindowWidth() == width);
    // Light-space camera coordinates must lie on the world-texel grid.
    const auto local = orientation.Inverse() * position;
    const auto texel = width / 2048;
    CHECK(local.x / texel == Catch::Approx(std::round(local.x / texel)).margin(0.01));
    CHECK(local.y / texel == Catch::Approx(std::round(local.y / texel)).margin(0.01));
  }
  shadow.setCullingFrustum(nullptr);
  viewerNode.detachAllObjects();
  shadowNode.detachAllObjects();
  cullNode.detachAllObjects();
  lightNode.detachAllObjects();
}

TEST_CASE("Directional shadow volume contains the kilometre range at shallow sun angles",
          "[shadow][camera][range]") {
  Ogre::Root root("", "", "");
  Ogre::SceneNode viewerNode(nullptr), lightNode(nullptr), shadowNode(nullptr), cullNode(nullptr);
  Ogre::Camera viewer("viewer", nullptr), shadow("shadow", nullptr), cull("cull", nullptr);
  Ogre::Light sun("sun");
  viewerNode.attachObject(&viewer);
  shadowNode.attachObject(&shadow);
  cullNode.attachObject(&cull);
  lightNode.attachObject(&sun);
  sun.setType(Ogre::Light::LT_DIRECTIONAL);
  shadow.setCullingFrustum(&cull);
  viewerNode.setPosition(-5000, -9000, 3000);
  lightNode.setDirection(Ogre::Vector3(1, -0.05F, 1).normalisedCopy());
  StableShadowCamera setup({directionalShadowFadeEnd, directionalShadowFadeEnd,
                            directionalShadowFadeEnd}, 512);
  for (const float yaw : {0.0F, 90.0F, 180.0F}) {
    viewerNode.setOrientation(Ogre::Quaternion(Ogre::Degree(yaw), Ogre::Vector3::UNIT_Y));
    setup.getShadowCamera(nullptr, &viewer, nullptr, &sun, &shadow, 0);
    for (const auto axis : {Ogre::Vector3::UNIT_X, Ogre::Vector3::UNIT_Y, Ogre::Vector3::UNIT_Z})
      for (const float sign : {-1.0F, 1.0F}) {
        const auto point = viewerNode.getPosition() + axis * (sign * directionalShadowFadeStart);
        CHECK(shadow.isVisible(point));
        CHECK(cull.isVisible(point));
      }
  }
  shadow.setCullingFrustum(nullptr);
  viewerNode.detachAllObjects();
  shadowNode.detachAllObjects();
  cullNode.detachAllObjects();
  lightNode.detachAllObjects();
}

TEST_CASE("NPC attachment preserves legacy correction order and authored offsets",
          "[npc][attachment]") {
  Ogre::SceneNode map(nullptr), carrier(nullptr), saw(nullptr);
  map.addChild(&carrier);
  carrier.addChild(&saw);
  map.setPosition(100, 20, -30);
  map.setOrientation(Ogre::Quaternion(Ogre::Degree(30), Ogre::Vector3::UNIT_Y));
  carrier.setPosition(5, 6, 7);
  carrier.setOrientation(
      Ogre::Quaternion(Ogre::Degree(90), Ogre::Vector3::UNIT_X));
  carrier.setScale(0.01F, 0.01F, 0.01F);
  saw.setPosition(0, 0, 2500);
  saw.setOrientation(
      Ogre::Quaternion(Ogre::Degree(180), Ogre::Vector3::UNIT_Y));
  saw.setScale(7000, 7000, 7000);
  const auto originalPosition = carrier.getPosition();
  const auto originalLocalOrientation = carrier.getOrientation();

  Ogre::SceneNode npc(nullptr), bone(nullptr);
  npc.setPosition(-5689, -9242, 2324);
  npc.setScale(90, 90, 90);
  npc.setOrientation(
      Ogre::Quaternion(Ogre::Degree(60), Ogre::Vector3::UNIT_Y));
  bone.setPosition(1, 2, 3);
  bone.setOrientation(
      Ogre::Quaternion(Ogre::Degree(45), Ogre::Vector3::UNIT_Z));
  gameplay::OgreNodeAttachment attachment(carrier, npc, bone);

  for (int frame = 0; frame < 2; ++frame) {
    attachment.update();
    const auto hand = originalPosition + npc.convertLocalToWorldPosition(bone.getPosition());
    const auto orientation = originalLocalOrientation * bone.getOrientation();
    CHECK(carrier._getDerivedPosition().positionEquals(hand, 0.01F));
    CHECK(carrier._getDerivedOrientation().equals(orientation, Ogre::Degree(0.01F)));
    CHECK(carrier._getDerivedScale().positionEquals({0.01F, 0.01F, 0.01F}));
    CHECK(saw._getDerivedScale().positionEquals({70, 70, 70}, 0.001F));
    CHECK(saw._getDerivedPosition().positionEquals(
        hand + orientation * Ogre::Vector3(0, 0, 25), 0.01F));
    CHECK(saw.getParent() == &carrier);
    npc.translate(10, 20, 30);
    npc.setOrientation(Ogre::Quaternion(Ogre::Degree(120), Ogre::Vector3::UNIT_Y));
    bone.setOrientation(Ogre::Quaternion::IDENTITY);
  }
  attachment.restore();
  CHECK(carrier.getPosition() == originalPosition);
  CHECK(carrier.getOrientation() == originalLocalOrientation);
  CHECK(carrier.getScale().positionEquals({0.01F, 0.01F, 0.01F}));
  CHECK(saw.getPosition() == Ogre::Vector3(0, 0, 2500));
}

TEST_CASE("Lighting pipeline and shadow keys reject typos") {
  for(const auto *key:{"legacy-forward","deferred","pbr","fast-forward"})
    CHECK(pipelineName(parseLightingPipeline(key))==key);
  CHECK_THROWS(parseLightingPipeline("PBR"));
  CHECK_THROWS(parseShadowQuality("automatic"));
  CHECK(shadowBudget(ShadowQuality::Off,LightingPipeline::Pbr).textures==0);
  CHECK(shadowBudget(ShadowQuality::High,LightingPipeline::Pbr).splits==3);
  for (const auto pipeline : {LightingPipeline::LegacyForward,
                              LightingPipeline::FastForward,
                              LightingPipeline::Pbr,
                              LightingPipeline::Deferred})
    CHECK(shadowBudget(ShadowQuality::High,pipeline).textures==6);
  CHECK(shadowBudget(ShadowQuality::Low,LightingPipeline::Pbr).resolution==512);
  CHECK(shadowBudget(ShadowQuality::Ultra,LightingPipeline::Pbr).resolution==4096);
  CHECK(shadowBudget(ShadowQuality::Low,LightingPipeline::Pbr).distance==25000);
  CHECK(shadowBudget(ShadowQuality::High,LightingPipeline::Pbr).distance==500000);
  CHECK(shadowBudget(ShadowQuality::Ultra,LightingPipeline::Pbr).distance==500000);
}
TEST_CASE("Lighting CLI overrides user and content config") {
  const auto cli=parseCommandLine({"run3_shell","--lighting-pipeline","pbr",
      "--shadow-quality","high","--shadow-update-interval","3",
      "--exposure","2","--lighting-lab"},
      std::filesystem::path(RUN3_TEST_SOURCE_DIR));
  const auto config=Configuration::merge({{"render.lighting_pipeline","legacy-forward"}},
      {{"render.lighting_pipeline","fast-forward"},{"render.shadow_quality","off"}},cli.values);
  CHECK(config.valueOr("render.lighting_pipeline","")=="pbr");
  CHECK(config.valueOr("render.shadow_quality","")=="high");
  CHECK(config.valueOr("render.shadow_update_interval","")=="3");
  CHECK(config.valueOr("render.exposure","")=="2");
}
TEST_CASE("Optional surface maps fall back without discarding base colour") {
  MaterialDescription surface;
  surface.name="fixture";surface.diffuse={.2F,.3F,.4F,1};
  surface.diffuseMap.name="albedo.dds";surface.normalMap.name="missing.dds";
  surface.aoMap.name="missing-ao.dds";
  const auto warnings=resolveMaterial(surface,{"albedo.dds"});
  REQUIRE(warnings.size()==2);
  CHECK(surface.diffuseMap.name=="albedo.dds");
  CHECK(surface.normalMap.name.empty());CHECK(surface.aoMap.name.empty());
  CHECK(surface.diffuse[0]==.2F);
  CHECK(surface.diffuseMap.colourSpace==ColourSpace::Srgb);
  CHECK(surface.normalMap.colourSpace==ColourSpace::Linear);
  surface.roughness=std::numeric_limits<float>::quiet_NaN();
  CHECK_THROWS(resolveMaterial(surface,{}));
}

TEST_CASE("Station lightmaps retain inherited textures and mesh UV1",
          "[lightmap][content][regression]") {
  const auto content = std::filesystem::path(RUN3_TEST_SOURCE_DIR) /
      "Games/The Long Way/TheLongWay";
  if (!std::filesystem::exists(content / "run3/models/tstan.mesh"))
    SKIP("TLW content absent");
  gameplay::LegacyMaterialCatalog catalog;
  catalog.scan(content, content / "run3/mats/high");
  for (unsigned index = 0; index < 36; ++index) {
    CAPTURE(index);
    const auto material = catalog.find("tstan/LightMapped" + std::to_string(index));
    REQUIRE(material.has_value());
    const auto &surface = material->surface;
    CHECK_FALSE(surface.diffuseMap.name.empty());
    CHECK(surface.lightmap.name.rfind("TStan_Map2_LightMap", 0) == 0);
    CHECK(std::filesystem::exists(content / "run3/mats/high" / surface.lightmap.name));
    CHECK(surface.lightmapTexCoordSet == 1);
    CHECK_FALSE(surface.lightmapModulatesLighting);
    CHECK(surface.lighting);
  }
  REQUIRE(catalog.find("Run3/highDetailFullLightmapped2"));
  CHECK(catalog.find("Run3/highDetailFullLightmapped2")->surface.lightmapModulatesLighting);
  auto surface = catalog.find("tstan/LightMapped0")->surface;
  auto available = std::vector<std::string>{surface.diffuseMap.name,
      surface.normalMap.name, surface.specularMap.name, surface.lightmap.name};
  static_cast<void>(resolveMaterial(surface, available));
  CHECK(surface.lightmap.name == "TStan_Map2_LightMap0.dds");
  available.pop_back();
  CHECK_FALSE(resolveMaterial(surface, available).empty());
  CHECK(surface.lightmap.name.empty());

  Ogre::Root root("", "", "");
  Ogre::DefaultHardwareBufferManager buffers;
  Ogre::MaterialManager::getSingleton().initialise();
  Ogre::ResourceGroupManager::getSingleton().addResourceLocation(
      (content / "run3/models").string(), "FileSystem", "LightmapRegression");
  for (const auto &name : catalog.names())
    if (name.rfind("tstan/", 0) == 0)
      Ogre::MaterialManager::getSingleton().create(name, "LightmapRegression");
  auto mesh = Ogre::MeshManager::getSingleton().load("tstan.mesh", "LightmapRegression");
  unsigned lightmappedParts{};
  for (const auto *sub : mesh->getSubMeshes()) {
    if (sub->getMaterialName().rfind("tstan/LightMapped", 0) != 0) continue;
    ++lightmappedParts;
    const auto *vertices = sub->useSharedVertices ? mesh->sharedVertexData : sub->vertexData;
    REQUIRE(vertices != nullptr);
    CHECK(vertices->vertexDeclaration->findElementBySemantic(Ogre::VES_TEXTURE_COORDINATES, 1));
  }
  CHECK(lightmappedParts > 0);
  mesh.reset();
  Ogre::ResourceGroupManager::getSingleton().destroyResourceGroup("LightmapRegression");
}
TEST_CASE("Legacy gloss maps monotonically to PBR roughness") {
  CHECK(roughnessFromShininess(0)==Catch::Approx(1));
  CHECK(roughnessFromShininess(128)<roughnessFromShininess(32));
  CHECK(roughnessFromShininess(1e8F)==Catch::Approx(.045));
  CHECK_THROWS(roughnessFromShininess(-1));
}
TEST_CASE("Specular fallback stays dim and tight without a mask") {
  MaterialDescription surface;
  surface.name = "glossless";
  surface.specular = {.8F, .7F, .6F};
  surface.shininess = 16.0F;
  surface.roughness = .8F;
  static_cast<void>(resolveMaterial(surface, {}));
  CHECK(surface.specular[0] == Catch::Approx(.08F));
  CHECK(surface.specular[1] == Catch::Approx(.08F));
  CHECK(surface.shininess == Catch::Approx(64.0F));
  CHECK(surface.roughness == Catch::Approx(.35F));
}
TEST_CASE("Material inheritance preserves separate per-material light budgets") {
  gameplay::LegacyMaterialCatalog catalog;
  catalog.scan(std::filesystem::path(RUN3_TEST_SOURCE_DIR)/"tests/fixtures/lighting/materials");
  REQUIRE(catalog.find("Child"));
  const auto child=catalog.find("Child")->surface;
  CHECK(child.lightLimit==3);
  CHECK(child.normalMap.name=="n.png");CHECK(child.specularMap.name=="s.png");
  CHECK(child.aoMap.name=="ao.png");CHECK(child.shininess==64);
  CHECK(child.diffuse[0]==Catch::Approx(.7));
  CHECK(catalog.find("FixedTwo")->surface.lightLimit==2);
  CHECK(catalog.find("ParallaxThree")->surface.lightLimit==3);
  CHECK(catalog.find("Two")->surface.lightLimit==2);
  CHECK(catalog.find("Eight")->surface.lightLimit==8);
  CHECK(catalog.find("Cutout")->surface.surface==Surface::Cutout);
  const auto transparentPlaceholder =
      catalog.find("TransparentInheritedPlaceholder");
  REQUIRE(transparentPlaceholder);
  CHECK(transparentPlaceholder->surface.surface == Surface::Transparent);
  CHECK(transparentPlaceholder->surface.diffuseMap.name == "wire.dds");
  CHECK(transparentPlaceholder->surface.specularMap.name.empty());
  const auto transparentGloss = catalog.find("TransparentAuthoredGloss");
  REQUIRE(transparentGloss);
  CHECK(transparentGloss->surface.specularMap.name == "glass_gloss.dds");
  const auto transparentAlias = catalog.find("TransparentLegacyAlias");
  REQUIRE(transparentAlias);
  CHECK(transparentAlias->surface.surface == Surface::Transparent);
  CHECK(transparentAlias->surface.diffuseMap.name == "wire.dds");
  CHECK(transparentAlias->surface.specularMap.name.empty());
  const auto animated = catalog.find("AnimatedScreen");
  REQUIRE(animated);
  CHECK_FALSE(animated->surface.lighting);
  CHECK(animated->surface.diffuseMap.name == "screen1.png");
  CHECK(animated->surface.diffuseAnimationFrames ==
        std::vector<std::string>{"screen1.png", "screen2.png", "screen3.png"});
  CHECK(animated->surface.diffuseAnimationDuration == Catch::Approx(1.5F));
  const auto generated = catalog.find("GeneratedAnimation");
  REQUIRE(generated);
  CHECK(generated->surface.diffuseAnimationBase == "caustic.png");
  CHECK(generated->surface.diffuseAnimationFrameCount == 32);
  CHECK(generated->surface.diffuseAnimationDuration == Catch::Approx(5.0F));
  CHECK(generated->surface.diffuseScrollU == Catch::Approx(0.25F));
  CHECK(generated->surface.diffuseScrollV == Catch::Approx(-0.5F));
  CHECK(generated->surface.diffuseRotate == Catch::Approx(0.125F));
  REQUIRE(generated->surface.diffuseWaveAnimations.size() == 1);
  CHECK(generated->surface.diffuseWaveAnimations.front().transform ==
        TextureTransform::ScaleU);
  CHECK(generated->surface.diffuseWaveAnimations.front().waveform ==
        TextureWaveform::Triangle);
  const auto unmapped = catalog.find("UnmappedGloss");
  REQUIRE(unmapped);
  auto unmappedGloss = unmapped->surface;
  static_cast<void>(resolveMaterial(unmappedGloss, {"glossless.png"}));
  CHECK(unmappedGloss.specular[0] == Catch::Approx(.08F));
  CHECK(unmappedGloss.shininess == Catch::Approx(64.0F));
  const auto additive = catalog.find("AdditiveParticle");
  REQUIRE(additive);
  CHECK(additive->surface.surface == Surface::Additive);
  const auto multipass = catalog.find("LitMultipass");
  REQUIRE(multipass);
  CHECK(multipass->surface.surface != Surface::Additive);
}
TEST_CASE("Derived overlay replaces remaster namespaces with fallback") {
  const auto root=std::filesystem::path(RUN3_TEST_SOURCE_DIR)/"tests/fixtures/lighting";
  auto paths=AppPaths::resolve(root/"shell",root/"original",root/"user");
  paths.setContentOverlay(root/"overlay");
  CHECK(paths.contentPath("run3/maps/test.scene")==root/"overlay/run3/maps/test.scene");
  CHECK(paths.contentPath("run3/maps/absent.scene")==root/"original/run3/maps/absent.scene");
  CHECK(paths.contentPath("run3/game/test.material")==root/"overlay/run3/game/test.material");
  CHECK(paths.contentPath("run3/game/absent.material")==root/"original/run3/game/absent.material");
  CHECK(paths.contentPath("run3/fonts/test.fontdef")==root/"overlay/run3/fonts/test.fontdef");
  CHECK(paths.contentPath("run3/fonts/absent.fontdef")==root/"original/run3/fonts/absent.fontdef");
  CHECK(paths.contentPath("run3/bblocks/test.json")==root/"overlay/run3/bblocks/test.json");
  CHECK(paths.contentPath("run3/bblocks/absent.json")==root/"original/run3/bblocks/absent.json");
  CHECK(paths.contentPath("run3/shaders/test.cg")==root/"overlay/run3/shaders/test.cg");
  CHECK(paths.contentPath("run3/shaders/absent.cg")==root/"original/run3/shaders/absent.cg");
  CHECK(paths.contentPath("run3/lua/denied.lua")==root/"original/run3/lua/denied.lua");
  CHECK_THROWS(paths.contentPath("../escape"));
  CHECK_THROWS(paths.setContentOverlay(root/"missing"));
}

TEST_CASE("Luniverse manifest and seeded biome tiles are deterministic") {
  const auto root=std::filesystem::path(RUN3_TEST_SOURCE_DIR)/
      "derived-content/luniverse/run3/bblocks/block_manifest.json";
  const auto manifest=gameplay::loadBlockManifest(root);
  REQUIRE(manifest.blocks.size()>=11);
  const gameplay::SeededBlockGenerator first(manifest,0x123456789abcdef0ULL,
                                              "01_BACKROOMS_20");
  const gameplay::SeededBlockGenerator second(manifest,0x123456789abcdef0ULL,
                                               "01_BACKROOMS_20");
  CHECK(first.blockFor({0,0,0}).id=="01_BACKROOMS_20");
  CHECK(first.blockFor({137,0,-91}).id==second.blockFor({137,0,-91}).id);
  // These fixed vectors are also consumed by tools/luniverse_map_viewer.py's
  // uint64 generator and prevent the editor and runtime algorithms drifting.
  CHECK(first.blockFor({-1,0,0}).id=="15_WOODROOMS_20x20x5");
  CHECK(first.blockFor({12,0,12}).id=="03_POOLROOMS_20");
  CHECK(first.blockFor({137,0,-91}).id=="09_OFFICE_20x20x5");
  CHECK(first.biomeFor({1,0,1})==first.biomeFor({2,0,2}));
  const auto &tile=first.blockFor({0,0,0});
  CHECK(tile.dimensionsCm.x==2000);
  CHECK(tile.dimensionsCm.y==2000);
  CHECK(tile.ports.size()==4);
  CHECK(gameplay::opposite(gameplay::BlockSide::North)==
        gameplay::BlockSide::South);

  const auto &standard=manifest.blocks.at(0);
  const auto houseIterator=std::find_if(
      manifest.blocks.begin(),manifest.blocks.end(),[](const auto &block) {
        return block.id=="05_HOUSE70_120x80";
      });
  REQUIRE(houseIterator!=manifest.blocks.end());
  const auto &house=*houseIterator;
  const auto standardSouth=std::find_if(
      standard.ports.begin(),standard.ports.end(),[](const auto &port) {
        return port.side==gameplay::BlockSide::South;
      });
  const auto houseNorth=std::find_if(
      house.ports.begin(),house.ports.end(),[](const auto &port) {
        return port.side==gameplay::BlockSide::North;
      });
  REQUIRE(standardSouth!=standard.ports.end());
  REQUIRE(houseNorth!=house.ports.end());
  const auto standardOrigin=gameplay::alignedBlockOrigin(
      {},*houseNorth,*standardSouth);
  CHECK(standardOrigin.x==Catch::Approx(0));
  CHECK(standardOrigin.y==Catch::Approx(500));
  CHECK(standardOrigin.z==Catch::Approx(-5000));

  std::set<std::string> generatedMeshes;
  bool foundCompatibleLargeFeature=false;
  std::optional<gameplay::BlockPlacement> visibleHouse;
  for(std::int64_t z=-40;z<=40;++z) {
    for(std::int64_t x=-40;x<=40;++x) {
      const auto placement=first.placementForCell({x,0,z});
      REQUIRE(placement.definition!=nullptr);
      CHECK(x>=placement.anchor.x);
      CHECK(0>=placement.anchor.y);
      CHECK(z>=placement.anchor.z);
      CHECK(x<placement.anchor.x+placement.widthCells);
      CHECK(0<placement.anchor.y+placement.heightCells);
      CHECK(z<placement.anchor.z+placement.depthCells);
      const auto repeated=first.placementForCell(placement.anchor);
      CHECK(repeated.definition->id==placement.definition->id);
      CHECK(repeated.widthCells==placement.widthCells);
      CHECK(repeated.depthCells==placement.depthCells);
      if(placement.widthCells==1 && placement.depthCells==1)
        CHECK(placement.definition->ports.size()==4);
      if(placement.widthCells==2 &&
         (placement.depthCells==1 || placement.depthCells==3))
        foundCompatibleLargeFeature=true;
      CHECK_FALSE((placement.widthCells==2 && placement.depthCells==2));
      if(placement.widthCells==6 && placement.depthCells==4)
        visibleHouse=placement;
      generatedMeshes.insert(placement.definition->mesh);
    }
  }
  CHECK(foundCompatibleLargeFeature);
  CHECK(generatedMeshes.size()>=5);
  REQUIRE(visibleHouse);
  CHECK(visibleHouse->anchor.y==-1);
  CHECK(visibleHouse->heightCells==8);
  const auto houseAtBasement=first.placementForCell(
      {visibleHouse->anchor.x,-1,visibleHouse->anchor.z});
  const auto houseAtGround=first.placementForCell(
      {visibleHouse->anchor.x,0,visibleHouse->anchor.z});
  const auto houseAboveGround=first.placementForCell(
      {visibleHouse->anchor.x,1,visibleHouse->anchor.z});
  CHECK(houseAtBasement.anchor==visibleHouse->anchor);
  CHECK(houseAtGround.anchor==visibleHouse->anchor);
  CHECK(houseAboveGround.anchor==visibleHouse->anchor);
  CHECK(houseAtGround.definition->id==visibleHouse->definition->id);
  CHECK(houseAboveGround.definition->id==visibleHouse->definition->id);

  // Vertical layouts are deterministic and use the manifest's 500 cm stack
  // grid. A tall landmark owns every level through its declared height.
  const auto upper=first.placementForCell({7,1,9});
  CHECK(upper.rootCm.y==Catch::Approx(
      upper.anchor.y*static_cast<double>(manifest.gridCm)));
  CHECK(upper.definition->id==second.placementForCell({7,1,9}).definition->id);
  bool foundTallVolume=false;
  for(std::int64_t z=-100;z<=100 && !foundTallVolume;++z) {
    for(std::int64_t x=-100;x<=100 && !foundTallVolume;++x) {
      const auto occupied=first.placementForCell({x,-1,z});
      if(occupied.heightCells<=1) continue;
      CHECK(occupied.anchor.y<=-1);
      CHECK(-1<occupied.anchor.y+occupied.heightCells);
      const auto bottom=first.placementForCell(
          {x,occupied.anchor.y,z});
      CHECK(bottom.anchor==occupied.anchor);
      CHECK(bottom.definition->id==occupied.definition->id);
      foundTallVolume=true;
    }
  }
  CHECK(foundTallVolume);

  const auto findPort=[](const gameplay::BlockPlacement &placement,
                         gameplay::BlockSide side) {
    return std::find_if(placement.definition->ports.begin(),
                        placement.definition->ports.end(),
                        [side](const auto &candidate) {
                          return candidate.side==side;
                        });
  };
  const auto socketWorld=[](const gameplay::BlockPlacement &placement,
                            const gameplay::BlockPort &port) {
    return physics::Vec3{
        placement.rootCm.x+port.positionCm.x,
        placement.rootCm.y+port.positionCm.z,
        placement.rootCm.z-port.positionCm.y};
  };
  // Every macro's horizontal backbone must cross both boundaries, including
  // where a 40x20 or 40x60 feature replaces multiple 20 m cells.
  for(std::int64_t macroZ=-8;macroZ<=8;++macroZ) {
    const std::int64_t z=macroZ*4+1;
    std::int64_t x=-48;
    while(x<48) {
      const auto left=first.placementForCell({x,0,z});
      const std::int64_t nextX=left.anchor.x+left.widthCells;
      const auto right=first.placementForCell({nextX,0,z});
      if(left.widthCells==6 || right.widthCells==6) {
        x=std::max(nextX,right.anchor.x+
            static_cast<std::int64_t>(right.widthCells));
        continue;
      }
      const auto east=findPort(left,gameplay::BlockSide::East);
      const auto west=findPort(right,gameplay::BlockSide::West);
      REQUIRE(east!=left.definition->ports.end());
      REQUIRE(west!=right.definition->ports.end());
      const auto a=socketWorld(left,*east);
      const auto b=socketWorld(right,*west);
      CHECK(a.x==Catch::Approx(b.x));
      CHECK(a.y==Catch::Approx(b.y));
      CHECK(a.z==Catch::Approx(b.z));
      x=nextX;
    }
  }
  // X=2 inside every six-cell macro column is reserved as an uninterrupted
  // north/south route and never intersects a large feature footprint.
  for(std::int64_t macroX=-8;macroX<=8;++macroX) {
    const std::int64_t x=macroX*6+2;
    for(std::int64_t z=-32;z<32;++z) {
      const auto near=first.placementForCell({x,0,z});
      const auto far=first.placementForCell({x,0,z+1});
      if(near.widthCells==6 || far.widthCells==6) continue;
      const auto south=findPort(near,gameplay::BlockSide::South);
      const auto north=findPort(far,gameplay::BlockSide::North);
      REQUIRE(south!=near.definition->ports.end());
      REQUIRE(north!=far.definition->ports.end());
      const auto a=socketWorld(near,*south);
      const auto b=socketWorld(far,*north);
      CHECK(a.x==Catch::Approx(b.x));
      CHECK(a.y==Catch::Approx(b.y));
      CHECK(a.z==Catch::Approx(b.z));
    }
  }
}
TEST_CASE("Lighting material roles preserve unlit alpha and exclude volume noise") {
  gameplay::LegacyMaterialCatalog catalog;
  catalog.scan(std::filesystem::path(RUN3_TEST_SOURCE_DIR)/"tests/fixtures/lighting/materials");
  const auto leaves = catalog.find("UnlitLeaves");
  REQUIRE(leaves);
  CHECK_FALSE(leaves->surface.lighting);
  CHECK(leaves->surface.surface == Surface::Cutout);
  CHECK(leaves->surface.alphaCutoff == Catch::Approx(129.0 / 255.0));
  const auto glass = catalog.find("Glass");
  REQUIRE(glass);
  CHECK_FALSE(glass->surface.lighting);
  CHECK(glass->surface.surface == Surface::Transparent);
  CHECK(glass->surface.diffuse[3] == Catch::Approx(.3));
  CHECK(glass->surface.diffuseMap.name.empty());
  CHECK(glass->surface.reflectionMap.name == "env_glass.png");
  CHECK(glass->surface.reflectionMapping == ReflectionMapping::Spherical);
  CHECK(glass->surface.reflectionWeight == Catch::Approx(.1));
  const auto sky = catalog.find("SkyDirections");
  REQUIRE(sky);
  CHECK_FALSE(sky->surface.lighting);
  CHECK(sky->surface.reflectionMapping == ReflectionMapping::CubeDirection);
  CHECK(sky->surface.diffuseMap.name.empty());
  const auto volume = catalog.find("VolumeEffect");
  REQUIRE(volume);
  CHECK(volume->surface.diffuseMap.name.empty());
  CHECK_FALSE(volume->surface.compatibilityNotes.empty());
  const auto maps = catalog.find("NamedMaps");
  REQUIRE(maps);
  CHECK(maps->surface.diffuseMap.name == "base.png");
  CHECK(maps->surface.normalMap.name == "named-normal.png");
  CHECK(maps->surface.specularMap.name == "gloss.png");
  CHECK(maps->surface.reflectionMapping == ReflectionMapping::Cube);
  CHECK(maps->surface.reflectionMap.name == "morning.jpg");
  const auto overlay = catalog.find("OverlayButton");
  REQUIRE(overlay);
  CHECK(overlay->surface.diffuseMap.name == "overlay-button.png");
  CHECK_FALSE(overlay->surface.lighting);
}

TEST_CASE("Legacy buttonGUI texture aliases resolve from shipped content") {
  gameplay::LegacyMaterialCatalog catalog;
  const auto content = std::filesystem::path(RUN3_TEST_SOURCE_DIR) /
                       "Games/The Long Way/TheLongWay";
  catalog.scan(content);
  const auto antique = catalog.find("TLW/AntiqueButton1");
  REQUIRE(antique);
  CHECK(antique->surface.diffuseMap.name == "antuque_shop_portraits.jpg");
  CHECK_FALSE(antique->surface.lighting);
  const auto inventory = catalog.find("Inventory/Portmone");
  REQUIRE(inventory);
  CHECK_FALSE(inventory->surface.diffuseMap.name.empty());
  const auto homeTv = catalog.find("TLW/HomeTvAnim");
  REQUIRE(homeTv);
  CHECK_FALSE(homeTv->surface.lighting);
  REQUIRE(homeTv->surface.diffuseAnimationFrames.size() == 5);
  CHECK(homeTv->surface.diffuseAnimationFrames.front() == "vesti_anim1.jpg");
  CHECK(homeTv->surface.diffuseAnimationFrames.back() == "vesti_anim5.jpg");
  CHECK(homeTv->surface.diffuseAnimationDuration == Catch::Approx(30.0F));
  const auto tvHum = catalog.find("TV_HUM");
  REQUIRE(tvHum);
  CHECK_FALSE(tvHum->surface.lighting);
  CHECK(tvHum->surface.diffuseAnimationFrames ==
        std::vector<std::string>{"kvan01.dds", "kvan02.dds", "kvan03.dds"});
  CHECK(tvHum->surface.diffuseAnimationDuration == Catch::Approx(0.3F));
  const auto tvHum2 = catalog.find("TV_HUM2");
  REQUIRE(tvHum2);
  CHECK(tvHum2->surface.diffuseAnimationFrames ==
        std::vector<std::string>{"petr01.dds", "petr02.dds", "petr03.dds"});
  CHECK(tvHum2->surface.diffuseAnimationDuration == Catch::Approx(5.0F));
  const auto scope = catalog.find("SCOPE_MATERIAL01");
  REQUIRE(scope);
  CHECK(scope->surface.diffuseMap.name == "scope_phl.dds");
  CHECK(scope->surface.diffuseScrollU == Catch::Approx(2.0F));
  CHECK(scope->surface.diffuseScrollV == Catch::Approx(0.0F));
}

TEST_CASE("Legacy converted materials resolve absent TGA names to selected DDS") {
  gameplay::LegacyMaterialCatalog catalog;
  const auto content = std::filesystem::path(RUN3_TEST_SOURCE_DIR) /
                       "Games/The Long Way/TheLongWay";
  catalog.scan(content, content / "run3/mats/high");

  const auto vodniki = catalog.find("VODNIKI1material_18");
  REQUIRE(vodniki);
  CHECK(vodniki->surface.diffuseMap.name == "vodniki1_material_18.dds");
  CHECK(vodniki->surface.surface == Surface::Transparent);
  CHECK_FALSE(vodniki->surface.lighting);
}
