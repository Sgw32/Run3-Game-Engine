#include <run3/gameplay/NpcSystem.hpp>
#include <run3/gameplay/NpcBehavior.hpp>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace run3::gameplay {
namespace {
using content::AuthoredElement;

std::string origin(const AuthoredElement &element) {
  return element.source.file.generic_string() + ":" +
         std::to_string(element.source.line) + ":" +
         std::to_string(element.source.column) + " [npc '" +
         (element.attribute("name") ? *element.attribute("name") : "unnamed") +
         "']";
}
std::string attribute(const AuthoredElement &element, std::string_view name,
                      std::string fallback = {}) {
  const auto *value = element.attribute(name);
  return value ? *value : std::move(fallback);
}
double number(const AuthoredElement &element, std::string_view name,
              double fallback) {
  const auto *text = element.attribute(name);
  if (!text) return fallback;
  try {
    std::size_t used{};
    const double value = std::stod(*text, &used);
    if (used != text->size() || !std::isfinite(value)) throw std::invalid_argument("number");
    return value;
  } catch (const std::exception &) {
    throw std::runtime_error(origin(element) + ": invalid " +
                             std::string(name) + "='" + *text + "'");
  }
}
bool boolean(const AuthoredElement &element, std::string_view name,
             bool fallback) {
  const auto *value = element.attribute(name);
  if (!value) return fallback;
  if (*value == "true" || *value == "1") return true;
  if (*value == "false" || *value == "0") return false;
  throw std::runtime_error(origin(element) + ": invalid boolean " +
                           std::string(name));
}
physics::Vec3 vector(const AuthoredElement &element,
                     physics::Vec3 fallback = {},
                     std::string_view multiplierAttribute = "mul") {
  const double multiplier = number(element, multiplierAttribute, 1.0);
  return {number(element, "x", fallback.x) * multiplier,
          number(element, "y", fallback.y) * multiplier,
          number(element, "z", fallback.z) * multiplier};
}
physics::Vec3 parseVector(const std::string &text) {
  std::string normalized = text;
  std::replace(normalized.begin(), normalized.end(), ',', ' ');
  std::istringstream input(normalized);
  physics::Vec3 result;
  std::string extra;
  if (!(input >> result.x >> result.y >> result.z) || (input >> extra) ||
      !std::isfinite(result.x) || !std::isfinite(result.y) ||
      !std::isfinite(result.z)) {
    throw std::invalid_argument("expected three finite coordinates, got '" + text + "'");
  }
  return result;
}
physics::Quaternion parseQuaternion(const std::string &text) {
  std::string normalized = text;
  std::replace(normalized.begin(), normalized.end(), ',', ' ');
  std::istringstream input(normalized);
  physics::Quaternion result;
  std::string extra;
  if (!(input >> result.w >> result.x >> result.y >> result.z) ||
      (input >> extra) || !std::isfinite(result.w) ||
      !std::isfinite(result.x) || !std::isfinite(result.y) ||
      !std::isfinite(result.z))
    throw std::invalid_argument("expected four finite quaternion components");
  return result;
}
physics::Quaternion inverse(physics::Quaternion q) {
  const double length = q.w*q.w + q.x*q.x + q.y*q.y + q.z*q.z;
  if (length <= 1e-12) return {};
  return {q.w / length, -q.x / length, -q.y / length, -q.z / length};
}
physics::Quaternion multiply(physics::Quaternion a, physics::Quaternion b) {
  return {a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z,
          a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
          a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
          a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w};
}
physics::Vec3 rotate(physics::Quaternion q, physics::Vec3 v) {
  const auto r = multiply(multiply(q, {0, v.x, v.y, v.z}), inverse(q));
  return {r.x, r.y, r.z};
}
double separation(physics::Vec3 left, physics::Vec3 right) {
  const double x = right.x - left.x, y = right.y - left.y, z = right.z - left.z;
  return std::sqrt(x * x + y * y + z * z);
}
void appendNodes(const AuthoredElement &element,
                 std::vector<air3::PathNode> &nodes,
                 double sceneMultiplier) {
  if (element.tag == "npcnode") {
    const auto position = vector(element, {}, "m");
    nodes.push_back({static_cast<air3::NodeId>(element.order + 1),
        {position.x * sceneMultiplier, position.y * sceneMultiplier,
         position.z * sceneMultiplier}});
  }
  if (element.tag == "integratedSequence") return;
  for (const auto &child : element.children)
    appendNodes(child, nodes, sceneMultiplier);
}
} // namespace

std::optional<NpcEvent> npcEventFromLegacy(int code) noexcept {
  if (code < 0 || code > 32) return std::nullopt;
  return static_cast<NpcEvent>(code);
}

struct NpcSystem::Impl {
  struct Record {
    NpcSnapshot publicState;
    content::SourceLocation source;
    std::string mesh, material, parent, nearScript, useScript, goalScript, deathScript;
    std::string handBone{"Hand"}, headBone{"BMan0002-Head"};
    physics::Vec3 headAxis{0.0, 1.0, 0.0};
    physics::Vec3 parentOffset;
    physics::Quaternion parentRotation;
    physics::Vec3 visualOffset{};
    physics::Vec3 collisionScale{1.0, 1.0, 1.0};
    physics::Vec3 autoPositionCorrection{1.0, 1.0, 1.0};
    double autoPositionOffsetY{};
    physics::Vec3 visualRotationAxis{0.0, 1.0, 0.0};
    double visualRotationDegrees{};
    double speed{1.0}, stopDistance{1.0}, renderDistance{10000.0};
    double farFind{1000.0}, attackDistance{130.0}, headshotDistance{20.0};
    double attackDamage{10.0}, attackInterval{1.0};
    double perceptionSeconds{}, attackSeconds{};
    // 0 ready/approach, 1 windup, 2 strike, 3 recovery/fatigue.
    int attackPhase{};
    double phaseTime{}, attackWindup{0.2}, attackDuration{0.45}, fatigueRest{2.5};
    int swings{}, burstLength{3};
    bool strikeHit{};
    physics::Vec3 bodyHalf{20, 90, 20};
    double personalSpace{12};
    std::string attackAnimation{"Attack"};
    bool aiEnabled{true};
    double movementMultiplier{1.0}, yShift{};
    double rotateSpeed{50.0};
    bool stopAtDistance{}, animated{true}, ragdoll{}, spawned{};
    bool autoPosition{};
    bool headshotEnabled{}, suspended{}, nearFired{};
    bool facialPaused{};
    bool strangeLook{};
    bool flashlight{};
    bool gravityEnabled{true};
    bool castShadows{true};
    std::uint64_t behaviorSeed{};
    double animationTimeMultiplier{1.0};
    std::vector<air3::PathNode> path;
    std::size_t waypoint{1};
    double pathRetrySeconds{};
    double stalledSeconds{}, requestedMove{};
    physics::Vec3 moveOrigin;
    bool avoidPlayer{true};
    double navigationClearance{30.0};
  };

