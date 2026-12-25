// The mark tags in a text: `<hold seconds="0.6">uh</hold>` holds one word longer,
// `<level from="0.8" to="0.5">...</level>` makes a span quieter or louder, and
// `<skip word="dah">words</skip>` passes over words the way a reader does (see
// Hold and Skip in tts.h). Unlike a voice tag a mark does not split the text: the engine
// says the text in one pass and the marks change the sound it made. Read by the
// text filters (which leave the tags alone), the check (which does not hear
// them) and the engine. Header only: all three libraries use it.
#ifndef TTS_SRC_MARK_TAGS_H_
#define TTS_SRC_MARK_TAGS_H_

#include <cctype>
#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tts::internal {

struct MarkTag {
  std::size_t begin = 0; // bytes [begin, end) of the text
  std::size_t end = 0;
  std::string kind;      // "hold", "level" or "skip"
  bool open = true;
  std::map<std::string, std::string> attributes;
};

/// A marked span of the text with its tags taken out. A skip's span is empty: its
/// words are not said; they are in attributes["text"].
struct Mark {
  std::string kind;
  std::size_t begin = 0; // bytes [begin, end) of the text without tags
  std::size_t end = 0;
  std::map<std::string, std::string> attributes;
};

namespace mark_detail {

inline bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

inline const std::vector<std::string> &KnownAttributes(const std::string &kind) {
  // `most` (a hold's largest factor) and `skip` (the level a skip is said in) are
  // written by the library when it expands a <skip>; a caller may leave them out.
  static const std::vector<std::string> hold = {"seconds", "most"};
  static const std::vector<std::string> level = {"from", "to", "skip"};
  static const std::vector<std::string> skip = {"type", "word", "repetitions", "place"};
  return kind == "hold" ? hold : kind == "level" ? level : skip;
}

} // namespace mark_detail

/// Every mark tag in `text`, in order. Throws on a tag it cannot read, an
/// attribute it does not know, a mark inside one of its own kind, or a span that
/// is not closed. A hold may sit inside a level; a skip sits inside no mark and
/// holds no tag.
inline std::vector<MarkTag> FindMarkTags(std::string_view text) {
  std::vector<MarkTag> tags;
  std::map<std::string, bool> inside = {{"hold", false}, {"level", false}, {"skip", false}};
  std::vector<std::string> open_kinds;
  std::size_t at = 0;
  while ((at = text.find('<', at)) != std::string_view::npos) {
    const std::string_view rest = text.substr(at);
    std::string kind;
    bool closing = false;
    for (const char *name : {"hold", "level", "skip"}) {
      const std::string n(name);
      if (rest.substr(0, n.size() + 3) == "</" + n + ">") {
        kind = n;
        closing = true;
      } else if (rest.size() > n.size() + 1 && rest.substr(0, n.size() + 1) == "<" + n &&
                 (mark_detail::IsSpace(rest[n.size() + 1]) || rest[n.size() + 1] == '>')) {
        kind = n;
      }
    }
    if (kind.empty()) {
      if (inside["skip"] && rest.size() > 1 && (std::isalpha(static_cast<unsigned char>(rest[1])) || rest[1] == '/')) {
        throw std::runtime_error("mark tag: a tag inside a <skip>, at byte " + std::to_string(at));
      }
      ++at;
      continue;
    }
    MarkTag tag;
    tag.begin = at;
    tag.kind = kind;
    tag.open = !closing;
    if (closing) {
      if (open_kinds.empty() || open_kinds.back() != kind) {
        throw std::runtime_error("mark tag: </" + kind + "> with no <" + kind +
                                 "> open, at byte " + std::to_string(at));
      }
      open_kinds.pop_back();
      inside[kind] = false;
      tag.end = at + kind.size() + 3;
    } else {
      if (inside[kind]) {
        throw std::runtime_error("mark tag: a <" + kind + "> inside another, at byte " +
                                 std::to_string(at));
      }
      if (inside["skip"] || (kind == "skip" && (inside["hold"] || inside["level"]))) {
        throw std::runtime_error("mark tag: a <skip> sits inside no mark and holds no tag, at byte " +
                                 std::to_string(at));
      }
      if (kind == "level" && inside["hold"]) {
        throw std::runtime_error("mark tag: a <level> inside a <hold>, at byte " +
                                 std::to_string(at));
      }
      const std::size_t close = text.find('>', at);
      if (close == std::string_view::npos) {
        throw std::runtime_error("mark tag: <" + kind + " with no >, at byte " +
                                 std::to_string(at));
      }
      tag.end = close + 1;
      std::size_t i = at + 1 + kind.size();
      while (i < close) {
        while (i < close && mark_detail::IsSpace(text[i])) {
          ++i;
        }
        if (i >= close) {
          break;
        }
        const std::size_t eq = text.find('=', i);
        if (eq == std::string_view::npos || eq > close || eq + 1 >= close || text[eq + 1] != '"') {
          throw std::runtime_error("mark tag: write attributes as name=\"value\": " +
                                   std::string(text.substr(at, close + 1 - at)));
        }
        const std::size_t quote = text.find('"', eq + 2);
        if (quote == std::string_view::npos || quote > close) {
          throw std::runtime_error("mark tag: an attribute with no closing quote: " +
                                   std::string(text.substr(at, close + 1 - at)));
        }
        const std::string key(text.substr(i, eq - i));
        bool known = false;
        std::string names;
        for (const std::string &name : mark_detail::KnownAttributes(kind)) {
          known = known || name == key;
          names += (names.empty() ? "" : ", ") + name;
        }
        if (!known) {
          throw std::runtime_error("mark tag: unknown attribute `" + key + "` of <" + kind +
                                   "> (known: " + names + ")");
        }
        tag.attributes[key] = std::string(text.substr(eq + 2, quote - eq - 2));
        i = quote + 1;
      }
      inside[kind] = true;
      open_kinds.push_back(kind);
    }
    at = tag.end;
    tags.push_back(std::move(tag));
  }
  if (!open_kinds.empty()) {
    throw std::runtime_error("mark tag: a <" + open_kinds.back() + "> with no </" +
                             open_kinds.back() + ">");
  }
  return tags;
}

/// `text` with its mark tags taken out, and the marked spans in it, in the
/// order their tags open.
inline std::string WithoutMarkTags(std::string_view text, std::vector<Mark> *marks = nullptr) {
  std::string out;
  std::size_t at = 0;
  std::vector<std::size_t> open; // index into *marks of each open span
  std::vector<Mark> found;
  for (const MarkTag &tag : FindMarkTags(text)) {
    const std::string_view between = text.substr(at, tag.begin - at);
    if (!tag.open && tag.kind == "skip") {
      // A skip's words are not said: they leave the text and stay with the mark.
      std::string words(between);
      const std::size_t a = words.find_first_not_of(" \t\r\n");
      const std::size_t b = words.find_last_not_of(" \t\r\n");
      found[open.back()].attributes["text"] = a == std::string::npos ? "" : words.substr(a, b + 1 - a);
    } else {
      out.append(between);
    }
    at = tag.end;
    if (tag.open) {
      found.push_back(Mark{tag.kind, out.size(), out.size(), tag.attributes});
      open.push_back(found.size() - 1);
    } else {
      found[open.back()].end = out.size();
      open.pop_back();
    }
  }
  out.append(text.substr(at));
  if (marks != nullptr) {
    *marks = std::move(found);
  }
  return out;
}

} // namespace tts::internal

#endif // TTS_SRC_MARK_TAGS_H_
