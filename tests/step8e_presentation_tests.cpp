#include <run3/app/AppPaths.hpp>
#include <run3/content/MapDefinition.hpp>
#include <run3/gameplay/EntityRegistry.hpp>
#include <run3/gameplay/GameCommands.hpp>
#include <run3/gameplay/SequenceRuntime.hpp>
#include <run3/gameplay/Credits.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
using namespace run3;

namespace {
struct Services final : gameplay::IGameServices {
  physics::Vec3 player{};
  physics::Transform platform{{10, 0, 0}, {}};
  std::string failingScript;
  double fovDegrees{75.0};
  std::vector<gameplay::GameCommand> commands;
  void submit(const gameplay::GameCommand &command) override {
    commands.push_back(command);
    if (const auto *fov = std::get_if<gameplay::SetRuntimeFov>(&command))
      fovDegrees = fov->degrees.value_or(75.0);
    const auto *script = std::get_if<gameplay::RunRuntimeScript>(&command);
    if (script != nullptr && script->path == failingScript)
      throw std::runtime_error("fixture script failure");
  }
  physics::Vec3 playerPosition() const override { return player; }
  double runtimeFovDegrees() const override { return fovDegrees; }
  physics::Vec3 playerHalfExtents() const override { return {}; }
  bool playerStandingOn(gameplay::EntityHandle) const override { return false; }
  std::optional<bool> lightVisible(std::string_view) const override {
    return std::nullopt;
  }
  std::optional<physics::Transform>
  runtimeTransform(std::string_view name) const override {
    return name == "platform" ? std::optional<physics::Transform>{platform}
                              : std::nullopt;
  }
  template <class T> std::size_t count() const {
    return static_cast<std::size_t>(std::count_if(
        commands.begin(), commands.end(), [](const auto &command) {
          return std::holds_alternative<T>(command);
        }));
  }
};

struct ReadyFixture {
  AppPaths paths;
  content::MapDefinition definition;
  gameplay::EntityRegistry registry;
  Services services;
  std::unique_ptr<gameplay::SequenceRuntime> runtime;
  ReadyFixture()
      : paths(AppPaths::resolve(
            fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e.exe",
            fs::path(RUN3_TEST_SOURCE_DIR) / "tests/fixtures/step8e/content",
            fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e-user")),
        definition(content::loadMapDefinition(paths, "fixture", "low")) {
    static_cast<void>(gameplay::populateEntityRegistry(definition, registry,
                                                        true));
    runtime = std::make_unique<gameplay::SequenceRuntime>(definition, registry,
                                                          services);
  }
};
}

TEST_CASE("Step 8E cutscene is deterministic, skippable and restores control",
          "[step8e][cutscene]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE(fixture.runtime->startCutscene("intro"));
  CHECK(fixture.runtime->presentation().playerFrozen);
  CHECK_FALSE(fixture.runtime->presentation().hudVisible);
  for (int tick = 0; tick < 30; ++tick) fixture.runtime->fixedUpdate();
  REQUIRE(fixture.runtime->presentation().camera.has_value());
  CHECK(fixture.runtime->presentation().camera->position.x == 5.0);
  CHECK(fixture.runtime->handleInput(
      {InputEventType::KeyPressed, Key::Space}));
  CHECK(fixture.runtime->cutsceneTimeScale() == 20.0);
  CHECK(fixture.runtime->handleInput(
      {InputEventType::KeyReleased, Key::Space}));
  CHECK(fixture.runtime->cutsceneTimeScale() == 1.0);
  CHECK_FALSE(fixture.runtime->handleInput(
      {InputEventType::KeyPressed, Key::Escape}));
  CHECK(fixture.runtime->handleInput(
      {InputEventType::KeyPressed, Key::Space}));
  for (int frame = 0; frame < 5; ++frame) {
    const int steps = static_cast<int>(fixture.runtime->cutsceneTimeScale());
    for (int tick = 0; tick < steps; ++tick) fixture.runtime->fixedUpdate();
  }
  CHECK(fixture.runtime->presentation().activeCutscene.empty());
  CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
  CHECK(fixture.runtime->presentation().hudVisible);
  CHECK(std::count_if(fixture.services.commands.begin(),
                      fixture.services.commands.end(), [](const auto &command) {
    const auto *script = std::get_if<gameplay::RunRuntimeScript>(&command);
    return script && script->path == "run3/lua/cutscene-hook.lua";
  }) == 1);
}

TEST_CASE("DotScene HUD visibility defaults on and honors environment show",
          "[step8e][hud]") {
  ReadyFixture fixture;
  bool expected = true;
  SECTION("No hud tag") {}
  SECTION("Missing show attribute") {
    fixture.definition.scene.children.push_back({"environment"});
    fixture.definition.scene.children.back().children.push_back({"hud"});
  }
  SECTION("Explicit show true") {
    fixture.definition.scene.children.push_back({"environment"});
    fixture.definition.scene.children.back().children.push_back(
        {"hud", {{"show", "true"}}});
  }
  SECTION("Explicit show false") {
    expected = false;
    fixture.definition.scene.children.push_back({"environment"});
    fixture.definition.scene.children.back().children.push_back(
        {"hud", {{"show", "false"}}});
  }
  fixture.runtime = std::make_unique<gameplay::SequenceRuntime>(
      fixture.definition, fixture.registry, fixture.services);
  fixture.runtime->start();
  CHECK(fixture.runtime->presentation().hudVisible == expected);
  REQUIRE_FALSE(fixture.services.commands.empty());
  const auto *hud = std::get_if<gameplay::SetRuntimeHudVisible>(
      &fixture.services.commands.front());
  REQUIRE(hud != nullptr);
  CHECK(hud->visible == expected);

  // tlwhome01 hides the HUD in Lua before starting its opening cutscene.
  // Those temporary commands must not replace the map's authored default.
  scripting::ScriptEngine scripts(
      {fixture.paths.contentRoot(), fixture.paths.userRoot(), 10000},
      [&fixture](const scripting::ScriptCall &call) {
        return fixture.runtime->dispatchScriptCall(call);
      });
  scripts.executeText("HUDHide(); HUDDisable();", "hud-startup.lua");
  CHECK_FALSE(fixture.runtime->presentation().hudVisible);
  REQUIRE(fixture.runtime->startCutscene("intro"));
  CHECK_FALSE(fixture.runtime->presentation().hudVisible);
  for (int tick = 0; tick < 180; ++tick) fixture.runtime->fixedUpdate();
  REQUIRE(fixture.runtime->presentation().activeCutscene.empty());
  CHECK(fixture.runtime->presentation().hudVisible == expected);

  const auto terminal = fixture.registry.findFirst("terminal");
  REQUIRE(terminal.has_value());
  REQUIRE(fixture.runtime->interact(*terminal));
  REQUIRE(fixture.runtime->handleInput(
      {InputEventType::KeyPressed, Key::Escape}));
  CHECK(fixture.runtime->presentation().hudVisible == expected);
}

TEST_CASE("Step 8E cutscene pose is independent of rendering frequency",
          "[step8e][cutscene][replay]") {
  const auto poseAtRate = [](int renderingHz) {
    ReadyFixture fixture;
    fixture.runtime->start();
    REQUIRE(fixture.runtime->startCutscene("intro"));
    int accumulatedTicks{};
    for (int frame = 0; frame < renderingHz / 2; ++frame) {
      accumulatedTicks += 60;
      while (accumulatedTicks >= renderingHz) {
        fixture.runtime->fixedUpdate();
        accumulatedTicks -= renderingHz;
      }
    }
    REQUIRE(fixture.runtime->presentation().camera.has_value());
    return *fixture.runtime->presentation().camera;
  };

  const physics::Transform at30 = poseAtRate(30);
  const physics::Transform at60 = poseAtRate(60);
  const physics::Transform at144 = poseAtRate(144);
  CHECK(at30.position.x == at60.position.x);
  CHECK(at60.position.x == at144.position.x);
  CHECK(at30.rotation.w == at60.rotation.w);
  CHECK(at60.rotation.w == at144.rotation.w);
}

TEST_CASE("Step 8E computer captures backend-neutral input and exits safely",
          "[step8e][computer]") {
  ReadyFixture fixture;
  fixture.services.player = {5, 0, 0};
  fixture.runtime->start();
  fixture.runtime->fixedUpdate();
  const auto terminal = fixture.registry.findFirst("terminal");
  REQUIRE(terminal.has_value());
  REQUIRE(fixture.runtime->interact(*terminal));
  CHECK(fixture.runtime->presentation().computerFocused);
  static_cast<void>(fixture.runtime->dispatchScriptCall(
      {"display", "dMaterialSet", {"TLW/Antique05"}}));
  const auto materialUpdate = std::find_if(
      fixture.services.commands.rbegin(), fixture.services.commands.rend(),
      [](const auto &command) {
        return std::holds_alternative<gameplay::UpdateComputerDisplay>(command);
      });
  REQUIRE(materialUpdate != fixture.services.commands.rend());
  CHECK(std::get<gameplay::UpdateComputerDisplay>(*materialUpdate).command ==
        "dMaterialSet");
  CHECK(std::get<gameplay::UpdateComputerDisplay>(*materialUpdate).arguments ==
        std::vector<std::string>{"TLW/Antique05"});
  static_cast<void>(fixture.runtime->dispatchScriptCall(
      {"display", "dClear", {}}));
  static_cast<void>(fixture.runtime->dispatchScriptCall(
      {"display", "dCompPrint", {"READY"}}));
  CHECK(fixture.services.count<gameplay::UpdateComputerDisplay>() == 3);
  const auto displayUpdate = std::find_if(
      fixture.services.commands.rbegin(), fixture.services.commands.rend(),
      [](const auto &command) {
        return std::holds_alternative<gameplay::UpdateComputerDisplay>(command);
      });
  REQUIRE(displayUpdate != fixture.services.commands.rend());
  CHECK(std::get<gameplay::UpdateComputerDisplay>(*displayUpdate).command ==
        "dCompPrint");
  CHECK(std::get<gameplay::UpdateComputerDisplay>(*displayUpdate).arguments ==
        std::vector<std::string>{"READY"});
  CHECK(fixture.runtime->handleInput(
      {InputEventType::TextEntered, Key::Unknown, MouseButton::None, "a"}));
  CHECK(fixture.services.count<gameplay::SendComputerInput>() == 1);
  CHECK(fixture.runtime->handleInput(
      {InputEventType::KeyPressed, Key::Escape}));
  CHECK_FALSE(fixture.runtime->presentation().computerFocused);
  CHECK(fixture.services.count<gameplay::RunRuntimeScript>() == 3);
}

TEST_CASE("Step 8E computer right drag zooms and restores the entry FOV",
          "[step8e][computer]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  fixture.services.fovDegrees = 92.0;
  const auto terminal = fixture.registry.findFirst("terminal");
  REQUIRE(terminal.has_value());
  REQUIRE(fixture.runtime->interact(*terminal));
  InputEvent move{InputEventType::MouseMoved};
  move.deltaY = -20;
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 92.0);
  REQUIRE(fixture.runtime->handleInput(
      {InputEventType::MousePressed, Key::Unknown, MouseButton::Left}));
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 92.0);
  const InputEvent press{InputEventType::MousePressed, Key::Unknown,
                         MouseButton::Right};
  REQUIRE(fixture.runtime->handleInput(press));
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 72.0);
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 52.0);
  move.deltaY = 10;
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 62.0);
  move.deltaY = -1000;
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 1.0);
  move.deltaY = 1000;
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 179.0);
  REQUIRE(fixture.runtime->handleInput(
      {InputEventType::MouseReleased, Key::Unknown, MouseButton::Right}));
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 179.0);
  REQUIRE(fixture.runtime->handleInput(press));
  static_cast<void>(fixture.runtime->handleInput({InputEventType::FocusLost}));
  REQUIRE(fixture.runtime->handleInput(move));
  CHECK(fixture.services.fovDegrees == 179.0);

  SECTION("Escape") {
    REQUIRE(fixture.runtime->handleInput(
        {InputEventType::KeyPressed, Key::Escape}));
  }
  SECTION("Lua shutdown") {
    static_cast<void>(fixture.runtime->dispatchScriptCall(
        {"display", "shutdown", {}}));
  }
  SECTION("Map unload") { fixture.runtime->unload(false); }
  CHECK(fixture.services.fovDegrees == 92.0);
  CHECK_FALSE(fixture.runtime->presentation().computerFocused);
  if (fixture.runtime->started()) {
    REQUIRE(fixture.runtime->interact(*terminal));
    REQUIRE(fixture.runtime->handleInput(move));
    CHECK(fixture.services.fovDegrees == 92.0);
  }
}