  Impl(const content::MapDefinition &map, EntityRegistry &entities,
       const physics::IPhysicsQuery &query, IGameServices &game)
      : registry(&entities), services(&game), navigation(query) {
    // DotSceneLoader scales aiNodes by the scene multiplier (and local m).
    // Sequence::parseVector3 instead uses local mul for NPC spawn data.
    appendNodes(map.scene, navigationNodes, number(map.scene, "multiplier", 1.0));
    navigation.setNodes(navigationNodes);
    for (const auto *element : content::sequenceDeclarations(map)) {
      if (element->tag != "npc") continue;
      Record npc;
      npc.source = element->source;
      npc.publicState.name = attribute(*element, "name", "unnamed");
      const std::string className = attribute(*element, "className", "npc_enemy");
      if (className == "npc_neutral") npc.publicState.npcClass = NpcClass::Neutral;
      else if (className == "npc_enemy") npc.publicState.npcClass = NpcClass::Enemy;
      else throw std::runtime_error(origin(*element) + ": unsupported live NPC class '" + className + "'");
      npc.mesh = attribute(*element, "meshFile", "ninja.mesh");
      npc.material = attribute(*element, "materialFile");
      npc.handBone = attribute(*element, "handBone", "Hand");
      npc.headBone = attribute(*element, "headBone", "BMan0002-Head");
      npc.headAxis = parseVector(attribute(*element, "headAxis", "0 1 0"));
      npc.strangeLook = boolean(*element, "strange_look", false);
      npc.nearScript = attribute(*element, "cNearScript");
      npc.goalScript = attribute(*element, "scriptOnReach");
      npc.deathScript = attribute(*element, "scriptOnDeath");
      npc.speed = number(*element, "velocity", 1.0);
      npc.stopDistance = number(*element, "stopDist", 1.0);
      npc.renderDistance = number(*element, "renderDist", 10000.0);
      npc.attackDistance = number(*element, "attackAnimDist", 130.0);
      npc.attackDamage = number(*element, "attackDamage", 10.0);
      npc.attackInterval = number(*element, "attackInterval", 1.0);
      npc.attackAnimation = attribute(*element, "attackAnimation", "Attack");
      npc.attackWindup = number(*element, "attackWindup", 0.2);
      npc.attackDuration = number(*element, "attackDuration", 0.45);
      npc.fatigueRest = number(*element, "attackRest", 2.5);
      const double burst = number(*element, "attackBurst", 3);
      if (burst < 1 || burst > 100 || std::floor(burst) != burst)
        throw std::runtime_error(origin(*element) + ": attackBurst must be an integer from 1 to 100");
      npc.burstLength = static_cast<int>(burst);
      npc.personalSpace = number(*element, "personalSpace", 12.0);
      if (npc.attackDamage < 0 || npc.attackInterval <= 0 || npc.attackDistance < 0)
        throw std::runtime_error(origin(*element) + ": invalid attack settings");
      if (npc.attackWindup < 0 || npc.attackDuration <= 0 || npc.fatigueRest < 0 ||
          npc.burstLength < 1 || npc.personalSpace < 0)
        throw std::runtime_error(origin(*element) + ": invalid attack timing or spacing");
      npc.headshotDistance = number(*element, "headshotDist", 20.0);
      if (const auto *far = element->firstChild("farFind"))
        npc.farFind = number(*far, "dist", 1000.0);
      npc.yShift = number(*element, "yShift", 0.0);
      npc.rotateSpeed = number(*element, "rotateSpeed", 50.0);
      npc.publicState.health = number(*element, "health", 30.0);
      npc.stopAtDistance = boolean(*element, "stopAtDist", false);
      npc.animated = boolean(*element, "animated", true);
      npc.autoPosition = boolean(*element, "autoPosition", false);
      npc.ragdoll = boolean(*element, "ragdoll", false);
      npc.gravityEnabled = boolean(*element, "applyGravity", true);
      npc.castShadows = boolean(*element, "castShadows", true);
      npc.headshotEnabled = boolean(*element, "headshot", false);
      if (npc.speed < 0 || npc.rotateSpeed < 0 || npc.stopDistance < 0 || npc.publicState.health <= 0)
        throw std::runtime_error(origin(*element) + ": negative movement or invalid health");
      if (const auto *position = element->firstChild("position"))
        npc.publicState.transform.position = vector(*position);
      if (const auto *rotation = element->firstChild("rotate")) {
        npc.publicState.transform.rotation = {
            number(*rotation, "qw", 1.0), number(*rotation, "qx", 0.0),
            number(*rotation, "qy", 0.0), number(*rotation, "qz", 0.0)};
      }
      physics::Vec3 scale{1, 1, 1};
      if (const auto *authoredScale = element->firstChild("scale"))
        scale = vector(*authoredScale, scale);
      if (const auto *physPosition = element->firstChild("physPosit"))
        npc.visualOffset = vector(*physPosition);
      if (const auto *physSize = element->firstChild("physSize"))
        npc.collisionScale = vector(*physSize, npc.collisionScale);
      if (const auto *correction = element->firstChild("physAutoCorrection")) {
        npc.autoPositionCorrection =
            vector(*correction, npc.autoPositionCorrection);
        npc.autoPositionOffsetY = number(*correction, "offsetY", 0.0);
      }
      if (const auto *axis = element->firstChild("axis"))
        npc.visualRotationAxis = vector(*axis, npc.visualRotationAxis);
      if (const auto *angle = element->firstChild("angle"))
        npc.visualRotationDegrees = number(*angle, "f", 0.0);
      if (npc.collisionScale.x <= 0 || npc.collisionScale.y <= 0 ||
          npc.collisionScale.z <= 0)
        throw std::runtime_error(origin(*element) +
                                 ": physSize must be positive");
      if (npc.autoPositionCorrection.x <= 0 ||
          npc.autoPositionCorrection.y <= 0 ||
          npc.autoPositionCorrection.z <= 0)
        throw std::runtime_error(origin(*element) +
                                 ": physAutoCorrection must be positive");
      const auto handles = registry->findAll(npc.publicState.name);
      const auto found = std::find_if(handles.begin(), handles.end(),
          [this, element](EntityHandle handle) {
            const auto &record = registry->get(handle);
            return record.descriptor.owner == EntityOwner::Npc &&
                   record.descriptor.authoredOrder == element->order &&
                   record.descriptor.source.file == element->source.file;
          });
      if (found == handles.end())
        throw std::runtime_error(origin(*element) + ": no typed entity handle");
      npc.publicState.handle = *found;
      npc.behaviorSeed = stableNpcBehaviorSeed(
          npc.publicState.name, element->source.file.generic_string(),
          element->order);
      npc.animationTimeMultiplier =
          npcAnimationTimeMultiplier(npc.behaviorSeed);
      npc.publicState.animation = npc.animated ? "Idle1" : "";
      scales.push_back(scale);
      records.push_back(std::move(npc));
    }
    markPublicStatesDirty();
  }

