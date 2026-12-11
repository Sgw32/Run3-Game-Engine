TEST_CASE("Player health clamps damage, god mode prevents all damage, and spawn revives", "[health]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  CHECK(player.state().health == 100);
  CHECK(player.damage(25) == 25);
  player.setGodMode(true);
  CHECK(player.damage(1000) == 0);
  CHECK(player.state().health == 75);
  player.setGodMode(false);
  CHECK(player.damage(1000) == 75);
  CHECK_FALSE(player.alive());
  CHECK(player.damage(10) == 0);
  player.setCommand({0, 1, 0, true, true, false});
  for (int tick = 0; tick < 60; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().position.z == Catch::Approx(0).margin(0.01));
  player.setHealth(50);
  CHECK(player.alive());
  CHECK_THROWS(player.setHealth(-1));
  CHECK_THROWS(player.setHealth(101));
  CHECK_THROWS(player.damage(std::numeric_limits<double>::quiet_NaN()));
  CHECK_THROWS(player.damage(-1));
  player.spawn({0, 100, 0});
  CHECK(player.state().health == 100);
}

TEST_CASE("Real Bullet landings apply progressive damage once and god mode protects falls", "[health][fall]") {
  const auto drop = [](double height, bool god) {
    PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
    const auto floor = addFloor(world);
    PlayerController player(world);
    player.spawn({0, 100 + height, 0});
    player.setGodMode(god);
    for (int tick = 0; tick < 240; ++tick) static_cast<void>(player.simulateFixedStep());
    const double landed = player.state().health;
    for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
    CHECK(player.state().health >= landed); // no repeated damage; regeneration may have begun
    return landed;
  };
  CHECK(drop(200, false) == 100);
  const double medium = drop(500, false);
  CHECK(medium > 40);
  CHECK(medium < 90);
  CHECK(drop(1500, false) == 0);
  CHECK(drop(1500, true) == 100);
}

TEST_CASE("Jumping and teleporting out of a fall do not create false landing damage", "[health][fall]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  PlayerController player(world);
  player.spawn({0, 100, 0});
  player.setCommand({0, 0, 0, false, true, false});
  static_cast<void>(player.simulateFixedStep());
  player.setCommand({});
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == 100);
  player.teleport({0, 2000, 0});
  for (int tick = 0; tick < 60; ++tick) static_cast<void>(player.simulateFixedStep());
  REQUIRE(player.state().velocity.y < -750);
  player.teleport({0, 110, 0});
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == 100);
  player.teleport({0, 2000, 0});
  player.setParented(true);
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == 100);
  player.setParented(false);
  player.setOnLadder(true);
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == 100);
  player.setOnLadder(false);
  player.setNoclip(true);
  player.teleport({0, 110, 0});
  player.setNoclip(false);
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == 100);
}
TEST_CASE("Health recovers after a damage-free delay and slows injured movement", "[health][recovery]") {
  PhysicsWorld world = run3::physics::createBulletPhysicsWorld();
  const auto floor = addFloor(world);
  run3::gameplay::PlayerConfig config;
  CHECK_FALSE(config.deathText);
  PlayerController player(world, config);
  player.spawn({0, 100, 0});
  player.damage(50);
  for (int tick = 0; tick < 300; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == Catch::Approx(50));
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == Catch::Approx(54));
  player.damage(4);
  for (int tick = 0; tick < 120; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK(player.state().health == Catch::Approx(50));
  const auto distance = [](double health) {
    auto movementWorld = run3::physics::createBulletPhysicsWorld();
    const auto movementFloor = addFloor(movementWorld);
    PlayerController walker(movementWorld);
    walker.spawn({0, 100, 0});
    walker.setHealth(health);
    walker.setCommand({0, 1, 0, false, false, false});
    for (int tick = 0; tick < 60; ++tick) static_cast<void>(walker.simulateFixedStep());
    return std::abs(walker.state().position.z);
  };
  CHECK(distance(20) < distance(100) * 0.75);
  player.damage(100);
  for (int tick = 0; tick < 600; ++tick) static_cast<void>(player.simulateFixedStep());
  CHECK_FALSE(player.alive());
}