TEST_CASE("Step 8E Lua shutdown exits the active computer",
          "[step8e][computer][lua]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  const auto terminal = fixture.registry.findFirst("terminal");
  REQUIRE(terminal.has_value());
  REQUIRE(fixture.runtime->interact(*terminal));
  REQUIRE(fixture.runtime->presentation().computerFocused);
  REQUIRE(fixture.runtime->presentation().playerFrozen);
  REQUIRE_FALSE(fixture.runtime->presentation().hudVisible);

  const std::size_t presentationsBefore =
      fixture.services.count<gameplay::SetComputerPresentation>();
  scripting::ScriptEngine scripts(
      {fixture.paths.contentRoot(), fixture.paths.userRoot(), 10000},
      [&fixture](const scripting::ScriptCall &call) {
        return fixture.runtime->dispatchScriptCall(call);
      });
  REQUIRE_NOTHROW(scripts.executeText("shutdown()", "shutdown-test.lua"));

  CHECK_FALSE(fixture.runtime->presentation().computerFocused);
  CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
  CHECK(fixture.runtime->presentation().hudVisible);
  CHECK(fixture.services.count<gameplay::SetComputerPresentation>() ==
        presentationsBefore + 1);
  const auto presentation = std::find_if(
      fixture.services.commands.rbegin(), fixture.services.commands.rend(),
      [](const auto &command) {
        return std::holds_alternative<gameplay::SetComputerPresentation>(
            command);
      });
  REQUIRE(presentation != fixture.services.commands.rend());
  CHECK_FALSE(
      std::get<gameplay::SetComputerPresentation>(*presentation).focused);

  // Legacy scripts occasionally call shutdown during cleanup.  Once the
  // computer is gone, that is an intentional no-op rather than an error.
  REQUIRE_NOTHROW(scripts.executeText("shutdown()", "shutdown-cleanup.lua"));
}

