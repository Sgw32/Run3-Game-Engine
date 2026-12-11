#include <run3/air3/AirPathFind.hpp>
#include <run3/gameplay/DynamicPhysicsScene.hpp>
#include <run3/gameplay/PlayerController.hpp>
#include <run3/physics/PhysicsQuery.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Catch::Matchers::WithinAbs;
using run3::gameplay::DynamicEntityDesc;
using run3::gameplay::DynamicPhysicsScene;
using run3::gameplay::GameplayPhysicsEventType;
using run3::physics::BodyDesc;
using run3::physics::BodyMotion;
using run3::physics::BodyType;
using run3::physics::CollisionGroup;
using run3::physics::PhysicsConfig;
using run3::physics::PhysicsWorld;
using run3::physics::Shape;
using run3::physics::Transform;
using run3::physics::Vec3;

constexpr double step = PhysicsWorld::fixedStepSeconds;

BodyDesc playerBody(Vec3 position = {}) {
  BodyDesc description{Shape::capsule(30.0, 120.0)};
  description.motion = BodyMotion::Kinematic;
  description.transform.position = position;
  description.group = CollisionGroup::Player;
  description.metadata = {900, BodyType::Player, 0};
  return description;
}

bool hasEvent(const std::vector<run3::gameplay::GameplayPhysicsEvent> &events,
              GameplayPhysicsEventType type) {
  return std::any_of(events.begin(), events.end(),
                     [type](const auto &event) { return event.type == type; });
}

class BlockingQuery final : public run3::physics::IPhysicsQuery {
public:
  std::vector<run3::physics::RaycastHit>
  raycastAll(const run3::physics::RaycastQuery &query) const override {
    ++calls;
    if (query.from.x == query.to.x && query.from.y == query.to.y &&
        query.from.z == query.to.z) {
      submittedZeroLengthRay = true;
    }
    // The direct route at z=0 is blocked. Routes through the z=100 waypoint
    // are clear, demonstrating that AIR3 consumes only the injected seam.
    if (query.from.z == 0.0 && query.to.z == 0.0 &&
        query.from.x != query.to.x) {
      return {{1, {1, BodyType::World, 0}, {}, {}, 0.5, false}};
    }
    return {};
  }
  mutable int calls{};
  mutable bool submittedZeroLengthRay{};
};

std::size_t countTags(const std::filesystem::path &file,
                      const std::string &tag) {
  std::ifstream stream(file);
  if (!stream) {
    return 0;
  }
  std::ostringstream contents;
  contents << stream.rdbuf();
  const std::string text = contents.str();
  const std::regex expression("<\\s*" + tag + "\\b",
                              std::regex::icase);
  return static_cast<std::size_t>(
      std::distance(std::sregex_iterator(text.begin(), text.end(), expression),
                    std::sregex_iterator{}));
}

} // namespace

TEST_CASE("AIR3 path raycasts through the injected Run3 query interface") {
  BlockingQuery query;
  run3::air3::AirPathFind pathfinder(query);
  pathfinder.setNodes({{10, {50.0, 0.0, 100.0}}});
  const auto path =
      pathfinder.search({1, {0.0, 0.0, 0.0}}, {2, {100.0, 0.0, 0.0}});
  REQUIRE(path.size() == 3);
  CHECK(path[1].id == 10);
  CHECK(query.calls > 1);
}

TEST_CASE("AIR3 waits for player obstacles without blocking pursuit destinations") {
  auto world = run3::physics::createBulletPhysicsWorld();
  const auto player = world.createBody(playerBody({100, 0, 0}));
  run3::physics::WorldPhysicsQuery query(world);
  run3::air3::AirPathFind pathfinder(query);
  const run3::air3::PathNode start{1, {0, 0, 0}}, goal{2, {200, 0, 0}};
  CHECK(pathfinder.search(start, goal, true).empty());
  CHECK(pathfinder.search(start, {2, {100, 0, 0}}, false).size() == 2);
  world.setTransform(player, {{100, 0, 200}, {}});
  CHECK(pathfinder.search(start, goal, true).size() == 2);
}

