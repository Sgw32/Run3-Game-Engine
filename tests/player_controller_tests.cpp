#include <run3/app/EngineClock.hpp>
#include <run3/gameplay/LegacyMaterialCatalog.hpp>
#include <run3/gameplay/PlayerController.hpp>
#include <run3/physics/Physics.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <vector>

namespace {
namespace fs = std::filesystem;
using run3::gameplay::PlayerCommand;
using run3::gameplay::PlayerController;
using run3::physics::BodyDesc;
using run3::physics::BodyHandle;
using run3::physics::BodyMotion;
using run3::physics::CollisionGroup;
using run3::physics::PhysicsWorld;
using run3::physics::Shape;
using run3::physics::Vec3;

BodyHandle addBox(PhysicsWorld &world, Vec3 centre, Vec3 halfExtents,
                  CollisionGroup group = CollisionGroup::World) {
  BodyDesc description(Shape::box(halfExtents));
  description.motion = BodyMotion::Static;
  description.transform.position = centre;
  description.group = group;
  return world.createBody(description);
}

BodyHandle addFloor(PhysicsWorld &world) {
  return addBox(world, {0.0, -10.0, 0.0}, {1000.0, 10.0, 1000.0});
}

struct ScheduledResult {
  Vec3 position;
  std::size_t steps{};
};

ScheduledResult simulateAtRenderRate(unsigned renderHz) {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  static_cast<void>(floor);
  PlayerController player(world);
  player.spawn({0.0, 100.0, 0.0});
  player.setCommand(PlayerCommand{0.25, 1.0, 0.0, false, false, false});
  run3::EngineClock clock(run3::ClockMode::Fixed);
  ScheduledResult result;
  for (unsigned frame = 0; frame < renderHz * 2; ++frame) {
    const run3::ClockFrame timing =
        clock.advance(run3::EngineClock::Duration{1.0 / renderHz});
    for (std::size_t step = 0; step < timing.simulationSteps; ++step) {
      static_cast<void>(player.simulateFixedStep());
      ++result.steps;
    }
  }
  result.position = player.state().position;
  return result;
}
} // namespace

TEST_CASE("legacy materials retain diffuse textures without loading old shaders") {
  run3::gameplay::LegacyMaterialCatalog catalog;
  catalog.scan(fs::path(RUN3_TEST_SOURCE_DIR) / "tests" / "fixtures" /
               "materials");

  const auto inherited = catalog.find("run3/testchild");
  REQUIRE(inherited);
  CHECK(inherited->texture == "test_diffuse.dds");
  CHECK_FALSE(inherited->lighting);
  CHECK(inherited->transparent);
  CHECK(inherited->doubleSided);
  const auto opaqueMultipass = catalog.find("Run3/TestOpaqueChild");
  REQUIRE(opaqueMultipass);
  CHECK(opaqueMultipass->texture == "opaque_diffuse.dds");
  CHECK(opaqueMultipass->lighting);
  CHECK_FALSE(opaqueMultipass->transparent);
  const auto direct = catalog.find("Run3/TestDirect");
  REQUIRE(direct);
  CHECK(direct->texture == "direct.png");
  CHECK_FALSE(catalog.find("Run3/Missing"));
}

TEST_CASE("selected material quality overrides duplicate catalogue names") {
  const fs::path root = fs::path(RUN3_TEST_SOURCE_DIR) / "tests" / "fixtures" /
                        "material_priority";
  run3::gameplay::LegacyMaterialCatalog catalog;
  catalog.scan(root, root / "a-preferred");
  const auto selected = catalog.find("Run3/QualityChoice");
  REQUIRE(selected);
  CHECK(selected->texture == "preferred.dds");
}

TEST_CASE("static triangle fixture supports and raycasts the player") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  std::vector<Vec3> vertices{{-500, 0, -500}, {500, 0, 500},
                             {500, 0, -500}, {-500, 0, 500}};
  BodyDesc floor(Shape::triangleMesh(std::move(vertices),
                                     {0, 1, 2, 0, 3, 1}));
  floor.group = CollisionGroup::World;
  const BodyHandle floorBody = world.createBody(floor);
  PlayerController player(world);
  player.spawn({0, 110, 0});
  for (int step = 0; step < 180; ++step) {
    static_cast<void>(player.simulateFixedStep());
  }
  REQUIRE(player.state().position.y > 90.0);
  REQUIRE(player.state().position.y < 115.0);
  REQUIRE(floorBody.valid());
}

