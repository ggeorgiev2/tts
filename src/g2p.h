// English text to phonemes, and the engine's chunks and word times.
#ifndef TTS_SRC_G2P_H_
#define TTS_SRC_G2P_H_

#include "tts/tts.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tts::internal {

/// One piece of text with its phonemes in code points, and whether a pronunciation was found.
struct G2pToken {
    std::string text;
    std::u32string phonemes;
    bool has_phonemes = false;
    bool space_after = false;
    std::string source;
};
/// Chunks of at most 510 phonemes, split where a sentence or clause ends (Kokoro's limit).
struct Chunk {
    std::u32string phonemes;
    std::vector<G2pToken> tokens;
};
std::vector<Chunk> SplitChunks(const std::vector<G2pToken>& tokens);
/// Word times from the model's durations for one chunk's tokens (Kokoro's join_timestamps).
/// Returns {start, end} per token; negative for a token that got none.
std::vector<std::pair<double, double>> JoinTimestamps(const std::vector<G2pToken>& tokens,
                                                      const std::vector<long>& durations);

class G2p {
   public:
    virtual ~G2p() = default;
    virtual std::vector<G2pToken> Run(std::string_view text) = 0;
};
std::unique_ptr<G2p> MakeEnglishG2p(const PhonemizerOptions& options);

}  // namespace tts::internal

#endif  // TTS_SRC_G2P_H_