TEST_CASE("AIR3 clearance matches small NPC bodies in narrow passages") {
  auto world = run3::physics::createBulletPhysicsWorld();
  BodyDesc wall{Shape::box({50, 100, 10})};
  wall.group = CollisionGroup::World;
  wall.transform.position = {100, 0, 30};
  const auto left = world.createBody(wall);
  wall.transform.position.z = -30;
  const auto right = world.createBody(wall);
  run3::physics::WorldPhysicsQuery query(world);
  run3::air3::AirPathFind pathfinder(query);
  const run3::air3::PathNode start{1, {0, 0, 0}}, goal{2, {200, 0, 0}};
  CHECK(pathfinder.search(start, goal, false, 30).empty());
  CHECK(pathfinder.search(start, goal, false, 15).size() == 2);
  CHECK(pathfinder.lineBlocked(start.position, goal.position, false, 30));
  CHECK_FALSE(pathfinder.lineBlocked(start.position, goal.position, false, 15));
}

TEST_CASE("AIR3 never submits zero-length rays for duplicate authored nodes") {
  BlockingQuery query;
  run3::air3::AirPathFind pathfinder(query);
  pathfinder.setNodes({{10, {0.0, 0.0, 0.0}},
                       {11, {0.0, 0.0, 0.0}}});

  const auto samePoint =
      pathfinder.search({1, {0.0, 0.0, 0.0}}, {2, {0.0, 0.0, 0.0}});
  REQUIRE(samePoint.size() == 2);
  CHECK(query.calls == 0);

  const auto duplicateGraph =
      pathfinder.search({1, {0.0, 0.0, 0.0}}, {2, {100.0, 0.0, 0.0}});
  CHECK(duplicateGraph.empty());
  CHECK(query.calls > 0);
  CHECK_FALSE(query.submittedZeroLengthRay);
}

TEST_CASE("pickup button and trigger callbacks become queued typed events") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  DynamicPhysicsScene scene(world);
  auto player = world.createBody(playerBody());

  DynamicEntityDesc pickup{"health", BodyType::Pickup,
                           Shape::box({20.0, 20.0, 20.0})};
  pickup.motion = BodyMotion::Static;
  pickup.massKg = 0.0;
  pickup.group = CollisionGroup::Pickup;
  pickup.trigger = true;
  const auto pickupId = scene.createEntity(std::move(pickup));

  DynamicEntityDesc button{"switch", BodyType::Button,
                           Shape::box({20.0, 20.0, 20.0})};
  button.motion = BodyMotion::Static;
  button.massKg = 0.0;
  button.group = CollisionGroup::Button;
  button.trigger = true;
  static_cast<void>(scene.createEntity(std::move(button)));

  DynamicEntityDesc trigger{"zone", BodyType::Trigger,
                            Shape::box({40.0, 40.0, 40.0})};
  trigger.motion = BodyMotion::Static;
  trigger.massKg = 0.0;
  trigger.group = CollisionGroup::Trigger;
  trigger.trigger = true;
  static_cast<void>(scene.createEntity(std::move(trigger)));

  static_cast<void>(world.advance(step));
  const auto events = scene.processContactEvents();
  CHECK(hasEvent(events, GameplayPhysicsEventType::PickupCollected));
  CHECK(hasEvent(events, GameplayPhysicsEventType::ButtonPressed));
  CHECK(hasEvent(events, GameplayPhysicsEventType::TriggerEntered));
  CHECK_FALSE(scene.enabled(pickupId));

  world.setTransform(player, Transform{{500.0, 0.0, 0.0}, {}});
  static_cast<void>(world.advance(step));
  CHECK(hasEvent(scene.processContactEvents(),
                 GameplayPhysicsEventType::TriggerExited));
}

TEST_CASE("projectile contacts damage breakables and NPC bodies by typed id") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  DynamicPhysicsScene scene(world);

  DynamicEntityDesc crate{"crate", BodyType::Breakable,
                          Shape::box({30.0, 30.0, 30.0})};
  crate.health = 20.0;
  const auto crateId = scene.createEntity(std::move(crate));
  DynamicEntityDesc projectile{"round", BodyType::Projectile,
                               Shape::box({5.0, 5.0, 5.0})};
  projectile.group = CollisionGroup::Projectile;
  const auto projectileId = scene.createEntity(std::move(projectile));

  static_cast<void>(world.advance(step));
  const auto events = scene.processContactEvents(25.0);
  CHECK(hasEvent(events, GameplayPhysicsEventType::ProjectileImpact));
  CHECK(hasEvent(events, GameplayPhysicsEventType::Damage));
  CHECK(hasEvent(events, GameplayPhysicsEventType::Broken));
  CHECK(scene.health(crateId) <= 0.0);
  CHECK_FALSE(scene.enabled(crateId));
  CHECK_FALSE(scene.enabled(projectileId));
}

