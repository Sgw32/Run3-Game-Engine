#pragma once

#include <run3/physics/Physics.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace run3::gameplay {

struct PlayerConfig {
  double radius{20.0};
  double standingHeight{200.0};
  double crouchingHeight{110.0};
  double eyeOffset{50.0};
  double crouchingEyeOffset{20.0};
  double massKg{40.0};
  double walkSpeed{300.0};
  double runSpeed{520.0};
  double noclipSpeed{650.0};
  double jumpSpeed{360.0};
  double ladderSpeed{220.0};
  double stepHeight{35.0};
  double groundProbe{8.0};
  double interactionDistance{250.0};
  double weaponDistance{100000.0};
  double maxHealth{100.0};
  // Game units are centimetres: safe through ~2.9 m, lethal near 10 m.
  double safeLandingSpeed{750.0};
  double lethalLandingSpeed{1400.0};
  bool deathText{false};
  bool healthColorEffect{true};
  double regenerationDelay{5.0};
  double regenerationPerSecond{2.0};
  double minimumHealthSpeed{0.55};
};

struct PlayerCommand {
  double strafe{};
  double forward{};
  double vertical{};
  bool run{};
  bool jump{};
  bool crouch{};
};

struct PlayerState {
  physics::Vec3 position;
  physics::Vec3 velocity;
  bool grounded{};
  bool crouched{};
  bool noclip{};
  bool onLadder{};
  bool parented{};
  double health{100.0};
  double maxHealth{100.0};
  bool godMode{};
};

enum class ObjectPickResult { Ignored, Picked, Released };

class PlayerController final {
public:
  PlayerController(physics::PhysicsWorld &world, PlayerConfig config = {});

  void spawn(physics::Vec3 centrePosition);
  void setCommand(PlayerCommand command) noexcept;
  void setYawRadians(double yaw) noexcept;
  void fixedUpdate(double seconds = physics::PhysicsWorld::fixedStepSeconds);
  [[nodiscard]] physics::StepResult simulateFixedStep();

  void setNoclip(bool enabled);
  void toggleNoclip();
  void setOnLadder(bool enabled) noexcept;
  void setFrozen(bool enabled);
  void teleport(physics::Vec3 centrePosition);
  void applyOriginShift(physics::Vec3 offset) noexcept;
  void applyParentMotion(physics::Vec3 translationPerStep) noexcept;
  void setParented(bool enabled) noexcept;
  // Returns the actual health lost, after god mode and health clamping.
  double damage(double amount);
  void setHealth(double health);
  void setGodMode(bool enabled) noexcept;
  [[nodiscard]] bool alive() const noexcept { return health_ > 0.0; }
  [[nodiscard]] bool attackable() const noexcept {
    return alive() && !frozen_ && !noclip_;
  }

  [[nodiscard]] PlayerState state() const;
  [[nodiscard]] physics::Vec3 collisionHalfExtents() const noexcept;
  [[nodiscard]] physics::Vec3 eyePosition() const;
  [[nodiscard]] physics::Vec3 viewDirection(double pitchRadians = 0.0) const;
  [[nodiscard]] std::optional<physics::RaycastHit>
  useRaycast(double pitchRadians = 0.0) const;
  [[nodiscard]] std::optional<physics::RaycastHit>
  weaponRaycast(double pitchRadians = 0.0) const;
  [[nodiscard]] ObjectPickResult
  togglePickedBody(const physics::RaycastHit &hit);
  void updatePickedBody(
      double pitchRadians = 0.0,
      double seconds = physics::PhysicsWorld::fixedStepSeconds);
  void releasePickedBody();
  [[nodiscard]] physics::BodyId pickedBodyId() const noexcept;
  [[nodiscard]] physics::BodyId bodyId() const noexcept;

private:
  void rebuildBody(bool crouched);
  void updateGrounded();
  bool canStand() const;
  void tryStep(physics::Vec3 horizontalDirection);
  std::optional<physics::RaycastHit> castForward(double distance,
                                                 double pitch) const;

  physics::PhysicsWorld *world_{};
  PlayerConfig config_;
  physics::BodyHandle body_;
  PlayerCommand command_;
  physics::Vec3 noclipPosition_;
  physics::Vec3 parentMotion_;
  physics::Vec3 parentedPosition_;
  double yaw_{};
  double health_{100.0};
  double fallingSpeed_{};
  double sinceDamage_{};
  bool godMode_{};
  bool grounded_{};
  bool crouched_{};
  bool noclip_{};
  bool onLadder_{};
  bool parented_{};
  bool frozen_{};
  bool jumpWasDown_{};
  physics::BodyId pickedBody_{};
  physics::Vec3 pickedLocalPivot_{};
};

struct ReplayFrame {
  PlayerCommand command;
  std::size_t fixedSteps{1};
};

void runReplay(PlayerController &player,
               const std::vector<ReplayFrame> &frames);

} // namespace run3::gameplay
