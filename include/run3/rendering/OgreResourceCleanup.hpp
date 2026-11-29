#pragma once

#include <OgreMaterial.h>
#include <OgreMaterialManager.h>
#include <OgreShaderGenerator.h>

#include <vector>

namespace run3::rendering {

// Resource-group destruction does not individually notify RTSS about every
// material. Remove its name/group mappings before those names can be reused.
inline void retireResourceGroupShaders(const Ogre::String &group) {
  auto *generator = Ogre::RTShader::ShaderGenerator::getSingletonPtr();
  if (generator == nullptr) return;
  auto iterator = Ogre::MaterialManager::getSingleton().getResourceIterator();
  std::vector<Ogre::MaterialPtr> materials;
  while (iterator.hasMoreElements()) {
    auto resource = iterator.getNext();
    if (resource->getGroup() == group)
      materials.push_back(Ogre::static_pointer_cast<Ogre::Material>(resource));
  }
  for (const auto &material : materials)
    generator->removeAllShaderBasedTechniques(*material);
}

} // namespace run3::rendering
