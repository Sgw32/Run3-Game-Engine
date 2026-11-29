#pragma once

#include <OgreOverlay.h>
#include <OgreOverlayContainer.h>
#include <OgreOverlayManager.h>
#include <vector>

namespace run3::rendering {

// OverlayManager::destroy only removes the overlay, not its elements. Those
// elements hold material/font references and must retire before map resources.
inline void destroyOverlayTree(Ogre::Overlay &overlay) {
  auto &manager = Ogre::OverlayManager::getSingleton();
  std::vector<Ogre::OverlayElement *> elements;
  const auto collect = [&](const auto &self, Ogre::OverlayElement *element) -> void {
    if (element->isContainer())
      for (const auto &[name, child] :
           static_cast<Ogre::OverlayContainer *>(element)->getChildren()) {
        static_cast<void>(name);
        self(self, child);
      }
    elements.push_back(element);
  };
  for (auto *container : overlay.get2DElements()) collect(collect, container);
  overlay.hide();
  manager.destroy(&overlay);
  for (auto *element : elements) manager.destroyOverlayElement(element);
}

} // namespace run3::rendering
