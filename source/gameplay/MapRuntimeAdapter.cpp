#include <run3/gameplay/MapRuntimeAdapter.hpp>
#include <cmath>
#include <stdexcept>

namespace run3::gameplay {
namespace {

void collect(const content::AuthoredElement &element, bool insideNode,
             std::vector<const content::AuthoredElement *> &result) {
  if (element.tag == "integratedSequence") {
    return;
  }
  if (element.tag == "nodev") {
    return;
  }
  if (element.tag == "node") {
    insideNode = true;
  }
  if (insideNode && isMapRenderableTag(element.tag)) {
    result.push_back(&element);
    return;
  }
  for (const content::AuthoredElement &child : element.children) {
    collect(child, insideNode, result);
  }
}

} // namespace

bool isMapRenderableTag(const std::string_view tag) noexcept {
  return tag == "entity" || tag == "nocollide" || tag == "phys" ||
         tag == "breakable" || tag == "pblock" || tag == "blockbox";
}

std::vector<const content::AuthoredElement *>
activeMapRenderables(const content::MapDefinition &definition) {
  std::vector<const content::AuthoredElement *> result;
  collect(definition.scene, false, result);
  return result;
}

std::vector<const content::AuthoredElement *>
mapSubmeshOverrides(const content::MapDefinition &definition,
                    const content::AuthoredElement &entity) {
  std::vector<const content::AuthoredElement *> result;
  const auto *enabled = definition.scene.attribute("processSubmeshes");
  if (enabled == nullptr || (*enabled != "true" && *enabled != "1")) return result;
  for (const auto &child : entity.children)
    if (child.tag == "subentity" || child.tag == "subnocollide")
      result.push_back(&child);
  return result;
}

MapCameraClips mapCameraClips(const content::MapDefinition &definition) {
  MapCameraClips clips;
  const auto number = [](const content::AuthoredElement &element,
                         const char *key, double fallback) {
    const auto *value = element.attribute(key);
    return value == nullptr ? fallback : std::stod(*value);
  };
  // DotScene::processEnvironment applies clipping before its farClip override.
  if (const auto *environment = definition.scene.firstChild("environment")) {
    if (const auto *clipping = environment->firstChild("clipping")) {
      clips.nearDistance = number(*clipping, "near", 10.0);
      clips.farDistance = number(*clipping, "far", 10000.0);
    }
    if (const auto *far = environment->firstChild("farClip"))
      clips.farDistance = number(*far, "dist", 100000.0);
  }
  if (!std::isfinite(clips.nearDistance) || clips.nearDistance <= 0 ||
      !std::isfinite(clips.farDistance) ||
      (clips.farDistance != 0 && clips.farDistance <= clips.nearDistance))
    throw std::runtime_error("map camera clipping distances are invalid");
  return clips;
}

} // namespace run3::gameplay