  void refreshPublicStates() const {
    if (!publicStatesDirty) return;
    publicStates.clear();
    for (const auto &npc : records) {
      NpcSnapshot snapshot = npc.publicState;
      snapshot.parent = npc.parent;
      snapshot.gravityEnabled = npc.gravityEnabled;
      publicStates.push_back(std::move(snapshot));
    }
    publicStatesDirty = false;
  }
  void markPublicStatesDirty() noexcept { publicStatesDirty = true; }
  Record *find(std::string_view name) {
    auto it = std::find_if(records.begin(), records.end(), [name](const Record &record) {
      return record.publicState.name == name;
    });
    return it == records.end() ? nullptr : &*it;
  }
  Record *find(EntityHandle handle) {
    auto it = std::find_if(records.begin(), records.end(), [handle](const Record &record) {
      return record.publicState.handle == handle;
    });
    return it == records.end() ? nullptr : &*it;
  }
  void setAnimation(Record &npc, std::string name, bool loop = true) {
    if (!npc.animated || npc.publicState.animation == name) return;
    npc.publicState.animation = std::move(name);
    services->submit(PlayRuntimeAnimation{npc.publicState.handle,
                                           npc.publicState.animation, loop});
  }
  bool movementClear(const Record &npc, physics::Vec3 from, physics::Vec3 next) const {
    for (const auto &other : records) {
      if (&npc == &other || other.publicState.state == NpcState::Dead || !other.parent.empty()) continue;
      const auto p = other.publicState.transform.position;
      if (std::abs(p.y - next.y) >= npc.bodyHalf.y + other.bodyHalf.y) continue;
      const double minimum = std::hypot(npc.bodyHalf.x, npc.bodyHalf.z) +
                             std::hypot(other.bodyHalf.x, other.bodyHalf.z) +
                             std::max(npc.personalSpace, other.personalSpace);
      const double before = std::hypot(from.x - p.x, from.z - p.z);
      const double after = std::hypot(next.x - p.x, next.z - p.z);
      if (after > before + 1e-9 && before < minimum) continue; // permit escape from an authored overlap
      const double dx = next.x - from.x, dz = next.z - from.z;
      const double d2 = dx * dx + dz * dz;
      const double t = d2 > 1e-12 ? std::clamp(((p.x - from.x) * dx + (p.z - from.z) * dz) / d2, 0.0, 1.0) : 0;
      if (std::hypot(from.x + t * dx - p.x, from.z + t * dz - p.z) < minimum) return false;
    }
    return true;
  }
  void setGoal(Record &npc, physics::Vec3 goal) {
    const bool wasBlocked = npc.publicState.state == NpcState::Blocked &&
                            npc.publicState.goal == goal;
    npc.suspended = false;
    npc.publicState.goal = goal;
    npc.path = navigation.search(
        {0, npc.publicState.transform.position}, {0, goal}, npc.avoidPlayer,
        npc.navigationClearance);
    npc.waypoint = 1;
    npc.pathRetrySeconds = 0.0;
    npc.stalledSeconds = npc.requestedMove = 0.0;
    npc.publicState.state = npc.path.empty() ? NpcState::Blocked : NpcState::Navigating;
    if (npc.publicState.state == NpcState::Blocked) {
      setAnimation(npc, "Idle1");
      if (!wasBlocked)
        services->submit(RuntimeLog{"NPC '" + npc.publicState.name +
            "' has no path to requested goal; from=(" +
            std::to_string(npc.publicState.transform.position.x) + "," +
            std::to_string(npc.publicState.transform.position.y) + "," +
            std::to_string(npc.publicState.transform.position.z) + "), goal=(" +
            std::to_string(goal.x) + "," + std::to_string(goal.y) + "," +
            std::to_string(goal.z) + ")"});
    }
    else setAnimation(npc, "Walk");
  }
  void kill(Record &npc) {
    if (npc.flashlight) {
      npc.flashlight = false;
      services->submit(SetNpcFlashlight{npc.publicState.handle, false});
    }
    if (npc.publicState.state == NpcState::Dead) return;
    npc.publicState.state = NpcState::Dead;
    npc.path.clear();
    if (!npc.deathScript.empty()) services->submit(RunRuntimeScript{npc.deathScript});
    services->submit(StopRuntimeSound{npc.publicState.handle});
    if (npc.ragdoll) services->submit(SpawnRuntimeRagdoll{
        npc.publicState.handle, npc.publicState.transform});
    services->submit(SetRuntimeVisible{npc.publicState.handle, false});
    services->submit(SetRuntimeCollision{npc.publicState.handle, false});
  }

