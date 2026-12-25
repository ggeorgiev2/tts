// Whether a piece of text holds anything said as a word. Header only: the text that is split into
// voice parts and the engine must agree on it.
#ifndef TTS_SRC_WORD_TEXT_H_
#define TTS_SRC_WORD_TEXT_H_

#include <cctype>
#include <cstddef>
#include <string_view>

namespace tts::internal {

/// Whether `text` holds a letter or digit: ASCII ones, and any other character but punctuation and
/// symbols (Latin-1's £ « » ¿ and the like, general punctuation such as curly quotes, dashes and
/// the ellipsis, and currency signs such as €), which the voice does not say as words.
inline bool IsWordText(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            if (std::isalnum(c) != 0) {
                return true;
            }
            ++i;
            continue;
        }
        const int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        char32_t cp = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k < n && i + k < text.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        }
        i += n;
        const bool sign = (cp >= 0x80 && cp <= 0xBF && cp != 0xAA && cp != 0xB5 && cp != 0xBA) || cp == 0xD7 ||
                          cp == 0xF7 || (cp >= 0x2000 && cp <= 0x206F) || (cp >= 0x20A0 && cp <= 0x20CF);
        if (!sign) {
            return true;
        }
    }
    return false;
}

}  // namespace tts::internal

#endif  // TTS_SRC_WORD_TEXT_H_
