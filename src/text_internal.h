// Internals of the text filters, shared by their sources and tests. Not part of the interface.
#ifndef TTS_SRC_TEXT_INTERNAL_H_
#define TTS_SRC_TEXT_INTERNAL_H_

#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tts::internal {

/// Splits a run of letters into its most likely words from unigram and bigram counts of a web
/// corpus: a port of the Python package wordsegment 1.3.1 (Apache 2.0), which gives the same
/// splits from the same three files.
class Segmenter {
   public:
    /// Loads unigrams.txt, bigrams.txt and words.txt from `dir`. Throws when one is missing.
    explicit Segmenter(const std::string& dir);

    /// The loaded counts for `dir`, read once for the process. Throws when `dir` is empty.
    static const Segmenter& For(const std::string& dir);

    /// The words of `text` (lower-cased, letters and digits only), in order.
    std::vector<std::string> Segment(const std::string& text) const;

    /// Whether `word` is in the word list, and how often the corpus has it.
    bool IsWord(const std::string& word) const { return words_.count(word) != 0; }
    double Count(const std::string& word) const;

   private:
    using Found = std::pair<double, std::vector<std::string>>;
    using Memo = std::map<std::pair<std::string, std::string>, Found>;

    double Score(const std::string& word, const std::string* previous) const;
    Found Search(const std::string& text, const std::string& previous, Memo* memo) const;

    std::unordered_map<std::string, double> unigrams_;
    std::unordered_map<std::string, double> bigrams_;
    std::unordered_set<std::string> words_;
};

}  // namespace tts::internal

#endif  // TTS_SRC_TEXT_INTERNAL_H_