  EntityRegistry *registry{};
  IGameServices *services{};
  air3::AirPathFind navigation;
  std::vector<air3::PathNode> navigationNodes;
  std::vector<Record> records;
  std::vector<physics::Vec3> scales;
  mutable std::vector<NpcSnapshot> publicStates;
  mutable bool publicStatesDirty{true};
  double updateInterval{};
  double updateAccumulator{};
  bool started{}, unloaded{};
};

NpcSystem::NpcSystem(const content::MapDefinition &definition,
                     EntityRegistry &registry, const physics::IPhysicsQuery &query,
                     IGameServices &services)
    : impl_(std::make_unique<Impl>(definition, registry, query, services)) {}
NpcSystem::~NpcSystem() {
  try { unload(); } catch (...) {}
}

bool NpcSystem::setVisualOffset(std::string_view name, physics::Vec3 offset) {
  if (!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(offset.z))
    throw std::invalid_argument("NPC visual offset must be finite");
  auto *npc = impl_->find(name);
  if (npc == nullptr) return false;
  impl_->services->submit(SetRuntimeNpcVisualOffset{npc->publicState.handle, offset});
  npc->visualOffset = offset;
  return true;
}

void NpcSystem::start() {
  if (impl_->unloaded) throw std::logic_error("NPC map already unloaded");
  if (impl_->started) return;
  impl_->started = true;
  for (std::size_t i = 0; i < impl_->records.size(); ++i) {
    auto &npc = impl_->records[i];
    RuntimeEntitySpec spec;
    spec.handle = npc.publicState.handle;
    spec.kind = RuntimeEntityKind::Npc;
    spec.name = npc.publicState.name;
    spec.mesh = npc.mesh;
    spec.material = npc.material;
    spec.transform = npc.publicState.transform;
    spec.scale = impl_->scales[i];
    spec.visualOffset = npc.visualOffset;
    spec.collisionScale = npc.collisionScale;
    spec.autoPositionCorrection = npc.autoPositionCorrection;
    spec.autoPositionOffsetY = npc.autoPositionOffsetY;
    spec.autoPosition = npc.autoPosition;
    spec.autoPositionAnimation = "Walk";
    spec.gravityEnabled = npc.gravityEnabled;
    spec.visualRotationAxis = npc.visualRotationAxis;
    spec.visualRotationDegrees = npc.visualRotationDegrees;
    spec.visualYawDegrees = npc.yShift;
    spec.renderDistance = npc.renderDistance;
    spec.castShadows = npc.castShadows;
    spec.handBone = npc.handBone;
    spec.strangeLook = npc.strangeLook;
    spec.animationTimeMultiplier = npc.animationTimeMultiplier;
    spec.behaviorSeed = npc.behaviorSeed;
    spec.headBone = npc.headBone;
    spec.headAxis = npc.headAxis;
    // Ogre derives either the automatic walking-pose fit or the legacy mesh
    // AABB * scale * physSize. This is only a no-mesh fallback.
    spec.halfExtents = {20, 90, 20};
    impl_->services->submit(SpawnRuntimeEntity{std::move(spec)});
    npc.spawned = true;
    if (const auto half = impl_->services->runtimeNpcHalfExtents(npc.publicState.handle)) {
      // Use the fitted Bullet body, not a fixed width which rejects passages
      // that small NPCs (including tlwcao's Mezhin) can actually traverse.
      npc.navigationClearance = std::max(half->x, half->z);
      npc.bodyHalf = *half;
    }
    // Place the body on a floor immediately when one is below the authored
    // spawn. It remains a dynamic Bullet body afterward, so gravity continues
    // to handle ledges, slopes and moving NPCs.
    if (npc.gravityEnabled) {
      if (const auto settled =
              impl_->services->settleRuntimeNpc(npc.publicState.handle)) {
        npc.publicState.transform = *settled;
      }
    }
    if (npc.animated) impl_->services->submit(PlayRuntimeAnimation{
        npc.publicState.handle, npc.publicState.animation, true});
  }
  impl_->markPublicStatesDirty();
}

