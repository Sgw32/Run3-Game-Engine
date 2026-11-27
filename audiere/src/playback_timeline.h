#ifndef AUDIERE_PLAYBACK_TIMELINE_H
#define AUDIERE_PLAYBACK_TIMELINE_H

#include <algorithm>
#include <cmath>
#include <deque>
#include "types.h"

namespace audiere {
// Maps hardware output frames back to the source frames in each queued block.
// Each block records its own pitch/seek/loop state: a change must not alter
// the cursor of older audio which is still waiting in the device queue.
class PlaybackTimeline {
  struct Block {
    u64 output;
    int frames;
    double source, step;
    int length;
    bool repeat;
  };
  std::deque<Block> blocks;
public:
  void queue(u64 output, int frames, double source, double step,
             int length, bool repeat) {
    blocks.push_back({output, frames, source, step, length, repeat});
    while (blocks.size() > 512) blocks.pop_front();
  }
  bool empty() const { return blocks.empty(); }
  int position(u64 output) {
    while (blocks.size() > 1 && blocks[1].output <= output) blocks.pop_front();
    const Block &block = blocks.front();
    const auto elapsed = output > block.output ?
        std::min<u64>(output - block.output, block.frames) : 0;
    double source = block.source + elapsed * block.step;
    if (block.length > 0) {
      if (block.repeat) source = std::fmod(source, static_cast<double>(block.length));
      else source = std::min(source, static_cast<double>(block.length));
    }
    return static_cast<int>(std::max(0.0, source));
  }
};
}
#endif
