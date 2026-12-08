#pragma once

#include <run3/gameplay/EntityRegistry.hpp>
#include <run3/physics/Physics.hpp>

#include <filesystem>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace run3::gameplay {

enum class RuntimeEntityKind {
  Button,
  Door,
  Rotator,
  Pendulum,
  Train,
  Trigger,
  Ladder,
  Pickup,
  DarkZone,
  Npc,
  Computer
};

struct RuntimeVisualPartSpec {
  std::string name;
  std::string mesh;
  std::string material;
  physics::Transform transform;
  physics::Vec3 scale{1.0, 1.0, 1.0};
  bool collision{};
};

struct RuntimeParticleSpec {
  std::string name;
  std::string templateName;
  physics::Vec3 position;
  physics::Vec3 scale{1.0, 1.0, 1.0};
  bool visible{};
  physics::Quaternion rotation;
};

struct RuntimeEntitySpec {
  EntityHandle handle;
  RuntimeEntityKind kind{RuntimeEntityKind::Trigger};
  std::string name;
  std::string mesh;
  std::string material;
  // Empty selects the whole entity. Legacy computer skins affect only slot 0.
  std::optional<unsigned> materialSubEntity;
  std::string parent;
  physics::Transform transform;
  physics::Vec3 scale{1.0, 1.0, 1.0};
  physics::Vec3 halfExtents{1.0, 1.0, 1.0};
  // Legacy NPC physPosit and physSize remain the manual placement path.
  // autoPosition replaces both with a body fitted to the walking pose.
  physics::Vec3 visualOffset{};
  physics::Vec3 collisionScale{1.0, 1.0, 1.0};
  physics::Vec3 autoPositionCorrection{1.0, 1.0, 1.0};
  // physAutoCorrection offsetY: visual lift in world centimetres, independent
  // of the physics body's position and the authored mesh scale.
  double autoPositionOffsetY{};
  bool autoPosition{};
  std::string autoPositionAnimation;
  bool gravityEnabled{true};
  physics::Vec3 visualRotationAxis{0.0, 1.0, 0.0};
  double visualRotationDegrees{};
  double visualYawDegrees{};
  double renderDistance{10000.0};
  std::string handBone{"Hand"};
  bool strangeLook{};
  // Stable equivalents of npc_neutral's legacy uniqueMult and per-instance
  // behavior randomness.
  double animationTimeMultiplier{1.0};
  std::uint64_t behaviorSeed{};
  std::string headBone{"BMan0002-Head"};
  physics::Vec3 headAxis{0.0, 1.0, 0.0};
  bool visible{true};
  bool collision{true};
  bool castShadows{true};
  std::vector<RuntimeVisualPartSpec> parts;
  std::vector<RuntimeParticleSpec> particles;
};

