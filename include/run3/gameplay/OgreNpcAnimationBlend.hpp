#pragma once
#include <OgreAnimationState.h>
#include <algorithm>
#include <vector>

namespace run3::gameplay::detail {
class NpcAnimationBlend {
public:
  void start(Ogre::AnimationStateSet &states, Ogre::AnimationState &target,
             bool loop, double duration = 0.2) {
    sources_.clear();
    for (const auto &item : states.getAnimationStates()) {
      auto *state = item.second;
      if (state->getAnimationName().rfind("Run3/Facial/", 0) == 0) continue;
      if (state->getEnabled()) sources_.push_back({state, state->getWeight()});
    }
    const bool alreadyPlaying = target_ == &target && target.getEnabled() && loop;
    target_ = &target;
    target.setLoop(loop);
    if (!alreadyPlaying) target.setTimePosition(0);
    target.setEnabled(true);
    targetStart_ = sources_.empty() ? 1 : 0;
    for (const auto &source : sources_)
      if (source.state == &target) targetStart_ = source.weight;
    target.setWeight(static_cast<Ogre::Real>(targetStart_));
    elapsed_ = 0;
    duration_ = std::max(0.001, duration);
  }
  void advance(double seconds) {
    if (!target_) return;
    elapsed_ += std::max(0.0, seconds);
    const double t = std::clamp(elapsed_ / duration_, 0.0, 1.0);
    for (const auto &source : sources_) {
      if (source.state == target_) continue;
      source.state->setWeight(static_cast<Ogre::Real>(source.weight * (1 - t)));
      if (t >= 1) source.state->setEnabled(false);
    }
    target_->setWeight(static_cast<Ogre::Real>(targetStart_ + (1 - targetStart_) * t));
    if (t >= 1) sources_.clear();
  }
private:
  struct Source { Ogre::AnimationState *state; double weight; };
  std::vector<Source> sources_;
  Ogre::AnimationState *target_{};
  double elapsed_{}, duration_{0.2}, targetStart_{};
};
}
