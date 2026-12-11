TEST_CASE("Hostile attacks require line of sight, a living target, and enabled AI", "[npc][attack]") {
  RuntimeFixture fixture;
  fixture.services.player = {0, 0, 70};
  fixture.query.blockEverything = true;
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 0);
  fixture.query.blockEverything = false;
  for (int tick = 0; tick < 60; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 1);
  CHECK(std::any_of(fixture.services.commands.begin(), fixture.services.commands.end(), [](const auto &command) {
    const auto *animation = std::get_if<gameplay::PlayRuntimeAnimation>(&command);
    return animation && animation->animation == "Attack" && !animation->loop;
  }));
  fixture.services.attackable = false;
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 1);
  fixture.services.attackable = true;
  fixture.npcs->dispatch({"raider", 11, "false", {}, false});
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 1);
  fixture.npcs->dispatch({"raider", 11, "true", {}, false});
  for (int tick = 0; tick < 60; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 2);
  fixture.npcs->dispatch({"raider", 4, "", {}, false});
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 2);
}

TEST_CASE("Attack cadence uses elapsed seconds at different NPC update intervals", "[npc][attack]") {
  for (const double interval : {0.0, 0.1, 0.5}) {
    CAPTURE(interval);
    RuntimeFixture fixture;
    fixture.services.player = {0, 0, 20};
    fixture.npcs->setUpdateInterval(interval);
    for (int tick = 0; tick < 180; ++tick) fixture.npcs->fixedUpdate();
    CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 3);
  }
}

TEST_CASE("Hostile NPC pursues moving targets and cannot hit across floors", "[npc][attack]") {
  RuntimeFixture fixture;
  fixture.services.player = {0, 0, -400};
  for (int tick = 0; tick < 30; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.npcs->state("raider")->goal == fixture.services.player);
  fixture.services.player = {0, 0, -600};
  for (int tick = 0; tick < 30; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.npcs->state("raider")->goal == fixture.services.player);
  fixture.services.player = {0, 500, 20};
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 0);
}
TEST_CASE("Hostile swings have a windup, recovery and a fatigue pause", "[npc][attack][rework]") {
  RuntimeFixture fixture;
  fixture.services.player = {0, 0, 70};
  for (int tick = 0; tick < 10; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 0);
  CHECK(fixture.npcs->state("raider")->animation == "Idle1");
  for (int tick = 10; tick < 180; ++tick) fixture.npcs->fixedUpdate();
  REQUIRE(fixture.services.count<gameplay::DamageRuntimePlayer>() == 3);
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 3);
  const auto saved = fixture.npcs->serializeState();
  RuntimeFixture restored;
  restored.services.player = fixture.services.player;
  restored.npcs->restoreSerializedState(saved);
  for (int tick = 0; tick < 90; ++tick) restored.npcs->fixedUpdate();
  CHECK(restored.services.count<gameplay::DamageRuntimePlayer>() >= 1);
}

TEST_CASE("NPC navigation leaves personal space around another NPC", "[npc][spacing][rework]") {
  RuntimeFixture fixture;
  fixture.npcs->dispatch({"raider", 11, "false", {}, false});
  fixture.npcs->dispatch({"guide", 16, "-200 0 20", {}, false});
  fixture.npcs->dispatch({"guide", 10, "200 0 20", {}, false});
  for (int tick = 0; tick < 1200; ++tick) fixture.npcs->fixedUpdate();
  const auto guide = fixture.npcs->state("guide");
  CHECK(guide->transform.position.x < -60);
  CHECK(guide->animation == "Idle1");
  CHECK(guide->state == gameplay::NpcState::Blocked);
}
