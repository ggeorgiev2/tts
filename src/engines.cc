// The engines, by name. To add one: implement Synthesizer in its own file, declare its maker in
// a header, and add a line to the table.
#include "kokoro.h"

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

}  // namespace tts
