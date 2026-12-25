// tts check: was every word of the text said? Speech recognition (the stt library) hears the
// audio, and every word the engine was given must be matched by what was heard.
//
// The comparison itself is stt's (stt::CheckAudio, see its README for the rules). What is added
// here is what only a speech engine knows: its own word times, so that an unheard word is heard
// again alone at the moment it was spoken, and its markup, so that a word given as phonemes
// ("[Xinhua](/ʃˌɪnhwˈɑ/)") is compared by how those phonemes sound.
#ifndef TTS_CHECK_H_
#define TTS_CHECK_H_

#include "tts/tts.h"

#include <stt/stt.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace tts {

struct SpeechCheckOptions {
    /// What the recognizer is known to write for words that were said correctly: the caller's
    /// list, for its voices and vocabulary.
    stt::Mishearings mishearings;
    /// Hear the moment of each unheard word alone before calling it unheard.
    bool rehear = true;
    /// A text of this many words or fewer is not checked: a recognizer hears an isolated label
    /// poorly. 0 checks every text.
    std::size_t unchecked_words = 0;
};

struct SpeechCheck {
    /// False when the text was too short to check (`unchecked_words`); `result` is then empty.
    bool checked = false;
    stt::CheckResult result;

    bool Ok() const { return !checked || result.Ok(); }
};

/// Checks speech this library made against the text it was made from (what Speak was given,
/// markup and all).
SpeechCheck CheckSpeech(stt::Recognizer& recognizer, const Speech& speech, std::string_view spoken,
                        const SpeechCheckOptions& options = {});

/// The same for audio that was changed after it was spoken (effects, loudness, an encoding):
/// `words` are the engine's word times, where they still hold; empty when they do not.
SpeechCheck CheckSpeech(stt::Recognizer& recognizer, const stt::Audio& audio, std::string_view spoken,
                        const std::vector<Word>& words, const SpeechCheckOptions& options = {});

/// The text as it is compared: each "[word](...)" of the engine's markup is its word. A word
/// given as phonemes is added to `mishearings` as sounding the way they read.
std::string WithoutMarkup(std::string_view spoken, stt::Mishearings* mishearings = nullptr);

/// {"checked", "ok", "meant_words", "heard", "unheard": [{"index", "word", "start"?, "end"?}],
///  "reheard": [{"index", "word", "heard"}]}.
std::string ToJson(const SpeechCheck& check);

}  // namespace tts

#endif  // TTS_CHECK_H_