TEST_CASE("doors and trains use deterministic kinematic transforms") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  DynamicPhysicsScene scene(world);
  DynamicEntityDesc door{"door", BodyType::Door,
                         Shape::box({50.0, 100.0, 10.0})};
  const auto doorId =
      scene.createDoor(std::move(door), Transform{{100.0, 0.0, 0.0}, {}}, 50.0);
  scene.setDoorOpen(doorId, true);
  scene.update(1.0);
  CHECK_THAT(scene.transform(doorId).position.x, WithinAbs(50.0, 1e-9));
  scene.update(1.0);
  CHECK_THAT(scene.transform(doorId).position.x, WithinAbs(100.0, 1e-9));

  DynamicEntityDesc train{"train", BodyType::Train,
                          Shape::box({200.0, 30.0, 80.0})};
  const auto trainId = scene.createTrain(std::move(train));
  scene.setTrainTransform(trainId, Transform{{400.0, 20.0, -10.0}, {}});
  CHECK(scene.transform(trainId).position == Vec3{400.0, 20.0, -10.0});
}

TEST_CASE("NPC contact is preserved without pointer or string casts") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  DynamicPhysicsScene scene(world);
  auto player = world.createBody(playerBody());
  DynamicEntityDesc npc{"guard", BodyType::Npc,
                       Shape::capsule(30.0, 120.0)};
  npc.group = CollisionGroup::Npc;
  const auto npcId = scene.createEntity(std::move(npc));
  static_cast<void>(world.advance(step));
  const auto events = scene.processContactEvents();
  REQUIRE(hasEvent(events, GameplayPhysicsEventType::NpcContact));
  const auto found = std::find_if(events.begin(), events.end(), [](const auto &e) {
    return e.type == GameplayPhysicsEventType::NpcContact;
  });
  CHECK(found->entity == npcId);
  CHECK(found->other == 900);
  CHECK(player.valid());
}

TEST_CASE("Player pressure cannot push NPCs but scripted movement remains available",
          "[npc][physics]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  BodyDesc floor{Shape::box({2000, 10, 2000})};
  floor.transform.position = {0, -10, 0};
  floor.group = CollisionGroup::World;
  const auto floorBody = world.createBody(floor);
  DynamicPhysicsScene scene(world);
  DynamicEntityDesc npc{"guard", BodyType::Npc, Shape::box({20, 100, 20})};
  npc.massKg = 80;
  npc.transform.position = {0, 150, 0};
  npc.group = CollisionGroup::Npc;
  const auto npcId = scene.createEntity(npc);
  for (int tick = 0; tick < 120; ++tick)
    static_cast<void>(world.advance(step));
  // Axis locking must retain gravity and floor settling.
  CHECK_THAT(scene.transform(npcId).position.y, WithinAbs(100, 0.5));

  Vec3 start{-120, 100, 0};
  run3::gameplay::PlayerCommand command;
  command.strafe = 1;
  SECTION("Push from negative X") {}
  SECTION("Push from positive X") { start.x = 120; command.strafe = -1; }
  SECTION("Push from negative Z") {
    start = {0, 100, -120}; command.strafe = 0; command.forward = -1;
  }
  SECTION("Push from positive Z") {
    start = {0, 100, 120}; command.strafe = 0; command.forward = 1;
  }
  run3::gameplay::PlayerController player(world);
  player.spawn(start);
  player.setCommand(command);
  for (int tick = 0; tick < 180; ++tick)
    static_cast<void>(player.simulateFixedStep());
  CHECK_THAT(scene.transform(npcId).position.x, WithinAbs(0, 0.001));
  CHECK_THAT(scene.transform(npcId).position.z, WithinAbs(0, 0.001));
  CHECK_THAT(scene.transform(npcId).position.y, WithinAbs(100, 0.5));
  CHECK(hasEvent(scene.processContactEvents(), GameplayPhysicsEventType::NpcContact));
  // The player must be blocked, rather than simply passing through the NPC.
  CHECK(player.state().position.x * start.x +
        player.state().position.z * start.z > 30 * 120);

  // Navigation, teleport and rotate events use setEntityTransform. They must
  // keep working while physics contact impulses are constrained.
  const run3::physics::Quaternion facing{0.7071067811865476, 0,
                                         0.7071067811865476, 0};
  for (int tick = 0; tick < 60; ++tick) {
    const Transform scripted{{200.0 + tick * 2, 100, 50.0 + tick}, facing};
    scene.setEntityTransform(npcId, scripted);
    static_cast<void>(world.advance(step));
    CHECK_THAT(scene.transform(npcId).position.x,
               WithinAbs(scripted.position.x, 0.001));
    CHECK_THAT(scene.transform(npcId).position.z,
               WithinAbs(scripted.position.z, 0.001));
    CHECK_THAT(scene.transform(npcId).rotation.y, WithinAbs(facing.y, 0.001));
  }
  // No latent contact velocity may make a stopped NPC slide afterwards.
  const auto stopped = scene.transform(npcId).position;
  for (int tick = 0; tick < 120; ++tick)
    static_cast<void>(world.advance(step));
  CHECK_THAT(scene.transform(npcId).position.x, WithinAbs(stopped.x, 0.001));
  CHECK_THAT(scene.transform(npcId).position.z, WithinAbs(stopped.z, 0.001));
}

