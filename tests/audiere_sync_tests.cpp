#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <device_mixer.h>
#include <array>
#include <vector>

namespace {
class OutputClockDevice final : public audiere::MixerDevice {
public:
  OutputClockDevice() : MixerDevice(44100) {}
  audiere::s64 played{};
  const char *ADR_CALL getName() override { return "output-clock-test"; }
  void ADR_CALL update() override {}
  audiere::s64 getPlaybackFrame() override { return played; }
  void mix(unsigned blocks) {
    std::array<audiere::s16, 2000> buffer{};
    for (unsigned i = 0; i < blocks; ++i) read(1000, buffer.data());
  }
};
}

TEST_CASE("Audiere music cursor follows audible blocks across pitch and seek",
          "[audio][sync]") {
  audiere::RefPtr<OutputClockDevice> device = new OutputClockDevice;
  std::vector<audiere::s16> samples(44100 * 10 * 2, 0);
  audiere::OutputStreamPtr stream = device->openBuffer(samples.data(), 44100 * 10,
      2, 44100, audiere::SF_S16);
  REQUIRE(stream);
  stream->play();
  device->mix(16); // WinMM's actual queue size: ~363 ms decoded ahead.
  CHECK(stream->getPosition() == 0);
  device->played = 4410;
  // DUMB's interpolation filter can shift a block boundary by two samples.
  CHECK(stream->getPosition() == Catch::Approx(4410).margin(3));
  stream->setPitchShift(2);
  device->mix(8);
  device->played = 20000;
  CHECK(stream->getPosition() == Catch::Approx(24000).margin(3));
  stream->setPosition(100000);
  device->mix(1);
  device->played = 23500; // queued pre-seek audio is still being heard
  CHECK(stream->getPosition() == Catch::Approx(31000).margin(3));
  device->played = 24500;
  CHECK(stream->getPosition() == Catch::Approx(101000).margin(3));
}

TEST_CASE("Audible timeline handles pre-roll silence loops and final blocks",
          "[audio][sync]") {
  audiere::PlaybackTimeline timeline;
  timeline.queue(16000, 1000, 0, 1, 2000, false);
  CHECK(timeline.position(15000) == 0);
  CHECK(timeline.position(16500) == 500);
  timeline.queue(17000, 1000, 1000, 1, 2000, false);
  CHECK(timeline.position(19000) == 2000); // EOF never jumps to decoder reset zero
  audiere::PlaybackTimeline loop;
  loop.queue(0, 1000, 900, 1, 1000, true);
  CHECK(loop.position(500) == 400);
}