struct SpawnRuntimeEntity { RuntimeEntitySpec spec; };
struct DestroyRuntimeEntity { EntityHandle handle; };
struct DestroyRuntimeEntities {};
struct SetRuntimeTransform {
  EntityHandle handle;
  physics::Transform transform;
};
struct SetRuntimeNpcVisualOffset {
  EntityHandle handle;
  physics::Vec3 offset;
};
struct SetRuntimeVisible {
  EntityHandle handle;
  bool visible{};
};
struct SetRuntimeCollision {
  EntityHandle handle;
  bool enabled{};
};
struct SetRuntimeNamedVisible {
  std::string name;
  std::optional<bool> visible;
};
struct SetRuntimeNamedMaterial {
  std::string name;
  std::string material;
};
struct SetRuntimeLightVisible {
  std::string name;
  std::optional<bool> visible;
};
struct PlayRuntimeSound {
  EntityHandle owner;
  std::filesystem::path path;
  physics::Vec3 position;
  bool loop{};
  float gain{1.0F};
  bool immediate{};
};
struct StopRuntimeSound { EntityHandle owner; };
struct PlayRuntimeEffect {
  std::filesystem::path path;
  physics::Vec3 position;
  float durationSeconds{1.0F};
  bool spatial{};
};
struct SetRuntimeMusicGain { float gain{1.0F}; };
struct SetRuntimeAmbientEnabled {
  std::string name;
  bool enabled{};
};
struct RunRuntimeScript { std::filesystem::path path; };
struct ChangeRuntimeMap { std::string map; };
struct DamageRuntimePlayer { double amount{}; };
struct TeleportRuntimePlayer { physics::Vec3 position; };
struct ApplyRuntimeParentMotion { physics::Vec3 translation; };
// Script-authored train/camera parenting is a gameplay constraint, not just a
// camera hint.  While attached the player is pinned to the authored relative
// position and ordinary movement/gravity cannot make the capsule drift.
struct SetRuntimePlayerParented { bool parented{}; };
struct SetRuntimeHudVisible { bool visible{true}; };
struct SetRuntimeSubtitle { std::string text; double seconds{}; };
struct SetRuntimeTypewriterText {
  std::string text;
  double fadeSeconds{0.5};
  double typeSeconds{3.0};
};
struct SetRuntimeInventoryEnabled { bool enabled{true}; };
struct SetRuntimeFlashlightAllowed { bool allowed{true}; };
struct ToggleRuntimeFlashlight {};
struct SetRuntimeFov {
  // An empty value restores the configured gameplay FOV.
  std::optional<double> degrees;
};
struct SetRuntimeNearClip {
  // Centimeters. Empty restores the legacy player default (10 cm).
  std::optional<double> distance;
};
struct SetRuntimeFarClip {
  // Centimeters; zero means infinite. Empty restores 100,000 cm.
  std::optional<double> distance;
};
struct SetRuntimeCompositor {
  std::string name;
  bool enabled{};
};
struct SetRuntimeShaderParameter {
  std::string program;
  std::string parameter;
  std::string value;
};
struct SetRuntimeEffectEnabled {
  std::string name;
  std::optional<bool> enabled;
};
struct SetRuntimeEmitterEnabled {
  std::string name;
  std::optional<bool> enabled;
};
struct CreateRuntimeParticle {
  std::string templateName;
  std::string name;
  physics::Vec3 position;
  physics::Vec3 scale{1.0, 1.0, 1.0};
};
struct DestroyRuntimeParticle { std::string name; };
struct SetComputerPresentation {
  EntityHandle owner;
  std::string material;
  bool focused{};
  bool allowVirtualDisplay{true};
};
struct SendComputerInput {
  EntityHandle owner;
  std::string text;
  int key{};
  bool pressed{};
};
struct UpdateComputerDisplay {
  std::string command;
  std::vector<std::string> arguments;
};

// Step 9 may replace this presentation-only adapter. Gameplay communicates
// solely in backend-neutral handles, material keys, text and Run3 keys.
class IComputerPresentation {
public:
  virtual ~IComputerPresentation() = default;
  virtual void setComputerPresentation(
      const SetComputerPresentation &state) = 0;
  virtual void sendComputerInput(const SendComputerInput &input) = 0;
};
struct SetRuntimeDarkness { double factor{1.0}; };
struct StartRuntimeCredits { std::filesystem::path config; };
struct PlayRuntimeAnimation {
  EntityHandle owner;
  std::string animation;
  bool loop{};
};
struct NpcRuntimeCommand {
  std::string name;
  int legacyEvent{};
  std::string argument;
  std::string secondArgument;
  bool broadcast{};
};
struct DestroyNpcRuntimeCommand { std::string name; };
struct SetNpcFlashlight { EntityHandle owner; bool enabled{}; };
struct SetNpcAttachment {
  EntityHandle owner;
  std::string object;
  std::string bone;
  bool attach{true};
};
struct PlayRuntimeFacial {
  EntityHandle owner;
  std::filesystem::path definition;
  physics::Vec3 position;
};
struct SpawnRuntimeRagdoll {
  EntityHandle owner;
  physics::Transform transform;
};
struct SetNpcUpdateInterval { double seconds{}; };
struct TickRuntimeNpcPhysics { double seconds{}; };
struct SetRuntimeNpcGravity { EntityHandle handle; bool enabled{true}; };
struct SetRuntimeBodyFrozen { std::string name; bool frozen{true}; };
struct DeferredLegacyCommand {
  std::string name;
  std::string detail;
};
struct RuntimeLog { std::string message; };