TEST_CASE("modal freeze pins the physical player capsule") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 300, 0});
  player.setFrozen(true);
  for (int step = 0; step < 120; ++step)
    static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().position.y == Catch::Approx(300.0));

  player.setFrozen(false);
  for (int step = 0; step < 30; ++step)
    static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().position.y < 300.0);
}

TEST_CASE("noclip can be toggled safely while a modal freeze is requested") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  PlayerController player(world);
  player.spawn({0, 300, 0});
  player.setFrozen(true);
  player.setNoclip(true);
  CHECK(player.state().noclip);
  player.setFrozen(false);
  player.setCommand({0, 1, 0, false, false, false});
  player.fixedUpdate(0.25);
  CHECK(player.state().position.z < 0.0);
  player.setNoclip(false);
  static_cast<void>(player.simulateFixedStep());
  CHECK_FALSE(player.state().noclip);
  CHECK(std::isfinite(player.state().position.y));
}

TEST_CASE("use ray reaches sequence buttons and doors behind trigger volumes") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  PlayerController player(world);
  player.spawn({0, 100, 0});
  BodyDesc trigger(Shape::box({40, 40, 5}));
  trigger.motion = BodyMotion::Kinematic;
  trigger.transform.position = {0, 150, -40};
  trigger.group = CollisionGroup::Trigger;
  trigger.mask = run3::physics::collisionMask(CollisionGroup::Player);
  trigger.trigger = true;
  const auto triggerHandle = world.createBody(trigger);
  BodyDesc button(Shape::box({20, 20, 5}));
  button.motion = BodyMotion::Kinematic;
  button.transform.position = {0, 150, -80};
  button.group = CollisionGroup::Button;
  button.mask = run3::physics::collisionMask(CollisionGroup::Player);
  button.trigger = true;
  button.metadata = {321, run3::physics::BodyType::Button, 0};
  auto buttonHandle = world.createBody(button);
  BodyDesc door(Shape::box({40, 50, 5}));
  door.motion = BodyMotion::Kinematic;
  door.transform.position = {0, 150, -120};
  door.group = CollisionGroup::Door;
  door.mask = run3::physics::collisionMask(CollisionGroup::Player);
  door.metadata = {322, run3::physics::BodyType::Door, 0};
  const auto doorHandle = world.createBody(door);

  REQUIRE(player.useRaycast().has_value());
  CHECK(player.useRaycast()->metadata.entityId == 321);
  buttonHandle.reset();
  REQUIRE(player.useRaycast().has_value());
  CHECK(player.useRaycast()->metadata.entityId == 322);
  CHECK(triggerHandle.valid());
  CHECK(doorHandle.valid());
}

TEST_CASE("use toggles a physical object held in front of the player") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});

  BodyDesc object(Shape::box({20, 20, 20}));
  object.motion = BodyMotion::Dynamic;
  object.massKg = 10.0;
  object.transform.position = {0, 150, -100};
  object.group = CollisionGroup::Dynamic;
  object.metadata = {77, run3::physics::BodyType::PhysicalObject, 0};
  auto objectBody = world.createBody(object);
  const auto wall = addBox(world, {0, 150, -150}, {100, 1000, 5});

  const auto hit = player.useRaycast();
  REQUIRE(hit.has_value());
  CHECK(player.togglePickedBody(*hit) ==
        run3::gameplay::ObjectPickResult::Picked);
  CHECK(player.pickedBodyId() == objectBody.id());
  for (unsigned step = 0; step < 120; ++step) {
    player.updatePickedBody();
    static_cast<void>(world.advance(PhysicsWorld::fixedStepSeconds));
  }
  const auto held = world.transform(objectBody);
  INFO("held position=" << held.position.x << "," << held.position.y << ","
                         << held.position.z);
  CHECK(held.position.z < -105.0);
  // The desired grab point is behind the wall at z=-150. A teleport-style
  // hold would put this 40-unit-wide box through it; the physical hold must
  // leave the box on the player's side of the contact plane.
  CHECK(held.position.z > -131.0);
  CHECK(floor.valid());
  CHECK(wall.valid());

  CHECK(player.togglePickedBody(*hit) ==
        run3::gameplay::ObjectPickResult::Released);
  CHECK(player.pickedBodyId() == 0);
  const double releasedHeight = world.transform(objectBody).position.y;
  static_cast<void>(world.advance(PhysicsWorld::fixedStepSeconds));
  CHECK(world.transform(objectBody).position.y < releasedHeight);
}