TEST_CASE("Credits binding starts the authored bottom-to-top roll",
          "[step8e][credits]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  static_cast<void>(fixture.runtime->dispatchScriptCall({"world", "startCredits",
      {"run3/game/credits/credits.cfg"}}));
  CHECK(fixture.services.count<gameplay::StartRuntimeCredits>() == 1);
  const auto root = fs::path(RUN3_TEST_SOURCE_DIR) / "Games/The Long Way/TheLongWay";
  if (!fs::exists(root / "run3/game/credits/credits.cfg")) SKIP("TLW content absent");
  const auto paths = AppPaths::resolve(fs::path(RUN3_TEST_SOURCE_DIR) / "build/credits.exe",
      root, fs::path(RUN3_TEST_SOURCE_DIR) / "build/credits-user");
  const auto original = gameplay::loadCredits(paths, "run3/game/credits/credits.cfg");
  CHECK(original.overlayName == "Run3/Credits01");
  CHECK(original.caption.find("THE LONG WAY") != std::string::npos);
  CHECK(original.caption.rfind("\n\n\n\n", 0) == 0);
  CHECK(original.height > 1);
  for (const int rate : {30, 60, 144}) {
    auto roll = original;
    for (int frame = 0; frame < rate * 64; ++frame) roll.advance(1.0 / rate);
    CHECK(roll.top == Catch::Approx(-64 * 10 * 2.66 / 1024));
    CHECK_FALSE(roll.finished);
    roll.advance(roll.height / roll.speed);
    CHECK(roll.finished);
    const auto finalTop = roll.top;
    roll.advance(1);
    CHECK(roll.top == finalTop);
  }
  CHECK(original.top == 0);
  CHECK_THROWS(gameplay::loadCredits(paths, "missing-credits.cfg"));
}

