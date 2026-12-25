// A text's voice tags turned into parts, each with the voice it is spoken in.
// See tts.h.
#include "tts/tts.h"
#include "voice_tags.h"
#include "word_text.h"

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace tts {
namespace {

std::string Trimmed(std::string_view text) {
  const std::size_t begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string_view::npos) {
    return "";
  }
  const std::size_t end = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(begin, end + 1 - begin));
}

double Number(const std::string &key, const std::string &value) {
  std::size_t used = 0;
  double number = 0.0;
  try {
    number = std::stod(value, &used);
  } catch (const std::exception &) {
    used = 0;
  }
  if (used != value.size() || !std::isfinite(number)) {
    throw std::runtime_error("voice tag: " + key + "=\"" + value +
                             "\" is not a number");
  }
  return number;
}

SpeakOptions Apply(const internal::VoiceTag &tag, const SpeakOptions &call) {
  SpeakOptions options = call;
  for (const auto &[key, value] : tag.attributes) {
    if (key == "name") {
      options.voice = value;
    } else if (key == "like") {
      options.like = value;
    } else if (key == "share") {
      options.like_share = Number(key, value);
      if (!(options.like_share > 0.0 && options.like_share < 1.0)) {
        throw std::runtime_error("voice tag: share=\"" + value +
                                 "\" is not between 0 and 1");
      }
    } else if (key == "effect") {
      options.effect = value == "none" ? "" : value;
    } else if (key == "speed") {
      options.speed = call.speed * Number(key, value);
    }
  }
  if (tag.attributes.count("share") != 0 && options.like.empty()) {
    throw std::runtime_error("voice tag: `share` with no `like`");
  }
  if (tag.attributes.count("like") != 0 && tag.attributes.count("share") == 0) {
    options.like_share = 0.0; // the default for the two voices
  }
  return options;
}

} // namespace

double DefaultLikeShare(std::string_view voice, std::string_view like) {
  const Voice *reader = FindVoice(voice);
  const Voice *played = FindVoice(like);
  if (reader == nullptr || played == nullptr) {
    throw std::runtime_error("no voice named `" +
                             std::string(reader == nullptr ? voice : like) +
                             "`");
  }
  return reader->gender == played->gender ? kLikeShareSameSex
                                          : kLikeShareOtherSex;
}

namespace {

bool SameVoice(const SpeakOptions &a, const SpeakOptions &b) {
  return a.voice == b.voice && a.like == b.like &&
         a.like_share == b.like_share && a.effect == b.effect &&
         a.speed == b.speed;
}

// A curly quote or a dash is no more a word than a straight one: alone it is only silence.
bool HasWord(std::string_view text) { return internal::IsWordText(text); }

} // namespace

std::vector<VoicePart> SplitVoiceParts(std::string_view text,
                                       const SpeakOptions &options) {
  const std::vector<internal::VoiceTag> tags = internal::FindVoiceTags(text);
  if (tags.empty()) {
    return {VoicePart{std::string(text), options}};
  }
  std::vector<VoicePart> parts;
  auto add = [&](std::string_view piece, const SpeakOptions &with) {
    std::string trimmed = Trimmed(piece);
    if (!trimmed.empty()) {
      parts.push_back(VoicePart{std::move(trimmed), with});
    }
  };
  std::size_t at = 0;
  for (std::size_t i = 0; i + 1 < tags.size(); i += 2) {
    add(text.substr(at, tags[i].begin - at), options);
    add(text.substr(tags[i].end, tags[i + 1].begin - tags[i].end),
        Apply(tags[i], options));
    at = tags[i + 1].end;
  }
  add(text.substr(at), options);
  // A part with no word in it (a full stop left after a quote, `"."`) is said with the part
  // before it, or the one after when it comes first: spoken alone it is only silence. Parts in
  // the same voice in a row are one part: the pause is for a change of voice.
  // Punctuation that opens a part and ends at a space (". And then?") closes the part before.
  for (std::size_t i = 1; i < parts.size(); ++i) {
    std::string &text = parts[i].text;
    const std::size_t space = text.find_first_of(" \t\r\n");
    const std::string head = text.substr(0, space);
    if (space != std::string::npos && !HasWord(head)) {
      parts[i - 1].text += head;
      text = Trimmed(text.substr(space));
    }
  }
  std::vector<VoicePart> joined;
  for (VoicePart &part : parts) {
    if (part.text.empty()) {
      continue;
    }
    if (!joined.empty() &&
        (!HasWord(part.text) || SameVoice(joined.back().options, part.options))) {
      joined.back().text += " " + part.text;
    } else if (!joined.empty() && !HasWord(joined.back().text)) {
      part.text = joined.back().text + " " + part.text;
      joined.back() = std::move(part);
    } else {
      joined.push_back(std::move(part));
    }
  }
  return joined;
}

} // namespace tts