void NpcSystem::fixedUpdate(double seconds) {
  if (!impl_->started || impl_->unloaded) return;
  if (!std::isfinite(seconds) || seconds < 0 || seconds > 1.0)
    throw std::invalid_argument("invalid NPC fixed step");
  double updateSeconds = seconds;
  if (impl_->updateInterval > 0.0) {
    impl_->updateAccumulator += seconds;
    if (impl_->updateAccumulator + 1.0e-9 < impl_->updateInterval) return;
    updateSeconds = impl_->updateInterval;
    // The epsilon comparison above can accept a value just below the
    // interval. fmod would retain nearly a whole interval and update twice.
    impl_->updateAccumulator = std::max(0.0, impl_->updateAccumulator - updateSeconds);
  }
  impl_->services->submit(TickRuntimeNpcPhysics{updateSeconds});
  for (auto &npc : impl_->records) {
    bool newlyBlocked = false;
    if (npc.parent.empty()) {
      if (const auto physicsTransform =
              impl_->services->runtimeTransform(npc.publicState.name)) {
        // Bullet owns the body position (especially its gravity-driven Y).
        // Navigation retains ownership of the facing rotation.
        npc.publicState.transform.position = physicsTransform->position;
        if (npc.publicState.state == NpcState::Navigating && npc.requestedMove > 0) {
          const double progress = std::hypot(
              physicsTransform->position.x - npc.moveOrigin.x,
              physicsTransform->position.z - npc.moveOrigin.z);
          npc.stalledSeconds = progress < npc.requestedMove * 0.1
              ? npc.stalledSeconds + updateSeconds : 0.0;
          if (npc.stalledSeconds >= 0.5) {
            newlyBlocked = true;
            npc.publicState.state = NpcState::Blocked;
            npc.pathRetrySeconds = 0.0;
            impl_->setAnimation(npc, "Idle1");
          }
        }
      }
    }
    npc.requestedMove = 0.0;
    if (!npc.nearFired && !npc.nearScript.empty() &&
        separation(npc.publicState.transform.position,
                   impl_->services->playerPosition()) < 200.0) {
      npc.nearFired = true;
      impl_->services->submit(RunRuntimeScript{npc.nearScript});
    }
    bool attacking = false;
    if (npc.publicState.npcClass == NpcClass::Enemy && npc.aiEnabled &&
        !npc.suspended && npc.parent.empty() &&
        npc.publicState.state != NpcState::Dead &&
        !impl_->services->runtimeFacialActive(npc.publicState.handle) &&
        impl_->services->playerAttackable()) {
      npc.perceptionSeconds += updateSeconds;
      const auto player = impl_->services->playerPosition();
      const double gap = separation(npc.publicState.transform.position, player);
      const bool visible = gap <= std::max(npc.farFind, npc.attackDistance) &&
          !impl_->navigation.lineBlocked(npc.publicState.transform.position, player, false, 0.0);
      if (visible && gap <= npc.attackDistance) {
        attacking = true;
        npc.path.clear();
        npc.publicState.state = NpcState::Idle;
        const double dx = player.x - npc.publicState.transform.position.x;
        const double dz = player.z - npc.publicState.transform.position.z;
        if (std::hypot(dx, dz) > 1e-6) {
          const double yaw = std::atan2(-dx, -dz);
          npc.publicState.transform.rotation = {std::cos(yaw / 2), 0, std::sin(yaw / 2), 0};
          impl_->services->submit(SetRuntimeTransform{npc.publicState.handle, npc.publicState.transform});
        }
        double remaining = updateSeconds;
        for (int transition = 0; remaining > 1e-9 && transition < 16; ++transition) {
          if (npc.attackPhase == 0) {
            npc.attackPhase = 1; npc.phaseTime = 0;
            impl_->setAnimation(npc, "Idle1");
          }
          const double duration = npc.attackPhase == 1 ? npc.attackWindup :
              npc.attackPhase == 2 ? npc.attackDuration : npc.attackSeconds;
          const double advance = std::min(remaining, std::max(0.0, duration - npc.phaseTime));
          npc.phaseTime += advance; remaining -= advance;
          if (npc.attackPhase == 2 && !npc.strikeHit &&
              npc.phaseTime + 1e-9 >= npc.attackDuration * 0.4) {
            npc.strikeHit = true;
            impl_->services->submit(DamageRuntimePlayer{npc.attackDamage});
          }
          if (npc.phaseTime + 1e-9 < duration) break;
          npc.phaseTime = 0;
          if (npc.attackPhase == 1) {
            npc.attackPhase = 2; npc.strikeHit = false;
            impl_->setAnimation(npc, npc.attackAnimation, false);
          } else if (npc.attackPhase == 2) {
            npc.attackPhase = 3;
            npc.attackSeconds = std::max(0.1, npc.attackInterval - npc.attackWindup - npc.attackDuration);
            if (++npc.swings >= npc.burstLength) {
              npc.attackSeconds += npc.fatigueRest; npc.swings = 0;
            }
            impl_->setAnimation(npc, "Idle1");
          } else { npc.attackPhase = 0; }
        }
      } else if (visible && gap <= npc.farFind && npc.perceptionSeconds + 1e-9 >= 0.5) {
        npc.avoidPlayer = false;
        impl_->setGoal(npc, player);
      }
      if (npc.perceptionSeconds >= 0.5) npc.perceptionSeconds = std::fmod(npc.perceptionSeconds, 0.5);
    }
    if (!attacking) {
      // Leaving reach cancels a swing, but must not bypass recovery/fatigue.
      if (npc.attackPhase == 1 || npc.attackPhase == 2) {
        impl_->setAnimation(npc, "Idle1");
        npc.attackPhase = 3; npc.phaseTime = 0;
        npc.attackSeconds = npc.attackInterval;
      } else if (npc.attackPhase == 3) {
        npc.phaseTime += updateSeconds;
        if (npc.phaseTime >= npc.attackSeconds) {
          npc.attackPhase = 0; npc.phaseTime = 0;
        }
      }
    }
    if (attacking) continue;
    if (!npc.parent.empty()) {
      const auto parent = impl_->services->runtimeTransform(npc.parent);
      if (parent) {
        const physics::Vec3 offset = rotate(parent->rotation, npc.parentOffset);
        npc.publicState.transform.position = {
            parent->position.x + offset.x,
            parent->position.y + offset.y,
            parent->position.z + offset.z};
        npc.publicState.transform.rotation =
            multiply(parent->rotation, npc.parentRotation);
        impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                     npc.publicState.transform});
      }
      continue;
    }
    if (npc.publicState.state == NpcState::Blocked && !npc.suspended && !newlyBlocked) {
      npc.pathRetrySeconds += updateSeconds;
      if (npc.pathRetrySeconds + 1e-9 >= 1.0)
        impl_->setGoal(npc, npc.publicState.goal);
    }
    if (npc.publicState.state != NpcState::Navigating) continue;
    if (npc.waypoint >= npc.path.size()) {
      npc.publicState.state = NpcState::Reached;
    } else {
      const physics::Vec3 target = npc.path[npc.waypoint].position;
      if (impl_->navigation.lineBlocked(npc.publicState.transform.position, target,
                                        npc.avoidPlayer, npc.navigationClearance)) {
        npc.publicState.state = NpcState::Blocked;
        npc.pathRetrySeconds = 0.0;
        impl_->setAnimation(npc, "Idle1");
        continue;
      }
      auto &position = npc.publicState.transform.position;
      const auto beforeMovement = position;
      const double targetX = target.x - position.x;
      const double targetZ = target.z - position.z;
      const double gap = std::sqrt(targetX * targetX + targetZ * targetZ);
      const double move = npc.speed * npc.movementMultiplier * updateSeconds;
      npc.moveOrigin = position;
      double arrival = npc.waypoint + 1 == npc.path.size() &&
                       npc.stopAtDistance ? npc.stopDistance : 0.0;
      if (npc.publicState.npcClass == NpcClass::Enemy && npc.aiEnabled && !npc.avoidPlayer)
        arrival = std::min(arrival, npc.attackDistance * 0.8);
      // The original neutral NPC turns on the spot before translating. In
      // particular, the stations03 arrival script points the inspector back
      // toward the train while a four-second timer completes his turn.
      if (gap > arrival + move) {
        constexpr double pi = 3.14159265358979323846;
        constexpr double radiansPerDegree = pi / 180.0;
        const auto forward = rotate(npc.publicState.transform.rotation, {0, 0, -1});
        const double yaw = std::atan2(-forward.x, -forward.z);
        const double desired = std::atan2(-targetX, -targetZ);
        const double difference = std::remainder(desired - yaw, 2.0 * pi);
        if (std::abs(difference) > 5.0 * radiansPerDegree) {
          const double maximumTurn = npc.rotateSpeed * radiansPerDegree * updateSeconds;
          const double turned = yaw + std::clamp(difference, -maximumTurn, maximumTurn);
          npc.publicState.transform.rotation = {std::cos(turned * 0.5), 0,
                                                 std::sin(turned * 0.5), 0};
          impl_->setAnimation(npc, "Stealth");
          impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                       npc.publicState.transform});
          continue;
        }
        impl_->setAnimation(npc, "Walk");
      }
      if (gap <= arrival + move) {
        if (gap > arrival && gap > 0) {
          const double fraction = (gap - arrival) / gap;
          position = {position.x + (target.x - position.x) * fraction,
                      position.y,
                      position.z + (target.z - position.z) * fraction};
        }
        ++npc.waypoint;
        if (npc.waypoint >= npc.path.size()) npc.publicState.state = NpcState::Reached;
      } else if (gap > 0) {
        const double fraction = move / gap;
        position = {position.x + (target.x - position.x) * fraction,
                    position.y,
                    position.z + (target.z - position.z) * fraction};
      }
      const double dx = target.x - position.x;
      npc.requestedMove = std::hypot(position.x - npc.moveOrigin.x,
                                      position.z - npc.moveOrigin.z);
      const double dz = target.z - position.z;
      if (std::abs(dx) + std::abs(dz) > 1e-8) {
        const double yaw = std::atan2(-dx, -dz) * 0.5;
        npc.publicState.transform.rotation = {std::cos(yaw), 0,
                                               std::sin(yaw), 0};
      }
      if (!impl_->movementClear(npc, beforeMovement, position)) {
        position = beforeMovement;
        npc.requestedMove = 0;
        npc.publicState.state = NpcState::Blocked;
        npc.pathRetrySeconds = 0;
        impl_->setAnimation(npc, "Idle1");
        continue;
      }
      impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                   npc.publicState.transform});
    }
    if (npc.publicState.state == NpcState::Reached) {
      impl_->services->submit(RuntimeLog{"NPC '" + npc.publicState.name +
          "' reached goal=(" + std::to_string(npc.publicState.goal.x) + "," +
          std::to_string(npc.publicState.goal.y) + "," +
          std::to_string(npc.publicState.goal.z) + ")"});
      impl_->setAnimation(npc, "Idle1");
      if (!npc.goalScript.empty())
        impl_->services->submit(RunRuntimeScript{npc.goalScript});
    }
  }
  impl_->markPublicStatesDirty();
}