TEST_CASE("Step 8E content-proven NPC scheduler control is typed",
          "[step8e][npc]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"world", "setNPCManagerStep", {"0.05"}}));
  CHECK(fixture.services.count<gameplay::SetNpcUpdateInterval>() == 1);
  const auto command = std::find_if(
      fixture.services.commands.begin(), fixture.services.commands.end(),
      [](const auto &value) {
        return std::holds_alternative<gameplay::SetNpcUpdateInterval>(value);
      });
  REQUIRE(command != fixture.services.commands.end());
  CHECK(std::get<gameplay::SetNpcUpdateInterval>(*command).seconds == 0.05);
}

TEST_CASE("Step 8E presentation state restores on failures and map unload",
          "[step8e][lifecycle]") {
  SECTION("cutscene hook failure") {
    ReadyFixture fixture;
    fixture.services.failingScript = "run3/lua/cutscene-hook.lua";
    fixture.runtime->start();
    REQUIRE(fixture.runtime->startCutscene("intro"));
    for (int tick = 0; tick < 59; ++tick) fixture.runtime->fixedUpdate();
    CHECK_THROWS(fixture.runtime->fixedUpdate());
    CHECK(fixture.runtime->presentation().activeCutscene.empty());
    CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
    CHECK(fixture.runtime->presentation().hudVisible);
  }

  SECTION("computer init failure") {
    ReadyFixture fixture;
    fixture.services.failingScript = "run3/lua/computer-init.lua";
    fixture.runtime->start();
    const auto terminal = fixture.registry.findFirst("terminal");
    REQUIRE(terminal.has_value());
    CHECK_THROWS(fixture.runtime->interact(*terminal));
    CHECK_FALSE(fixture.runtime->presentation().computerFocused);
    CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
    CHECK(fixture.runtime->presentation().hudVisible);
  }

  SECTION("active computer map unload") {
    ReadyFixture fixture;
    fixture.runtime->start();
    const auto terminal = fixture.registry.findFirst("terminal");
    REQUIRE(terminal.has_value());
    REQUIRE(fixture.runtime->interact(*terminal));
    REQUIRE_NOTHROW(fixture.runtime->unload(false));
    CHECK_FALSE(fixture.runtime->presentation().computerFocused);
    CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
    CHECK(fixture.runtime->presentation().hudVisible);
    CHECK(fixture.services.count<gameplay::DestroyRuntimeEntities>() == 1);
  }
}