TEST_CASE("NPC collision masks allow one NPC to land on another", "[npc][physics][collision]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  DynamicPhysicsScene scene(world);
  DynamicEntityDesc lower{"lower", BodyType::Npc, Shape::box({20, 100, 20})};
  lower.motion = BodyMotion::Static;
  lower.massKg = 0;
  lower.transform.position = {0, 100, 0};
  lower.group = CollisionGroup::Npc;
  lower.mask = run3::gameplay::npcCollisionMask();
  static_cast<void>(scene.createEntity(lower));
  DynamicEntityDesc upper{"upper", BodyType::Npc, Shape::box({20, 100, 20})};
  upper.massKg = 80;
  upper.transform.position = {0, 500, 0};
  upper.group = CollisionGroup::Npc;
  upper.mask = run3::gameplay::npcCollisionMask();
  const auto upperId = scene.createEntity(upper);
  for (int tick = 0; tick < 180; ++tick) static_cast<void>(world.advance(step));
  CHECK_THAT(scene.transform(upperId).position.y, WithinAbs(300, 0.5));
}

TEST_CASE("Station passengers land on train collision after a long parented ride",
          "[npc][train][physics]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  DynamicPhysicsScene scene(world);
  // A small CPU model of the stations03 train, with its authored world
  // position, scale, yaw and passenger offsets. No World floor underneath:
  // support must come from the train's invisible collision geometry.
  constexpr double scale = 2.6053;
  constexpr double floorY = -13478.4 + 20.0 * scale;
  Transform trainPose{{1300, floorY, 15556.9}, {0, 0, -1, 0}};
  Shape floor = Shape::box({300, 5, 1000});
  double floorTop = floorY + 5;
  SECTION("Train root collision box") {}
  SECTION("Invisible child triangle-mesh floor") {
    floor = Shape::triangleMesh({{-300, 0, -1000}, {-300, 0, 1000},
                                {300, 0, 1000}, {300, 0, -1000}},
                               {0, 1, 2, 0, 2, 3});
    floorTop = floorY;
  }
  DynamicEntityDesc train{"er9m_1_1/floor", BodyType::Train, std::move(floor)};
  train.transform = trainPose;
  train.mask = run3::physics::collisionMask(CollisionGroup::Player) |
               run3::physics::collisionMask(CollisionGroup::Dynamic) |
               run3::physics::collisionMask(CollisionGroup::Npc);
  const auto trainId = scene.createTrain(std::move(train));
  std::vector<run3::gameplay::PhysicsEntityId> passengers;
  const std::vector<Vec3> localOffsets{{40.9741, 70.8624, 227.436},
                                      {-60.9741, 70.8624, 227.436}};
  const std::vector<double> halfHeights{60, 35};
  const auto passengerPose = [&](std::size_t index) {
    const auto local = localOffsets[index];
    return Transform{{1300 - local.x * scale,
                      -13478.4 + local.y * scale,
                      trainPose.position.z - local.z * scale}, {}};
  };
  for (std::size_t i = 0; i < localOffsets.size(); ++i) {
    DynamicEntityDesc npc{i == 0 ? "inspector" : "ovcharka_npc",
                          BodyType::Npc, Shape::box({20, halfHeights[i], 20})};
    npc.transform = passengerPose(i);
    npc.massKg = 80;
    npc.group = CollisionGroup::Npc;
    npc.mask = run3::gameplay::npcCollisionMask();
    passengers.push_back(scene.createEntity(std::move(npc)));
    scene.setEntityGravityEnabled(passengers.back(), false); // event 17
  }
  // Longer than the ~155-second authored ride at speed 800. A parented NPC
  // is repositioned every tick while gravity is disabled, just as events 17/21.
  for (int tick = 0; tick < 9600; ++tick) {
    trainPose.position.z = std::max(-108040.0, trainPose.position.z - 800 * step);
    scene.setTrainTransform(trainId, trainPose);
    for (std::size_t i = 0; i < passengers.size(); ++i)
      scene.setEntityTransform(passengers[i], passengerPose(i));
    static_cast<void>(world.advance(step));
  }
  for (std::size_t i = 0; i < passengers.size(); ++i) {
    CHECK_THAT(scene.transform(passengers[i]).position.y,
               WithinAbs(passengerPose(i).position.y, 0.001));
    scene.setEntityGravityEnabled(passengers[i], true); // event 25
  }
  for (int tick = 0; tick < 360; ++tick)
    static_cast<void>(world.advance(step));
  for (std::size_t i = 0; i < passengers.size(); ++i) {
    INFO((i == 0 ? "inspector" : "ovcharka_npc"));
    CHECK_THAT(scene.transform(passengers[i]).position.y,
               WithinAbs(floorTop + halfHeights[i], 0.5));
    // Navigation must still work after release; preserve physics-owned Y.
    for (int tick = 0; tick < 60; ++tick) {
      auto pose = scene.transform(passengers[i]);
      pose.position.z += 50 * step;
      scene.setEntityTransform(passengers[i], pose);
      static_cast<void>(world.advance(step));
    }
    CHECK_THAT(scene.transform(passengers[i]).position.y,
               WithinAbs(floorTop + halfHeights[i], 0.5));
    CHECK_THAT(scene.transform(passengers[i]).position.z,
               WithinAbs(passengerPose(i).position.z + 50, 0.5));
  }
}