void NpcSystem::setUpdateInterval(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0.0 || seconds > 1.0)
    throw std::invalid_argument("invalid NPC update interval");
  impl_->updateInterval = seconds;
  impl_->updateAccumulator = 0.0;
}

void NpcSystem::dispatch(const NpcRuntimeCommand &command) {
  if (!impl_->started || impl_->unloaded)
    throw std::logic_error("NPC command outside active map");
  const auto event = npcEventFromLegacy(command.legacyEvent);
  if (!event) throw std::invalid_argument("unknown NPC event " +
                                          std::to_string(command.legacyEvent));
  auto apply = [this, &command, event](Impl::Record &npc) {
    if (npc.publicState.state == NpcState::Dead && *event != NpcEvent::Spawn) return;
    switch (*event) {
    case NpcEvent::GoTo:
      // Legacy GOTO_NPC selects the scripted walking activity independently
      // of a preceding RunTo/Alert/SetMoveActivity event.
      npc.movementMultiplier = 0.7;
      npc.avoidPlayer = true;
      impl_->setGoal(npc, parseVector(command.argument)); break;
    case NpcEvent::RunTo:
      // The player is the destination for pursuit, rather than an obstacle.
      npc.avoidPlayer = false;
      impl_->setGoal(npc, impl_->services->playerPosition()); break;
    case NpcEvent::Stop: npc.publicState.state = NpcState::Idle; npc.path.clear();
      npc.suspended = true;
      impl_->setAnimation(npc, "Idle1"); break;
    case NpcEvent::Resume:
      npc.suspended = false;
      if (npc.publicState.state == NpcState::Idle) {
        impl_->setGoal(npc, npc.publicState.goal);
      }
      break;
    case NpcEvent::Spawn: npc.publicState.state = NpcState::Idle;
      npc.publicState.health = std::max(1.0, npc.publicState.health);
      impl_->services->submit(SetRuntimeVisible{npc.publicState.handle, true});
      impl_->services->submit(SetRuntimeCollision{npc.publicState.handle, true});
      break;
    case NpcEvent::Kill: impl_->kill(npc); break;
    case NpcEvent::SetAnimation:
      npc.publicState.state = NpcState::Idle;
      npc.path.clear();
      npc.suspended = true;
      impl_->setAnimation(npc, command.argument);
      break;
    case NpcEvent::TransitAnimation:
      impl_->setAnimation(npc, command.argument); break;
    case NpcEvent::Alert: npc.movementMultiplier = 2.0; break;
    case NpcEvent::SetAi:
      npc.aiEnabled = command.argument != "0" && command.argument != "false";
      if (!npc.aiEnabled) {
        npc.path.clear();
        npc.publicState.state = NpcState::Idle;
        impl_->setAnimation(npc, "Idle1");
      }
      break;
    case NpcEvent::Fear:
    case NpcEvent::Crazy: npc.movementMultiplier = 0.3; break;
    case NpcEvent::SetMoveActivity: {
      std::size_t used{};
      const double value = std::stod(command.argument, &used);
      if (used != command.argument.size() || !std::isfinite(value) || value < 0)
        throw std::invalid_argument("invalid NPC movement activity");
      npc.movementMultiplier = value;
      break;
    }
    case NpcEvent::ToggleGravity:
      npc.gravityEnabled = !npc.gravityEnabled;
      impl_->services->submit(SetRuntimeNpcGravity{
          npc.publicState.handle, npc.gravityEnabled && npc.parent.empty()});
      break;
    case NpcEvent::SetGravity:
      npc.gravityEnabled = command.argument != "0" &&
                           command.argument != "false";
      impl_->services->submit(SetRuntimeNpcGravity{
          npc.publicState.handle, npc.gravityEnabled && npc.parent.empty()});
      break;
    case NpcEvent::Teleport: npc.publicState.transform.position = parseVector(command.argument);
      impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                   npc.publicState.transform}); break;
    case NpcEvent::SetGoalScript: npc.goalScript = command.argument; break;
    case NpcEvent::SetUseScript: npc.useScript = command.argument; break;
    case NpcEvent::SetParent: {
      const auto parent = impl_->services->runtimeTransform(command.argument);
      if (!parent) {
        impl_->services->submit(RuntimeLog{"warning: NPC '" + npc.publicState.name +
          "' cannot attach to missing parent '" + command.argument + "'"});
        break;
      }
      npc.parent = command.argument;
      const physics::Vec3 delta{
          npc.publicState.transform.position.x - parent->position.x,
          npc.publicState.transform.position.y - parent->position.y,
          npc.publicState.transform.position.z - parent->position.z};
      npc.parentOffset = rotate(inverse(parent->rotation), delta);
      npc.parentRotation = multiply(inverse(parent->rotation),
                                    npc.publicState.transform.rotation);
      impl_->services->submit(
          SetRuntimeNpcGravity{npc.publicState.handle, false});
      break;
    }
    case NpcEvent::ResetParent:
      npc.parent.clear();
      impl_->services->submit(SetRuntimeNpcGravity{
          npc.publicState.handle, npc.gravityEnabled});
      break;
    case NpcEvent::TeleportParent: {
      if (npc.parent.empty())
        throw std::invalid_argument("NPC has no parent for relative teleport");
      const auto parent = impl_->services->runtimeTransform(npc.parent);
      if (!parent) throw std::invalid_argument("NPC parent is missing");
      const physics::Vec3 local = parseVector(command.argument);
      const physics::Vec3 parentScale =
          impl_->services->runtimeScale(npc.parent);
      // Ogre scene-node children inherit the parent's scale. The legacy NPC
      // callback stored this scaled relative position; omitting it displaced
      // station-train passengers by roughly 90-100 authored units.
      npc.parentOffset = {local.x * parentScale.x,
                          local.y * parentScale.y,
                          local.z * parentScale.z};
      const auto offset = rotate(parent->rotation, npc.parentOffset);
      npc.publicState.transform.position = {
          parent->position.x + offset.x, parent->position.y + offset.y,
          parent->position.z + offset.z};
      impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                   npc.publicState.transform});
      break;
    }
    case NpcEvent::RotateOverride:
      npc.publicState.transform.rotation = parseQuaternion(command.argument);
      impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                   npc.publicState.transform});
      break;
    case NpcEvent::AttachPhysicsObject:
    case NpcEvent::AttachPhysicsObject2:
    case NpcEvent::DetachPhysicsObject:
    case NpcEvent::DetachPhysicsObject2:
      impl_->services->submit(SetNpcAttachment{
          npc.publicState.handle, command.argument, npc.handBone,
          *event == NpcEvent::AttachPhysicsObject ||
          *event == NpcEvent::AttachPhysicsObject2});
      break;
    case NpcEvent::FacialActivity:
      impl_->services->submit(PlayRuntimeFacial{npc.publicState.handle,
        command.argument, npc.publicState.transform.position}); break;
    case NpcEvent::ToggleFlashlight:
      npc.flashlight = !npc.flashlight;
      impl_->services->submit(SetNpcFlashlight{npc.publicState.handle, npc.flashlight});
      impl_->services->submit(PlayRuntimeEffect{"run3/sounds/flash01.wav",
          npc.publicState.transform.position, 2.0F, false});
      break;
    default: throw std::invalid_argument("NPC event " +
                std::to_string(command.legacyEvent) + " is not implemented for '" +
                npc.publicState.name + "'");
    }
  };
  if (command.broadcast) {
    for (auto &npc : impl_->records) apply(npc);
  } else if (auto *npc = impl_->find(command.name)) {
    apply(*npc);
  } else {
    impl_->services->submit(RuntimeLog{"warning: missing NPC '" + command.name +
                                      "' for event " +
                                      std::to_string(command.legacyEvent)});
  }
  impl_->markPublicStatesDirty();
}