TEST_CASE("player walks runs jumps and remains upright") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  static_cast<void>(floor);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setCommand({0, 1, 0, false, true, false});
  player.fixedUpdate();
  REQUIRE(player.state().velocity.y == Catch::Approx(360.0));
  REQUIRE(player.state().velocity.z == Catch::Approx(-300.0));
  static_cast<void>(world.advance(PhysicsWorld::fixedStepSeconds));
  player.setCommand({0, 1, 0, true, false, false});
  player.fixedUpdate();
  REQUIRE(player.state().velocity.z == Catch::Approx(-520.0));
}

TEST_CASE("player strafe follows camera right at rotated headings") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setYawRadians(3.14159265358979323846 * 0.5);
  player.setCommand({1, 0, 0, false, false, false});
  player.fixedUpdate();
  CHECK(player.state().velocity.x == Catch::Approx(0.0).margin(0.001));
  CHECK(player.state().velocity.z == Catch::Approx(-300.0));
  static_cast<void>(floor);
}

TEST_CASE("noclip strafe follows camera right at rotated headings") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setYawRadians(3.14159265358979323846 * 0.5);
  player.setNoclip(true);
  player.setCommand({1, 0, 0, false, false, false});
  player.fixedUpdate(1.0);
  CHECK(player.state().position.x == Catch::Approx(0.0).margin(0.001));
  CHECK(player.state().position.z == Catch::Approx(-650.0));
}

TEST_CASE("duck preserves feet and blocked ceiling prevents unduck") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setCommand({0, 0, 0, false, false, true});
  player.fixedUpdate();
  REQUIRE(player.state().crouched);
  REQUIRE(player.state().position.y == Catch::Approx(55.0));
  const auto ceiling = addBox(world, {0, 150, 0}, {50, 10, 50});
  player.setCommand({});
  player.fixedUpdate();
  REQUIRE(player.state().crouched);
  static_cast<void>(floor);
  static_cast<void>(ceiling);
}

TEST_CASE("stair probe raises capsule over a low obstacle") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  const auto step = addBox(world, {0, 15, -40}, {80, 15, 10});
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setCommand({0, 1, 0, false, false, false});
  player.fixedUpdate();
  REQUIRE(player.state().position.y == Catch::Approx(135.0));
  static_cast<void>(floor);
  static_cast<void>(step);
}

TEST_CASE("noclip teleport parent motion and ladder motion are explicit") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.teleport({10, 200, 30});
  REQUIRE(player.state().position.x == Catch::Approx(10.0));
  player.applyParentMotion({5, 2, -3});
  player.fixedUpdate();
  REQUIRE(player.state().position.x == Catch::Approx(15.0));

  player.setOnLadder(true);
  player.setCommand({0, 1, 0, false, false, false});
  player.fixedUpdate();
  REQUIRE(player.state().velocity.y == Catch::Approx(220.0));

  player.setNoclip(true);
  player.setCommand({0, 1, 1, false, false, false});
  player.fixedUpdate(1.0);
  REQUIRE(player.state().noclip);
  REQUIRE(player.state().position.y > 600.0);
  player.setNoclip(false);
  REQUIRE_FALSE(player.state().noclip);
  static_cast<void>(floor);
}