TEST_CASE("AIR3 routes station passengers through nodes around invisible train walls",
          "[npc][train][air3][physics]") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  DynamicPhysicsScene scene(world);
  DynamicEntityDesc wall{"er9m_1_1/invisible-wall", BodyType::Train,
                         Shape::box({5, 200, 675})};
  wall.transform.position = {1400, -13177.6, -107875};
  wall.mask = run3::physics::collisionMask(CollisionGroup::Npc);
  const auto wallId = scene.createTrain(std::move(wall));
  run3::physics::WorldPhysicsQuery query(world);
  run3::air3::AirPathFind navigation(query);
  navigation.setNodes({{1, {1451.12, -13177.6, -108612}},
                       {2, {1374.03, -13177.6, -108612}},
                       {3, {1305.69, -13177.6, -108612}},
                       {4, {1305.25, -13177.6, -107440}},
                       {5, {1305.96, -13177.6, -107545}},
                       {6, {1305.96, -13177.6, -107140}},
                       {7, {1498.19, -13177.6, -107140}},
                       {8, {1305.96, -13177.6, -107672}}});
  const run3::air3::PathNode start{100, {1451.12, -13177.6, -108400}};
  const run3::air3::PathNode goal{101, {1305.96, -13177.6, -107672}};
  const auto path = navigation.search(start, goal);
  REQUIRE(path.size() >= 4);
  CHECK(path.front().id == start.id);
  CHECK(path.back().id == goal.id);
  for (std::size_t i = 1; i < path.size(); ++i) {
    run3::physics::RaycastQuery segment{path[i - 1].position, path[i].position};
    segment.group = CollisionGroup::Npc;
    segment.mask = run3::physics::collisionMask(CollisionGroup::Train);
    CHECK_FALSE(world.raycastClosest(segment));
  }
  scene.destroyEntity(wallId);
  CHECK(navigation.search(start, goal).size() == 2);
}