bool NpcSystem::damage(EntityHandle handle, double amount, bool headshot) {
  if (!impl_->registry->valid(handle) || amount < 0 || !std::isfinite(amount)) return false;
  auto *npc = impl_->find(handle);
  if (!npc || npc->publicState.state == NpcState::Dead) return false;
  npc->publicState.health -= amount;
  if (headshot && npc->headshotEnabled)
    impl_->services->submit(RuntimeLog{"NPC headshot: '" +
                                      npc->publicState.name + "'"});
  if (npc->publicState.health <= 0) impl_->kill(*npc);
  impl_->markPublicStatesDirty();
  return true;
}
bool NpcSystem::damage(EntityHandle handle, double amount,
                       physics::Vec3 hitPosition) {
  auto *npc = impl_->find(handle);
  if (!npc) return false;
  return damage(handle, amount, npc->headshotEnabled &&
      hitPosition.y - npc->publicState.transform.position.y >
          npc->headshotDistance);
}
bool NpcSystem::use(EntityHandle handle) {
  if (!impl_->registry->valid(handle)) return false;
  auto *npc = impl_->find(handle);
  if (!npc || npc->publicState.state == NpcState::Dead || npc->useScript.empty()) return false;
  impl_->services->submit(RunRuntimeScript{npc->useScript});
  return true;
}
bool NpcSystem::destroy(std::string_view name) {
  const auto found = std::find_if(impl_->records.begin(), impl_->records.end(),
      [name](const Impl::Record &record) {
        return record.publicState.name == name;
      });
  if (found == impl_->records.end()) return false;
  const std::size_t index = static_cast<std::size_t>(found - impl_->records.begin());
  if (found->spawned)
    impl_->services->submit(DestroyRuntimeEntity{found->publicState.handle});
  impl_->registry->destroy(found->publicState.handle);
  impl_->records.erase(found);
  impl_->scales.erase(impl_->scales.begin() + static_cast<std::ptrdiff_t>(index));
  impl_->markPublicStatesDirty();
  return true;
}
void NpcSystem::unload() {
  if (!impl_ || impl_->unloaded) return;
  impl_->unloaded = true;
  for (auto it = impl_->records.rbegin(); it != impl_->records.rend(); ++it) {
    if (it->spawned) impl_->services->submit(DestroyRuntimeEntity{it->publicState.handle});
  }
  impl_->records.clear();
  impl_->scales.clear();
  impl_->navigationNodes.clear();
  impl_->markPublicStatesDirty();
}
std::optional<NpcSnapshot> NpcSystem::state(std::string_view name) const {
  const auto *npc = impl_->find(name);
  if (npc == nullptr) return std::nullopt;
  NpcSnapshot snapshot = npc->publicState;
  snapshot.parent = npc->parent;
  snapshot.gravityEnabled = npc->gravityEnabled;
  return snapshot;
}
const std::vector<NpcSnapshot> &NpcSystem::states() const {
  impl_->refreshPublicStates();
  return impl_->publicStates;
}
std::size_t NpcSystem::size() const noexcept { return impl_->records.size(); }
const std::vector<air3::PathNode> &NpcSystem::navigationNodes() const noexcept {
  return impl_->navigationNodes;
}

