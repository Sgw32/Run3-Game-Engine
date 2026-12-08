TEST_CASE("Hostile attacks require line of sight, a living target, and enabled AI", "[npc][attack]") {
  RuntimeFixture fixture;
  fixture.services.player = {0, 0, 70};
  fixture.query.blockEverything = true;
  for (int tick = 0; tick < 120; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 0);
  fixture.query.blockEverything = false;
  for (int tick = 0; tick < 60; ++tick) fixture.npcs->fixedUpdate();
  CHECK(fixture.services.count<gameplay::DamageRuntimePlayer>() == 1);
  CHECK(fixture.npcs->state("raider")->animation == "Attack");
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
