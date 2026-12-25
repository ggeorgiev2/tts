// Speech with its <skip>s: the hesitation, the pauses and the filler (the rules are in skip_tags.h).
#ifndef TTS_SRC_SKIPPED_SPEECH_H_
#define TTS_SRC_SKIPPED_SPEECH_H_

#include "speaker.h"
#include "tts/tts.h"

#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace tts::internal {

class SkipSpeaker {
   public:
    explicit SkipSpeaker(Speaker& speaker) : speaker_(speaker) {}

    /// One voice's text, its skips already placed (PlaceSkips). `reading`: see SpeakMarked.
    Speech Say(std::string_view text, const SpeakOptions& options, double* reading = nullptr);

   private:
    /// One repetition of a filler in this voice: the voice says three, alone, and the sounding part
    /// is divided by three. Kept per voice, word and speed.
    double RepetitionSeconds(const std::string& word, const SpeakOptions& options);

    Speaker& speaker_;
    std::mutex mutex_;
    std::map<std::string, double> repetition_seconds_;
};

}  // namespace tts::internal

#endif  // TTS_SRC_SKIPPED_SPEECH_H_
