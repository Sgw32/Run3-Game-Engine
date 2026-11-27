#include <run3/gameplay/Credits.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>

namespace run3::gameplay {
namespace {
std::string trim(const std::string &s) {
  const auto first = s.find_first_not_of(" \t\r\n");
  return first == std::string::npos ? "" :
      s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}
double number(const std::map<std::string, std::string> &settings,
              const std::string &name, double fallback) {
  const auto found = settings.find(name);
  if (found == settings.end()) return fallback;
  std::size_t used{};
  const auto value = std::stod(found->second, &used);
  if (used != found->second.size() || !std::isfinite(value))
    throw std::runtime_error("invalid credits setting: " + name);
  return value;
}
}

CreditsRoll loadCredits(const AppPaths &paths, const std::filesystem::path &config) {
  std::ifstream input(paths.contentPath(config));
  if (!input) throw std::runtime_error("missing credits config: " + config.string());
  std::map<std::string, std::string> settings;
  for (std::string line; std::getline(input, line);) {
    const auto separator = line.find_first_of(":=");
    if (separator != std::string::npos)
      settings[trim(line.substr(0, separator))] = trim(line.substr(separator + 1));
  }
  CreditsRoll result;
  result.overlayName = settings.at("OverlayName");
  const double speed = number(settings, "Speed", 10);
  if (speed <= 0) throw std::runtime_error("credits Speed must be positive");
  result.speed = speed * 2.66 / 1024.0;
  std::ifstream data(paths.contentPath(settings.at("FileName")));
  if (!data) throw std::runtime_error("missing credits text: " + settings.at("FileName"));
  std::size_t lines{};
  for (std::string line; std::getline(data, line);) {
    line = trim(line);
    if (line.empty() || line.front() == '#' || line.rfind("//", 0) == 0) continue;
    const auto separator = line.find_first_of(":=");
    // Repeated Str keys and empty Str rows are intentional vertical spacing.
    result.caption += '\n';
    if (separator != std::string::npos)
      result.caption += trim(line.substr(separator + 1));
    ++lines;
  }
  result.height = std::max(0.04, (lines + 1) * 0.04 + number(settings, "Delta", 0) / 1024.0);
  return result;
}

void CreditsRoll::advance(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0)
    throw std::invalid_argument("invalid credits update duration");
  if (finished) return;
  top -= seconds * speed;
  finished = top + height <= 0;
}
} // namespace run3::gameplay
