#pragma once

#include <OgreMaterial.h>
#include <OgreMaterialManager.h>
#include <OgreShaderGenerator.h>
#include <OgrePass.h>
#include <OgreTechnique.h>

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

// Ogre's shared caster pass copies alpha texture state from map materials.
// It must drop both that source state and RTSS's generated copy before the
// map group is destroyed and its material/texture names are reused.
inline void retireShadowCasterMaterial(Ogre::Material &material) {
  if (auto *generator = Ogre::RTShader::ShaderGenerator::getSingletonPtr())
    generator->removeAllShaderBasedTechniques(material);
  auto *pass = material.getTechnique(0)->getPass(0);
  pass->removeAllTextureUnitStates();
  pass->setSceneBlending(Ogre::SBT_REPLACE);
  pass->setAlphaRejectSettings(Ogre::CMPF_ALWAYS_PASS, 0);
  material.setTransparencyCastsShadows(false);
}

} // namespace run3::rendering
