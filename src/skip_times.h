// Every time a Skip reports, to move them together. Header only.
#ifndef TTS_SRC_SKIP_TIMES_H_
#define TTS_SRC_SKIP_TIMES_H_

#include "tts/tts.h"

#include <vector>

namespace tts::internal {

inline std::vector<double*> SkipTimes(Skip* skip) {
    return {&skip->start,       &skip->end,         &skip->pause_before_start, &skip->pause_before_end,
            &skip->hesitation_start, &skip->hesitation_end, &skip->pause_start, &skip->pause_end,
            &skip->filler_start, &skip->filler_end};
}

}  // namespace tts::internal

#endif  // TTS_SRC_SKIP_TIMES_H_
