// The engines, by name. To add one: implement Synthesizer in its own file, declare its maker in
// internal.h, and add a line to the table.
#include "internal.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace tts {
namespace {

struct Engine {
    const char* name;
    std::unique_ptr<Synthesizer> (*make)(const SynthesizerOptions&);
};

constexpr Engine kEngines[] = {
    {"kokoro", internal::MakeKokoro},
};

class EnglishPhonemizer : public Phonemizer {
   public:
    explicit EnglishPhonemizer(const PhonemizerOptions& options) : g2p_(internal::MakeEnglishG2p(options)) {}

    std::vector<PhonemeToken> Phonemize(std::string_view text) override {
        std::vector<PhonemeToken> out;
        std::size_t at = 0;
        const std::string all(text);
        while (at <= all.size()) {
            std::size_t end = all.find('\n', at);
            if (end == std::string::npos) {
                end = all.size();
            }
            for (const internal::G2pToken& token : g2p_->Run(all.substr(at, end - at))) {
                PhonemeToken piece;
                piece.text = token.text;
                piece.phonemes = internal::ToUtf8(token.phonemes);
                piece.space_after = token.space_after;
                piece.source = token.source;
                out.push_back(std::move(piece));
            }
            at = end + 1;
        }
        return out;
    }

   private:
    std::unique_ptr<internal::G2p> g2p_;
};

}  // namespace

std::vector<std::string> Engines() {
    std::vector<std::string> names;
    for (const Engine& engine : kEngines) {
        names.emplace_back(engine.name);
    }
    return names;
}

std::unique_ptr<Synthesizer> MakeSynthesizer(const SynthesizerOptions& options) {
    std::string known;
    for (const Engine& engine : kEngines) {
        if (options.engine == engine.name) {
            return engine.make(options);
        }
        known += known.empty() ? "" : ", ";
        known += engine.name;
    }
    throw std::runtime_error("unknown engine \"" + options.engine + "\"; this build has: " + known);
}

std::unique_ptr<Phonemizer> MakePhonemizer(const PhonemizerOptions& options) {
    return std::make_unique<EnglishPhonemizer>(options);
}

std::string JoinPhonemes(const std::vector<PhonemeToken>& tokens) {
    std::string out;
    for (const PhonemeToken& token : tokens) {
        out += token.phonemes;
        if (token.space_after) {
            out += ' ';
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

}  // namespace tts
