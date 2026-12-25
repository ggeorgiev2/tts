#include "marked_speech.h"

#include "effects.h"
#include "g2p.h"
#include "hold.h"
#include "loudness.h"
#include "mark_tags.h"
#include "word_text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace tts::internal {
namespace {

// The words the engine reports for `text`: its tokens with a letter or digit, a paragraph at
// a time, as SpeakOne says them.
std::vector<std::string> WordsOf(G2p& g2p, const std::string& text) {
    std::vector<std::string> words;
    std::size_t at = 0;
    while (at <= text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string paragraph = text.substr(at, end - at);
        at = end + 1;
        if (paragraph.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        for (const G2pToken& token : g2p.Run(paragraph)) {
            if (IsWordText(token.text)) {
                words.push_back(token.text);
            }
        }
    }
    return words;
}

double Number(const internal::Mark& mark, const std::string& key, double lo, double hi) {
    const auto it = mark.attributes.find(key);
    if (it == mark.attributes.end()) {
        throw std::runtime_error("<" + mark.kind + "> needs " + key + "=\"...\"");
    }
    std::size_t used = 0;
    double value = 0.0;
    try {
        value = std::stod(it->second, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used != it->second.size() || !(value >= lo && value <= hi)) {
        throw std::runtime_error("<" + mark.kind + "> " + key + "=\"" + it->second + "\": give a number from " +
                                 std::to_string(lo) + " to " + std::to_string(hi));
    }
    return value;
}

// Holds first, last word first (so a hold does not move the words of the ones before it),
// then levels over the words' times as they now are.
void ApplyMarks(G2p& g2p, const std::string& text, const std::vector<internal::Mark>& marks,
                       double stretch, Speech* speech, std::vector<std::pair<std::size_t, std::size_t>>* skip_words) {
    struct Span {
        const internal::Mark* mark;
        std::size_t first;
        std::size_t last;
    };
    std::vector<Span> spans;
    for (const internal::Mark& mark : marks) {
        const std::vector<std::string> before = WordsOf(g2p, text.substr(0, mark.begin));
        const std::vector<std::string> inside = WordsOf(g2p, text.substr(mark.begin, mark.end - mark.begin));
        if (inside.empty()) {
            throw std::runtime_error("a <" + mark.kind + "> with no word in it");
        }
        if (mark.kind == "hold" && inside.size() != 1) {
            throw std::runtime_error("a <hold> holds one word, not " + std::to_string(inside.size()) + ": " +
                                     text.substr(mark.begin, mark.end - mark.begin));
        }
        const std::size_t first = before.size();
        const std::size_t last = first + inside.size() - 1;
        if (last >= speech->words.size() || speech->words[first].text != inside.front() ||
            speech->words[last].text != inside.back()) {
            throw std::runtime_error("a <" + mark.kind + "> on words the voice did not say as written: " +
                                     text.substr(mark.begin, mark.end - mark.begin));
        }
        spans.push_back(Span{&mark, first, last});
    }
    std::vector<const Span*> holds;
    for (const Span& span : spans) {
        if (span.mark->kind == "hold") {
            holds.push_back(&span);
        }
    }
    std::sort(holds.begin(), holds.end(), [](const Span* p, const Span* q) { return p->first > q->first; });
    for (const Span* span : holds) {
        const double seconds = Number(*span->mark, "seconds", 0.0, 10.0) / stretch;
        const double most = span->mark->attributes.count("most") ? Number(*span->mark, "most", 1.0, kMaxHoldFactor)
                                                                  : kMaxHoldFactor;
        Word& word = speech->words[span->first];
        const internal::HeldSound held =
            internal::HoldSound(&speech->samples, speech->sample_rate, word.start, word.end, seconds,
                                static_cast<std::uint32_t>(span->first) * 2654435761u + 12345u, most);
        word.end += held.added_seconds;
        for (std::size_t j = span->first + 1; j < speech->words.size(); ++j) {
            speech->words[j].start += held.added_seconds;
            speech->words[j].end += held.added_seconds;
        }
        speech->holds.insert(speech->holds.begin(), Hold{span->first, word.text, held.own_seconds, held.seconds,
                                                         held.factor, held.clamped});
    }
    for (const Span& span : spans) {
        if (span.mark->kind != "level") {
            continue;
        }
        const double from = Number(*span.mark, "from", 0.0, 4.0);
        const double to = span.mark->attributes.count("to") ? Number(*span.mark, "to", 0.0, 4.0) : from;
        if (span.mark->attributes.count("skip")) {
            const auto k = static_cast<std::size_t>(Number(*span.mark, "skip", 0.0, 1e6));
            if (k < skip_words->size()) {
                (*skip_words)[k] = {span.first, span.last};
            }
        }
        internal::ChangeLevel(&speech->samples, speech->sample_rate, speech->words[span.first].start,
                              speech->words[span.last].end, from, to);
    }
}

}  // namespace

Speech SpeakMarked(Speaker& speaker, const std::string& marked, const SpeakOptions& options, double* reading,
                   std::size_t skips, const AfterMarks& after) {
    const Made made = speaker.Make(options);
    // The marks change the sound once the whole text is said: the voice never sees them.
    std::vector<Mark> marks;
    const std::string all = WithoutMarkTags(marked, &marks);
    Speech speech = speaker.Read(all, made);
    if (marks.empty()) {
        Speaker::Finish(made, &speech);
        return speech;
    }
    speech.identity.voice += std::string("+marks@") + kMarksRevision;
    const bool levelled = std::any_of(marks.begin(), marks.end(), [](const internal::Mark& mark) {
        return mark.kind == "level" && mark.attributes.count("skip") == 0;
    });
    const double before = levelled ? SpeechLevel(speech.samples) : 0.0;
    // A voice's tape stretches what is done here: a length in the text is one in the finished clip.
    const double stretch = PaceOf(made.steps);
    std::vector<std::pair<std::size_t, std::size_t>> skip_words(skips, {0, 0});
    ApplyMarks(speaker.G2pFor(made), all, marks, stretch, &speech, &skip_words);
    if (after) {
        after(made, stretch, skip_words, &speech);
    }
    const double level_after = levelled ? SpeechLevel(speech.samples) : 0.0;
    Speaker::Finish(made, &speech);
    if (reading != nullptr && levelled) {
        // What the voice's own steps and effect did to the loudness still counts.
        *reading = level_after > 0.0 ? before * SpeechLevel(speech.samples) / level_after : before;
    }
    // A level above 1 may pass full scale: brought under it as the voices' own limiter does.
    if (std::any_of(speech.samples.begin(), speech.samples.end(), [](float s) { return std::abs(s) > 1.0f; })) {
        ApplySteps({Limit{0.99}}, speech.sample_rate, &speech.samples);
    }
    return speech;
}

}  // namespace tts::internal
