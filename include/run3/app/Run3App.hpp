#pragma once

#include <run3/app/AppPaths.hpp>
#include <run3/app/Configuration.hpp>
#include <run3/app/EngineClock.hpp>
#include <run3/audio/Audio.hpp>
#include <run3/audio/MapAudio.hpp>
#include <run3/input/Input.hpp>
#include <run3/input/InputBindings.hpp>
#include <run3/input/OgreBitesInputAdapter.hpp>
#include <run3/gameplay/PlayerController.hpp>
#include <run3/gameplay/SequenceRuntime.hpp>
#include <run3/gameplay/SemiInfiniteWorld.hpp>
#include <run3/gameplay/NpcSystem.hpp>
#include <run3/gameplay/StaticMap.hpp>
#include <run3/physics/PhysicsQuery.hpp>
#include <run3/rendering/OgreLighting.hpp>

#include <OgreApplicationContext.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Ogre {
class Camera;
class ManualObject;
class LogListener;
class RenderWindow;
class SceneManager;
class SceneManagerFactory;
class SceneNode;
} // namespace Ogre

namespace run3 {

namespace ui {
class IUiSystem;
struct MenuAction;
}

namespace gameplay {
class OgreSequenceServices;
}

struct Run3AppOptions {
  AppPaths paths;
  std::string renderer;
  std::string audioBackend{"auto"};
  std::uint64_t frameLimit{};
  bool explicitContentRoot{};
  bool validateContent{};
  std::filesystem::path manifestPath;
  std::filesystem::path reportPath;
  std::filesystem::path renderFixture;
  std::string mapName;
  std::string mapQuality{"low"};
  std::string textureQuality{"low"};
  std::string modelQuality{"medium"};
  std::string resourceProfile{"resources_low_low.cfg"};
  double playerHeightCm{180.0};
  gameplay::PlayerConfig player;
  double verticalFovDegrees{75.0};
  std::uint32_t windowWidth{1280};
  std::uint32_t windowHeight{720};
  double renderHz{};
  bool fullscreen{};
  bool startNoclip{};
  bool physicsDebug{};
  bool devMode{};
  bool introEnabled{};
  float uiScale{1.0F};
  double mouseSensitivity{1.0};
  InputBindings inputBindings;
  std::string newGameMap{"tlwintro"};
  rendering::LightingSettings lighting;
  bool lightingLab{};
  bool glowLab{};
  bool glowLabNoEffect{};
  bool lightingCapture{};
  bool lightingReload{};
  bool lightingResize{};
};

Run3AppOptions loadRun3AppOptions(int argc, char **argv,
                                 bool validationByDefault = false);
void printRun3AppUsage();

class Run3App final : public OgreBites::ApplicationContext {
public:
  explicit Run3App(Run3AppOptions options);
  ~Run3App() override;
  int run();

  void createRoot() override;
  bool oneTimeConfig() override;
  void locateResources() override;
  void setup() override;
  bool frameStarted(const Ogre::FrameEvent &) override { return true; }
  void windowResized(Ogre::RenderWindow *window) override;
  bool windowClosing(Ogre::RenderWindow *window) override;
  void windowClosed(Ogre::RenderWindow *window) override;
  void windowFocusChange(Ogre::RenderWindow *window) override;

private:
  void updateAspectRatio();
  void setGameplayMouseCapture(bool enabled);
  void handleInput(const std::vector<InputEvent> &events);
  void captureScreenshot();
  void cycleDebugOverlay();
  void updateDebugOverlay();
  void initialisePhysicsDebugDraw();
  void updatePhysicsDebugDraw();
  void loadMap(const std::string &mapName, bool runOnExit = true);
  void unloadMap(bool runOnExit);
  void requestMapChange(std::string mapName);
  bool applyPendingMapChange();
  void requestQuit();
  void handleMenuAction(const ui::MenuAction &action);
  void refreshMouseCapture();
  void setLegacyNoclip(bool enabled);
  void executeConsoleCommand(std::string command);
  void registerConsoleCommands();
  void consoleLine(std::string line);

  Run3AppOptions options_;
  EventQueueInput input_;
  OgreBitesInputAdapter inputAdapter_;
  EngineClock clock_;
  std::unique_ptr<Ogre::LogListener> logNoiseFilter_;
  std::unique_ptr<Ogre::SceneManagerFactory> sceneManagerFactory_;
  Ogre::SceneManager *sceneManager_{};
  Ogre::SceneNode *cubeNode_{};
  Ogre::SceneNode *cameraNode_{};
  Ogre::Camera *camera_{};
  Ogre::ManualObject *physicsDebugObject_{};
  Ogre::SceneNode *physicsDebugNode_{};
  std::unique_ptr<physics::PhysicsWorld> physicsWorld_;
  std::unique_ptr<gameplay::StaticMap> staticMap_;
  std::unique_ptr<gameplay::SemiInfiniteWorld> semiInfiniteWorld_;
  std::unique_ptr<gameplay::PlayerController> player_;
  std::unique_ptr<gameplay::OgreSequenceServices> sequenceServices_;
  std::shared_ptr<scripting::NumericRegisters> numericRegisters_{
      std::make_shared<scripting::NumericRegisters>()};
  std::unique_ptr<gameplay::SequenceRuntime> sequenceRuntime_;
  std::unique_ptr<physics::WorldPhysicsQuery> npcPhysicsQuery_;
  std::unique_ptr<gameplay::NpcSystem> npcSystem_;
  std::unique_ptr<audio::IAudioEngine> audioEngine_;
  std::unique_ptr<audio::MapAudioRuntime> mapAudio_;
  std::unique_ptr<ui::IUiSystem> ui_;
  std::unique_ptr<rendering::OgreLighting> lighting_;
  double yawRadians_{};
  double pitchRadians_{};
  bool physicsDebug_{};
  bool gameplayMouseCapture_{};
  bool legacyNoclip_{};
  bool godMode_{};
  double lastPlayerHealth_{100.0};
  bool consoleToggleTextPending_{};
  physics::Vec3 detachedCameraPosition_{};
  std::uint64_t renderedFrames_{};
  std::optional<std::uint64_t> mapMusicStartFrame_;
  std::uint64_t simulatedSteps_{};
  bool quitRequested_{};
  bool validationFailed_{};
  unsigned debugOverlayPage_{};
  std::optional<std::string> pendingMapChange_;
  using ConsoleCommand =
      std::function<void(const std::vector<std::string> &)>;
  std::unordered_map<std::string, ConsoleCommand> consoleCommands_;
};

} // namespace run3
