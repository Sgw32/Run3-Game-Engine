#pragma once

#include <run3/app/AppPaths.hpp>
#include <filesystem>
#include <string>

namespace run3::gameplay {

struct CreditsRoll {
  std::string overlayName;
  std::string caption;
  double speed{}; // viewport heights per second
  double height{};
  double top{};
  bool finished{};
  void advance(double seconds);
};

CreditsRoll loadCredits(const AppPaths &paths, const std::filesystem::path &config);

} // namespace run3::gameplay
