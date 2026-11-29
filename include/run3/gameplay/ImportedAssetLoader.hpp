#pragma once
#include <run3/app/AppPaths.hpp>
#include <run3/rendering/Lighting.hpp>
#include <OgreMesh.h>
#include <memory>

namespace run3::gameplay {
class ImportedAssetLoader {
public:
  ImportedAssetLoader(const AppPaths &paths, std::string group,
                      rendering::LightingSettings lighting);
  ~ImportedAssetLoader();
  Ogre::MeshPtr load(const std::string &source);
  bool ownsMaterial(const std::string &name) const;
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
