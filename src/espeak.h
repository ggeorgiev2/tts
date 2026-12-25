// The optional fallback for words the dictionaries lack, loaded with dlopen.
#ifndef TTS_SRC_ESPEAK_H_
#define TTS_SRC_ESPEAK_H_

#include <memory>
#include <string>

namespace tts::internal {

class Espeak {
   public:
    virtual ~Espeak() = default;
    /// espeak-ng's IPA for the text with "^" as the tie between the letters of one sound.
    virtual std::string Ipa(const std::string& text, bool british) = 0;
};
/// Null when no library path is given. Throws when the library or its data cannot be loaded.
std::unique_ptr<Espeak> LoadEspeak(const std::string& library, const std::string& data);

}  // namespace tts::internal

#endif  // TTS_SRC_ESPEAK_H_