TEST_CASE("Step 8E stable state and authored train binding round trip",
          "[step8e][save][parent]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"world", "setCameraParent", {"platform"}}));
  fixture.services.platform.position.x = 12;
  fixture.runtime->fixedUpdate();
  CHECK(fixture.services.count<gameplay::ApplyRuntimeParentMotion>() == 1);
  REQUIRE(fixture.runtime->startCutscene("intro"));
  fixture.runtime->fixedUpdate();
  const std::string state = fixture.runtime->serializeState();
  CHECK(state.rfind("RUN3_SEQUENCE_STATE 5", 0) == 0);
  fixture.runtime->skipCutscene();
  for (int tick = 0; tick < 10; ++tick) fixture.runtime->fixedUpdate();
  REQUIRE_NOTHROW(fixture.runtime->restoreSerializedState(state));
  CHECK(fixture.runtime->presentation().activeCutscene == "intro");
  CHECK(fixture.runtime->presentation().camera.has_value());
}

TEST_CASE("Step 8C full camera parent rotates the authored local offset",
          "[step8c][parent][rotation]") {
  ReadyFixture fixture;
  fixture.services.player = {12, 0, 0};
  fixture.runtime->start();
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"world", "setCameraParent", {"platform"}}));
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"world", "setFullCameraParent", {"true"}}));
  fixture.services.platform.rotation = {0, 0, 1, 0};
  fixture.runtime->fixedUpdate();
  const auto motion = std::find_if(
      fixture.services.commands.rbegin(), fixture.services.commands.rend(),
      [](const auto &command) {
        return std::holds_alternative<gameplay::ApplyRuntimeParentMotion>(
            command);
      });
  REQUIRE(motion != fixture.services.commands.rend());
  CHECK(std::get<gameplay::ApplyRuntimeParentMotion>(*motion).translation.x ==
        -4.0);
}

TEST_CASE("Step 8E chapter transition cancels presentation before request",
          "[step8e][transition]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE(fixture.runtime->startCutscene("intro"));
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"sequence", "startEvent", {"transition"}}));
  fixture.runtime->fixedUpdate();
  CHECK(fixture.runtime->presentation().activeCutscene.empty());
  CHECK(fixture.runtime->presentation().hudVisible);
  CHECK(fixture.services.count<gameplay::ChangeRuntimeMap>() == 1);
}

TEST_CASE("Step 8E Lua changeLevel immediately ends a cutscene",
          "[step8e][transition][lua]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE(fixture.runtime->startCutscene("intro"));
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"world", "changeLevel", {"tlwhome01"}}));
  CHECK(fixture.runtime->presentation().activeCutscene.empty());
  CHECK_FALSE(fixture.runtime->presentation().playerFrozen);
  const auto transition = std::find_if(
      fixture.services.commands.begin(), fixture.services.commands.end(),
      [](const auto &command) {
        const auto *change = std::get_if<gameplay::ChangeRuntimeMap>(&command);
        return change != nullptr && change->map == "tlwhome01";
      });
  CHECK(transition != fixture.services.commands.end());
}