using GameCommand =
    std::variant<SpawnRuntimeEntity, DestroyRuntimeEntity, DestroyRuntimeEntities,
                 SetRuntimeTransform, SetRuntimeNpcVisualOffset,
                 SetRuntimeVisible, SetRuntimeCollision,
                 SetRuntimeNamedVisible, SetRuntimeNamedMaterial,
                 SetRuntimeLightVisible,
                 PlayRuntimeSound,
                 StopRuntimeSound, PlayRuntimeEffect, SetRuntimeMusicGain,
                 SetRuntimeAmbientEnabled, RunRuntimeScript, ChangeRuntimeMap,
                 DamageRuntimePlayer, TeleportRuntimePlayer,
                 ApplyRuntimeParentMotion, SetRuntimePlayerParented,
                 SetRuntimeHudVisible,
                  SetRuntimeSubtitle, SetRuntimeTypewriterText,
                  SetRuntimeInventoryEnabled,
                  SetRuntimeFlashlightAllowed, ToggleRuntimeFlashlight, SetNpcFlashlight,
                  SetRuntimeFov,
                  SetRuntimeNearClip, SetRuntimeFarClip,
                  SetRuntimeCompositor,
                 SetRuntimeShaderParameter, SetRuntimeEffectEnabled,
                 SetRuntimeEmitterEnabled,
                 CreateRuntimeParticle, DestroyRuntimeParticle,
                 SetComputerPresentation,
                 SendComputerInput, UpdateComputerDisplay, SetRuntimeDarkness, StartRuntimeCredits,
                 PlayRuntimeAnimation, NpcRuntimeCommand,
                 DestroyNpcRuntimeCommand,
                 SetNpcAttachment,
                 PlayRuntimeFacial, SpawnRuntimeRagdoll,
                 SetNpcUpdateInterval,
                 TickRuntimeNpcPhysics,
                 SetRuntimeNpcGravity,
                 SetRuntimeBodyFrozen,
                 DeferredLegacyCommand, RuntimeLog>;

class IGameServices {
public:
  virtual ~IGameServices() = default;
  virtual void submit(const GameCommand &command) = 0;
  [[nodiscard]] virtual physics::Vec3 playerPosition() const = 0;
  [[nodiscard]] virtual physics::Vec3 playerHalfExtents() const = 0;
  [[nodiscard]] virtual bool playerStandingOn(EntityHandle handle) const = 0;
  [[nodiscard]] virtual std::optional<bool>
  lightVisible(std::string_view name) const = 0;
  [[nodiscard]] virtual std::optional<physics::Transform>
  runtimeTransform(std::string_view) const { return std::nullopt; }
  [[nodiscard]] virtual physics::Vec3
  runtimeScale(std::string_view) const { return {1.0, 1.0, 1.0}; }
  [[nodiscard]] virtual std::optional<physics::Transform>
  settleRuntimeNpc(EntityHandle) { return std::nullopt; }
  [[nodiscard]] virtual std::optional<physics::Vec3>
  runtimeNpcHalfExtents(EntityHandle) const { return std::nullopt; }
  [[nodiscard]] virtual bool runtimeFacialActive(EntityHandle) const {
    return false;
  }
  [[nodiscard]] virtual double runtimeFovDegrees() const { return 75.0; }
  [[nodiscard]] virtual bool playerAttackable() const { return true; }
  [[nodiscard]] virtual physics::Transform runtimeCameraTransform() const {
    return {playerPosition(), {}};
  }
  // Cutscenes may use the real decoded music cursor as their presentation
  // clock. Services without audio retain the deterministic fixed-step clock.
  [[nodiscard]] virtual std::optional<double> runtimeMusicSeconds() const {
    return std::nullopt;
  }
  // Decoded track duration, used with authored musicLength to reproduce the
  // original normalized music-position clock.
  [[nodiscard]] virtual std::optional<double> runtimeMusicDurationSeconds() const {
    return std::nullopt;
  }
  virtual bool seekRuntimeMusicSeconds(double) { return false; }
};

} // namespace run3::gameplay
