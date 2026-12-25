// The voice tags in a text: `<voice like="george" share="0.35">...</voice>`
// gives a span of the text to another person (see VoicePart in tts.h). Read by
// the text filters (which leave the tags alone) and by the engine (which speaks
// each span in its voice). Header only: both libraries use it.
#ifndef TTS_SRC_VOICE_TAGS_H_
#define TTS_SRC_VOICE_TAGS_H_

#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tts::internal {

struct VoiceTag {
  std::size_t begin = 0; // bytes [begin, end) of the text
  std::size_t end = 0;
  bool open = true; // `<voice ...>`, or `</voice>`
  std::map<std::string, std::string> attributes;
};

/// Every voice tag in `text`, in order. Throws on a tag it cannot read, an
/// attribute it does not know, a tag inside a span, or a span that is not
/// closed.
inline std::vector<VoiceTag> FindVoiceTags(std::string_view text) {
  std::vector<VoiceTag> tags;
  bool inside = false;
  std::size_t at = 0;
  while ((at = text.find("<", at)) != std::string_view::npos) {
    const std::string_view rest = text.substr(at);
    const bool closing = rest.substr(0, 8) == "</voice>";
    const bool opening = rest.substr(0, 6) == "<voice" && rest.size() > 6 &&
                         (rest[6] == ' ' || rest[6] == '\t' || rest[6] == '\n' ||
                          rest[6] == '\r' || rest[6] == '>');
    if (!closing && !opening) {
      ++at;
      continue;
    }
    VoiceTag tag;
    tag.begin = at;
    tag.open = opening;
    if (closing) {
      if (!inside) {
        throw std::runtime_error(
            "voice tag: </voice> with no <voice> open, at byte " +
            std::to_string(at));
      }
      tag.end = at + 8;
      inside = false;
    } else {
      if (inside) {
        throw std::runtime_error(
            "voice tag: a <voice> inside another, at byte " +
            std::to_string(at));
      }
      const std::size_t close = text.find('>', at);
      if (close == std::string_view::npos) {
        throw std::runtime_error("voice tag: <voice with no >, at byte " +
                                 std::to_string(at));
      }
      tag.end = close + 1;
      std::size_t i = at + 6;
      while (i < close) {
        while (i < close && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' ||
                             text[i] == '\r')) {
          ++i;
        }
        if (i >= close) {
          break;
        }
        const std::size_t eq = text.find('=', i);
        if (eq == std::string_view::npos || eq > close || eq + 1 >= close ||
            text[eq + 1] != '"') {
          throw std::runtime_error(
              "voice tag: write attributes as name=\"value\": " +
              std::string(text.substr(at, close + 1 - at)));
        }
        const std::size_t quote = text.find('"', eq + 2);
        if (quote == std::string_view::npos || quote > close) {
          throw std::runtime_error(
              "voice tag: an attribute with no closing quote: " +
              std::string(text.substr(at, close + 1 - at)));
        }
        const std::string key(text.substr(i, eq - i));
        if (key != "name" && key != "like" && key != "share" &&
            key != "effect" && key != "speed") {
          throw std::runtime_error(
              "voice tag: unknown attribute `" + key +
              "` (known: name, like, share, effect, speed)");
        }
        tag.attributes[key] = std::string(text.substr(eq + 2, quote - eq - 2));
        i = quote + 1;
      }
      inside = true;
    }
    at = tag.end;
    tags.push_back(std::move(tag));
  }
  if (inside) {
    throw std::runtime_error("voice tag: a <voice> with no </voice>");
  }
  return tags;
}

/// `text` with its voice tags taken out: what is said.
inline std::string WithoutVoiceTags(std::string_view text) {
  std::string out;
  std::size_t at = 0;
  for (const VoiceTag &tag : FindVoiceTags(text)) {
    out.append(text.substr(at, tag.begin - at));
    at = tag.end;
  }
  out.append(text.substr(at));
  return out;
}

} // namespace tts::internal

#endif // TTS_SRC_VOICE_TAGS_H_