TEST_CASE("Step 8E unsupported changeleveld warns without stopping the map",
          "[step8e][transition]") {
  ReadyFixture fixture;
  fixture.runtime->start();
  REQUIRE_NOTHROW(fixture.runtime->dispatchScriptCall(
      {"sequence", "startEvent", {"legacy-delayed-transition"}}));
  REQUIRE_NOTHROW(fixture.runtime->fixedUpdate());
  CHECK(fixture.services.count<gameplay::ChangeRuntimeMap>() == 0);
  const auto warning = std::find_if(
      fixture.services.commands.begin(), fixture.services.commands.end(),
      [](const auto &command) {
        const auto *log = std::get_if<gameplay::RuntimeLog>(&command);
        return log != nullptr && log->message.find("<changeleveld>") !=
                                     std::string::npos;
      });
  CHECK(warning != fixture.services.commands.end());
}

TEST_CASE("Step 8E selected content constructs every computer and cutscene",
          "[step8e][content]") {
  const fs::path root = fs::path(RUN3_TEST_SOURCE_DIR) /
                        "Games/The Long Way/TheLongWay";
  if (!fs::is_directory(root)) SKIP("optional author content not attached");
  const AppPaths paths = AppPaths::resolve(
      fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e-content.exe", root,
      fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e-content-user");
  for (const auto &[map, computers, cutscenes] :
       std::vector<std::tuple<std::string, int, int>>{{"tlwcao", 4, 1},
                                                      {"tlwhome02", 5, 3}}) {
    const auto definition = content::loadMapDefinition(paths, map, "low");
    gameplay::EntityRegistry registry;
    static_cast<void>(gameplay::populateEntityRegistry(definition, registry,
                                                        false));
    Services services;
    gameplay::SequenceRuntime runtime(definition, registry, services);
    CHECK(std::count_if(runtime.states().begin(), runtime.states().end(),
                        [](const auto &state) { return state.tag == "computer"; })
          == computers);
    int actualCutscenes{};
    const auto declarations = content::sequenceDeclarations(definition);
    for (const auto *declaration : declarations) {
      actualCutscenes += declaration->tag == "cutscene";
      if (declaration->tag == "computer") {
        for (const std::string_view key : {"script", "cNearScript",
                                           "cShutScript"}) {
          const std::string *script = declaration->attribute(key);
          if (script != nullptr && !script->empty()) {
            INFO(map << " computer script " << *script);
            CHECK(fs::is_regular_file(root / *script));
          }
        }
      }
    }
    CHECK(actualCutscenes == cutscenes);
    runtime.start();
    for (const auto *declaration : declarations) {
      const std::string *name = declaration->attribute("name");
      if (name == nullptr) continue;
      if (declaration->tag == "computer") {
        const auto handle = registry.findFirst(*name);
        REQUIRE(handle.has_value());
        INFO(map << " computer " << *name);
        CHECK(runtime.interact(*handle));
        CHECK(runtime.presentation().computerFocused);
        CHECK(runtime.exitComputer());
      } else if (declaration->tag == "cutscene") {
        INFO(map << " cutscene " << *name);
        CHECK(runtime.startCutscene(*name));
        runtime.fixedUpdate();
        CHECK(runtime.presentation().activeCutscene == *name);
        CHECK(runtime.skipCutscene());
        for (int frame = 0;
             frame < 1200 && !runtime.presentation().activeCutscene.empty();
             ++frame) {
          const int steps = static_cast<int>(runtime.cutsceneTimeScale());
          for (int tick = 0; tick < steps; ++tick) runtime.fixedUpdate();
        }
        CHECK(runtime.presentation().activeCutscene.empty());
      }
    }
    for (const auto *event : content::sequenceEvents(definition)) {
      if (event->tag != "cutscene") continue;
      CHECK(std::any_of(declarations.begin(), declarations.end(),
                        [event](const auto *declaration) {
        return declaration->tag == "cutscene" &&
               declaration->attribute("name") != nullptr &&
               event->attribute("name") != nullptr &&
               *declaration->attribute("name") == *event->attribute("name");
      }));
      for (const auto &run : event->children) {
        if (run.tag != "run") continue;
        const std::string *script = run.attribute("script");
        REQUIRE(script != nullptr);
        INFO(map << " cutscene hook " << *script);
        CHECK(fs::is_regular_file(root / *script));
      }
    }
  }
}

TEST_CASE("Step 8E computer skins preserve the monitor material in original and derived maps",
          "[step8e][computer][content][regression]") {
  const auto source = fs::path(RUN3_TEST_SOURCE_DIR);
  const auto root = source / "Games/The Long Way/TheLongWay";
  if (!fs::is_directory(root)) SKIP("optional author content not attached");
  for (const bool derived : {false, true}) {
    CAPTURE(derived);
    auto paths = AppPaths::resolve(source / "build/computer-material-test.exe",
        root, source / "build/computer-material-test-user");
    if (derived) paths.setContentOverlay(source / "derived-content/tlwrm");
    for (const auto &[map, name, material] :
         std::vector<std::tuple<std::string, std::string, std::string>>{
             {"tlwcao", "amiga1000#2", "AMIGA100001-Default2"},
             {"tlwstations02", "amiga1000#0", ""}}) {
      CAPTURE(map, name);
      const auto definition = content::loadMapDefinition(paths, map, "high");
      gameplay::EntityRegistry registry;
      static_cast<void>(gameplay::populateEntityRegistry(definition, registry, false));
      Services services;
      gameplay::SequenceRuntime runtime(definition, registry, services);
      runtime.start();
      const auto spawned = std::find_if(services.commands.begin(), services.commands.end(),
          [name](const auto &command) {
            const auto *spawn = std::get_if<gameplay::SpawnRuntimeEntity>(&command);
            return spawn != nullptr && spawn->spec.name == name;
          });
      REQUIRE(spawned != services.commands.end());
      const auto &spec = std::get<gameplay::SpawnRuntimeEntity>(*spawned).spec;
      CHECK(spec.mesh == "amiga1000.mesh");
      CHECK(spec.materialSubEntity == 0);
      CHECK(spec.material == material);
      const auto handle = registry.findFirst(name);
      REQUIRE(handle.has_value());
      REQUIRE(runtime.interact(*handle));
      const auto display = std::find_if(services.commands.rbegin(), services.commands.rend(),
          [](const auto &command) {
            return std::holds_alternative<gameplay::SetComputerPresentation>(command);
          });
      REQUIRE(display != services.commands.rend());
      CHECK(std::get<gameplay::SetComputerPresentation>(*display).material ==
            "AMIGA1000AmigaMon");
      REQUIRE(runtime.exitComputer());
      for (const auto &command : services.commands)
        if (const auto *spawn = std::get_if<gameplay::SpawnRuntimeEntity>(&command);
            spawn != nullptr && spawn->spec.kind != gameplay::RuntimeEntityKind::Computer)
          CHECK_FALSE(spawn->spec.materialSubEntity.has_value());
    }
  }
}

TEST_CASE("Step 8E real stations chapter transition keeps authored target",
          "[step8e][content][transition]") {
  const fs::path root = fs::path(RUN3_TEST_SOURCE_DIR) /
                        "Games/The Long Way/TheLongWay";
  if (!fs::is_directory(root)) SKIP("optional author content not attached");
  const AppPaths paths = AppPaths::resolve(
      fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e-transition.exe", root,
      fs::path(RUN3_TEST_SOURCE_DIR) / "build/step8e-transition-user");
  const auto definition = content::loadMapDefinition(paths, "tlwstations01",
                                                      "low");
  gameplay::EntityRegistry registry;
  static_cast<void>(gameplay::populateEntityRegistry(definition, registry,
                                                      false));
  Services services;
  services.player = {-7775.07, -14958.5, -40063.7};
  gameplay::SequenceRuntime runtime(definition, registry, services);
  runtime.start();
  runtime.fixedUpdate();
  const auto transition = std::find_if(
      services.commands.begin(), services.commands.end(),
      [](const auto &command) {
        const auto *change = std::get_if<gameplay::ChangeRuntimeMap>(&command);
        return change != nullptr && change->map == "tlwstations02";
      });
  CHECK(transition != services.commands.end());
  CHECK(runtime.presentation().activeCutscene.empty());
  CHECK_FALSE(runtime.presentation().computerFocused);
}
