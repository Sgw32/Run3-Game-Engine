#pragma once

#include <OgreLog.h>
#include <OgreLogManager.h>

namespace run3::rendering {

// Suppress successful texture uploads, keeping missing textures, decoding
// failures, warnings and shader errors in the game log.
class OgreLogNoiseFilter final : public Ogre::LogListener {
public:
  OgreLogNoiseFilter() : log_(Ogre::LogManager::getSingleton().getDefaultLog()) {
    if (log_) log_->addListener(this);
  }
  ~OgreLogNoiseFilter() override {
    auto *manager = Ogre::LogManager::getSingletonPtr();
    if (manager && manager->getDefaultLog() == log_ && log_)
      log_->removeListener(this);
  }
  void messageLogged(const Ogre::String &message, Ogre::LogMessageLevel level,
                     bool, const Ogre::String &, bool &skip) override {
    if (level < Ogre::LML_WARNING && message.rfind("Texture '", 0) == 0 &&
        message.find("': Loading ") != Ogre::String::npos)
      skip = true;
  }
private:
  Ogre::Log *log_{};
};
}