TEST_CASE("AIR3 side probes reject train walls missed by the centre ray",
          "[npc][train][air3][physics]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  DynamicPhysicsScene scene(world);
  DynamicEntityDesc wall{"narrow-train-passage", BodyType::Train,
                         Shape::box({5, 100, 10})};
  wall.transform.position = {26, 100, -50};
  wall.mask = run3::physics::collisionMask(CollisionGroup::Npc);
  const auto wallId = scene.createTrain(std::move(wall));
  run3::physics::WorldPhysicsQuery query(world);
  run3::air3::AirPathFind navigation(query);
  const run3::air3::PathNode start{1, {0, 100, 0}}, end{2, {0, 100, -100}};
  CHECK(navigation.search(start, end).empty());
  scene.destroyEntity(wallId);
  CHECK(navigation.search(start, end).size() == 2);
}

TEST_CASE("ragdoll constraints and map unload have explicit RAII lifetimes") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  {
    DynamicPhysicsScene scene(world);
    const auto ragdoll = scene.createRagdoll({"npc-ragdoll", {}, 70.0, 0.5});
    CHECK(scene.bodyCount() == 3);
    CHECK(scene.constraintCount() == 2);
    CHECK(world.bodyCount() == 3);
    CHECK(world.constraintCount() == 2);
    CHECK(scene.transform(ragdoll, 1).position.y == 58.0);
    scene.update(0.5);
    CHECK(scene.entityCount() == 0);
    CHECK(world.bodyCount() == 0);
    CHECK(world.constraintCount() == 0);

    static_cast<void>(scene.createRagdoll({"reload", {}, 60.0, 10.0}));
    scene.unload();
    CHECK(world.bodyCount() == 0);
    CHECK(world.constraintCount() == 0);
  }
  CHECK(world.bodyCount() == 0);
}

TEST_CASE("hinge limits are owned by the world and release with either body") {
  PhysicsConfig config;
  config.gravity = {};
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld(config);
  BodyDesc first{Shape::box({10.0, 10.0, 10.0})};
  first.motion = BodyMotion::Dynamic;
  first.massKg = 1.0;
  auto firstBody = world.createBody(first);
  auto secondBody = world.createBody(first);
  auto hinge = world.createHingeConstraint(
      firstBody, secondBody, {}, {}, {0.0, 2.0, 0.0}, {0.0, 1.0, 0.0},
      -0.5, 0.5);
  CHECK(hinge.valid());
  CHECK(world.constraintCount() == 1);
  secondBody.reset();
  CHECK_FALSE(hinge.valid());
  CHECK(world.constraintCount() == 0);
}

TEST_CASE("The Long Way representative maps contain the migrated slices") {
#ifdef RUN3_TEST_SOURCE_DIR
  const std::filesystem::path maps =
      std::filesystem::path(RUN3_TEST_SOURCE_DIR) / "Games" / "The Long Way" /
      "TheLongWay" / "run3" / "maps" / "high";
  const auto caoMain = maps / "tlwcao" / "tlwcao.xml";
  const auto caoSequence = maps / "tlwcao" / "tlwcaos.xml";
  const auto homeMain = maps / "tlwhome02" / "tlwhome2m2.xml";
  const auto homeSequence = maps / "tlwhome02" / "tlwhome2s.xml";
  if (!std::filesystem::is_regular_file(caoMain) ||
      !std::filesystem::is_regular_file(homeMain)) {
    SKIP("The Long Way local content is not attached");
  }
  CHECK(countTags(caoMain, "phys") >= 10);
  CHECK(countTags(homeMain, "phys") >= 10);
  CHECK(countTags(homeMain, "breakable") >= 8);
  CHECK(countTags(caoSequence, "door") >= 20);
  CHECK(countTags(caoSequence, "button") >= 15);
  CHECK(countTags(caoSequence, "trigger") >= 25);
  CHECK(countTags(caoSequence, "train") >= 1);
  CHECK(countTags(caoSequence, "npc") >= 15);
  CHECK(countTags(homeSequence, "door") >= 40);
  CHECK(countTags(homeSequence, "trigger") >= 35);
  CHECK(countTags(homeSequence, "train") >= 10);
  CHECK(countTags(homeSequence, "npc") >= 20);
#else
  SKIP("source path was not supplied by the build");
#endif
}