std::string NpcSystem::serializeState() const {
  std::ostringstream output;
  output.imbue(std::locale::classic());
  output << std::setprecision(17);
  output << "RUN3_NPC_STATE 3\n" << impl_->records.size() << '\n';
  for (const auto &npc : impl_->records) {
    output << std::quoted(npc.publicState.name) << ' '
           << static_cast<int>(npc.publicState.state) << ' '
           << npc.publicState.transform.position.x << ' '
           << npc.publicState.transform.position.y << ' '
           << npc.publicState.transform.position.z << ' '
           << npc.publicState.transform.rotation.w << ' '
           << npc.publicState.transform.rotation.x << ' '
           << npc.publicState.transform.rotation.y << ' '
           << npc.publicState.transform.rotation.z << ' '
           << npc.publicState.goal.x << ' ' << npc.publicState.goal.y << ' '
           << npc.publicState.goal.z << ' ' << npc.publicState.health << ' '
           << std::quoted(npc.publicState.animation) << ' '
           << std::quoted(npc.parent) << ' ' << npc.gravityEnabled << ' '
           << npc.flashlight << ' ' << npc.attackPhase << ' ' << npc.phaseTime << ' '
           << npc.swings << ' ' << npc.attackSeconds << ' ' << npc.strikeHit << ' '
           << npc.aiEnabled << '\n';
  }
  return output.str();
}

void NpcSystem::restoreSerializedState(std::string_view state) {
  if (!impl_->started || impl_->unloaded)
    throw std::logic_error("NPC restore requires an active map");
  std::istringstream input{std::string(state)};
  input.imbue(std::locale::classic());
  std::string magic;
  int version{};
  std::size_t count{};
  if (!(input >> magic >> version >> count) || magic != "RUN3_NPC_STATE" ||
      (version < 1 || version > 3) || count != impl_->records.size())
    throw std::invalid_argument("NPC save does not match loaded map");
  for (auto &npc : impl_->records) {
    std::string name, animation, parent;
    int stateValue{};
    if (!(input >> std::quoted(name) >> stateValue >>
          npc.publicState.transform.position.x >>
          npc.publicState.transform.position.y >>
          npc.publicState.transform.position.z >>
          npc.publicState.transform.rotation.w >>
          npc.publicState.transform.rotation.x >>
          npc.publicState.transform.rotation.y >>
          npc.publicState.transform.rotation.z >> npc.publicState.goal.x >>
          npc.publicState.goal.y >> npc.publicState.goal.z >>
          npc.publicState.health >> std::quoted(animation) >>
          std::quoted(parent) >> npc.gravityEnabled) ||
        name != npc.publicState.name || stateValue < 0 ||
        stateValue > static_cast<int>(NpcState::Dead))
      throw std::invalid_argument("invalid NPC save record");
    npc.publicState.state = static_cast<NpcState>(stateValue);
    npc.pathRetrySeconds = npc.stalledSeconds = npc.requestedMove = 0.0;
    npc.flashlight = false;
    if (version >= 2 && !(input >> npc.flashlight))
      throw std::invalid_argument("invalid NPC flashlight state");
    npc.attackPhase = 0; npc.phaseTime = 0; npc.swings = 0;
    if (version >= 3 && (!(input >> npc.attackPhase >> npc.phaseTime >> npc.swings >>
        npc.attackSeconds >> npc.strikeHit >> npc.aiEnabled) || npc.attackPhase < 0 ||
        npc.attackPhase > 3 || !std::isfinite(npc.phaseTime) || npc.phaseTime < 0 ||
        !std::isfinite(npc.attackSeconds) || npc.attackSeconds < 0 || npc.swings < 0))
      throw std::invalid_argument("invalid NPC combat state");
    impl_->services->submit(SetNpcFlashlight{npc.publicState.handle,
        npc.flashlight && npc.publicState.state != NpcState::Dead});
    npc.publicState.animation = std::move(animation);
    npc.parent = std::move(parent);
    impl_->services->submit(SetRuntimeTransform{npc.publicState.handle,
                                                npc.publicState.transform});
    impl_->services->submit(SetRuntimeNpcGravity{
        npc.publicState.handle, npc.gravityEnabled && npc.parent.empty()});
    const bool alive = npc.publicState.state != NpcState::Dead;
    impl_->services->submit(SetRuntimeVisible{npc.publicState.handle, alive});
    impl_->services->submit(SetRuntimeCollision{npc.publicState.handle, alive});
    if (!npc.publicState.animation.empty())
      impl_->services->submit(PlayRuntimeAnimation{
          npc.publicState.handle, npc.publicState.animation, npc.attackPhase != 2});
  }
  impl_->markPublicStatesDirty();
}

} // namespace run3::gameplay