TEST_CASE("script parent binding pins the capsule and suppresses player drift") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setParented(true);
  player.setCommand({0, 1, 0, true, true, false});
  player.applyParentMotion({5, 2, -3});
  static_cast<void>(player.simulateFixedStep());
  const auto attached = player.state();
  CHECK(attached.parented);
  CHECK(attached.position.x == Catch::Approx(5.0));
  CHECK(attached.position.y == Catch::Approx(102.0));
  CHECK(attached.position.z == Catch::Approx(-3.0));
  CHECK(attached.velocity.x == Catch::Approx(0.0));
  CHECK(attached.velocity.y == Catch::Approx(0.0));
  CHECK(attached.velocity.z == Catch::Approx(0.0));

  player.setParented(false);
  player.setCommand({});
  static_cast<void>(player.simulateFixedStep());
  CHECK_FALSE(player.state().parented);
  CHECK(player.state().velocity.y < 0.0);
  static_cast<void>(floor);
}

TEST_CASE("new noclip flies independently while preserving the scripted train binding") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setParented(true);
  player.applyParentMotion({5, 2, -3});
  static_cast<void>(player.simulateFixedStep());
  const auto attached = player.state().position;

  player.setNoclip(true);
  for (int step = 0; step < 10; ++step) {
    player.applyParentMotion({50, 20, -30});
    static_cast<void>(player.simulateFixedStep());
  }
  CHECK(player.state().parented);
  CHECK(player.state().position == attached);

  player.setCommand({0, 1, 0, false, false, false});
  player.applyParentMotion({50, 20, -30});
  static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().position.x == Catch::Approx(attached.x));
  CHECK(player.state().position.y == Catch::Approx(attached.y));
  CHECK(player.state().position.z < attached.z);
  const auto freePosition = player.state().position;

  // Leaving noclip resumes attachment without replaying ignored train deltas.
  player.setNoclip(false);
  player.setCommand({});
  player.applyParentMotion({5, 2, -3});
  static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().position.x == Catch::Approx(freePosition.x + 5));
  CHECK(player.state().position.y == Catch::Approx(freePosition.y + 2));
  CHECK(player.state().position.z == Catch::Approx(freePosition.z - 3));
}

TEST_CASE("use and weapon queries use the Run3 raycast API") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto wall = addBox(world, {0, 150, -150}, {50, 100, 10});
  PlayerController player(world);
  player.spawn({0, 100, 0});
  const auto use = player.useRaycast();
  const auto weapon = player.weaponRaycast();
  REQUIRE(use);
  REQUIRE(weapon);
  REQUIRE(use->body == wall.id());
  REQUIRE(weapon->body == wall.id());
}

TEST_CASE("deterministic replay is render-rate independent") {
  const ScheduledResult at30 = simulateAtRenderRate(30);
  const ScheduledResult at60 = simulateAtRenderRate(60);
  const ScheduledResult at144 = simulateAtRenderRate(144);
  REQUIRE(at30.steps == 120);
  REQUIRE(at60.steps == 120);
  REQUIRE(at144.steps == 120);
  REQUIRE(at30.position.x == Catch::Approx(at60.position.x).margin(0.01));
  REQUIRE(at30.position.z == Catch::Approx(at60.position.z).margin(0.01));
  REQUIRE(at144.position.x == Catch::Approx(at60.position.x).margin(0.01));
  REQUIRE(at144.position.z == Catch::Approx(at60.position.z).margin(0.01));
}

TEST_CASE("fixed-step command replay is repeatable") {
  const auto run = [] {
    PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
    const auto floor = addFloor(world);
    PlayerController player(world);
    player.spawn({0, 100, 0});
    const std::vector<run3::gameplay::ReplayFrame> replay{
        {{0, 1, 0, false, false, false}, 30},
        {{1, 0, 0, true, false, false}, 30},
        {{0, 0, 0, false, true, false}, 1},
        {{0, 0, 0, false, false, true}, 20}};
    run3::gameplay::runReplay(player, replay);
    static_cast<void>(floor);
    return player.state();
  };
  const auto first = run();
  const auto second = run();
  REQUIRE(first.position.x == Catch::Approx(second.position.x).margin(1e-6));
  REQUIRE(first.position.y == Catch::Approx(second.position.y).margin(1e-6));
  REQUIRE(first.position.z == Catch::Approx(second.position.z).margin(1e-6));
  REQUIRE(first.crouched == second.crouched);
}

#include "player_health_cases.inc"
