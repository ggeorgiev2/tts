// Word segmentation: a port of wordsegment 1.3.1 (Apache 2.0; Grant Jenks, after Peter Norvig's
// chapter "Natural Language Corpus Data" in Beautiful Data). The arithmetic follows the Python
// step by step, so that the same counts give the same split.
#include "text_internal.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace tts::internal {
namespace {

constexpr double kTotal = 1024908267229.0;  // the corpus's size in words
constexpr std::size_t kLimit = 24;          // the longest word tried
constexpr std::size_t kChunk = 250;

std::unordered_map<std::string, double> ReadCounts(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("tts: cannot read word counts " + path);
    }
    std::unordered_map<std::string, double> out;
    std::string line;
    while (std::getline(in, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        out[line.substr(0, tab)] = std::strtod(line.c_str() + tab + 1, nullptr);
    }
    return out;
}

// 10 ** n as Python converts it to a float: correctly rounded.
double PowerOfTen(std::size_t n) {
    return std::strtod(("1e" + std::to_string(n)).c_str(), nullptr);
}

}  // namespace

Segmenter::Segmenter(const std::string& dir) {
    unigrams_ = ReadCounts(dir + "/unigrams.txt");
    bigrams_ = ReadCounts(dir + "/bigrams.txt");
    std::ifstream in(dir + "/words.txt", std::ios::binary);
    if (!in) {
        throw std::runtime_error("tts: cannot read word list " + dir + "/words.txt");
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        words_.insert(line);
    }
}

const Segmenter& Segmenter::For(const std::string& dir) {
    if (dir.empty()) {
        throw std::runtime_error(
            "tts: this text has a handle or a web address, and reading one needs the word counts: "
            "give the folder with unigrams.txt, bigrams.txt and words.txt (tts fetch words)");
    }
    static std::mutex mutex;
    static std::map<std::string, std::unique_ptr<Segmenter>> loaded;
    const std::lock_guard<std::mutex> lock(mutex);
    std::unique_ptr<Segmenter>& found = loaded[dir];
    if (!found) {
        found = std::make_unique<Segmenter>(dir);
    }
    return *found;
}

double Segmenter::Count(const std::string& word) const {
    const auto found = unigrams_.find(word);
    return found == unigrams_.end() ? 0.0 : found->second;
}

double Segmenter::Score(const std::string& word, const std::string* previous) const {
    if (previous == nullptr) {
        const auto found = unigrams_.find(word);
        if (found != unigrams_.end()) {
            return found->second / kTotal;
        }
        // A word the corpus lacks is less likely the longer it is.
        return 10.0 / (kTotal * PowerOfTen(word.size()));
    }
    const auto bigram = bigrams_.find(*previous + " " + word);
    if (bigram != bigrams_.end() && unigrams_.count(*previous) != 0) {
        return bigram->second / kTotal / Score(*previous, nullptr);
    }
    return Score(word, nullptr);
}

Segmenter::Found Segmenter::Search(const std::string& text, const std::string& previous, Memo* memo) const {
    if (text.empty()) {
        return {0.0, {}};
    }
    bool have = false;
    Found best;
    const std::size_t most = std::min(text.size(), kLimit);
    for (std::size_t pos = 1; pos <= most; ++pos) {
        const std::string prefix = text.substr(0, pos);
        const std::string suffix = text.substr(pos);
        const double prefix_score = std::log10(Score(prefix, &previous));
        const std::pair<std::string, std::string> key{suffix, prefix};
        auto found = memo->find(key);
        if (found == memo->end()) {
            Found below = Search(suffix, prefix, memo);
            found = memo->emplace(key, std::move(below)).first;
        }
        Found candidate{prefix_score + found->second.first, {prefix}};
        candidate.second.insert(candidate.second.end(), found->second.second.begin(), found->second.second.end());
        // Python's max() of (score, words) tuples: the first of the greatest.
        if (!have || candidate > best) {
            best = std::move(candidate);
            have = true;
        }
    }
    return best;
}

std::vector<std::string> Segmenter::Segment(const std::string& text) const {
    std::string clean;
    for (char c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            clean.push_back(c);
        }
    }
    Memo memo;
    std::vector<std::string> out;
    std::string prefix;
    // In chunks, each started with the last five words of the one before, as the Python does.
    for (std::size_t offset = 0; offset < clean.size(); offset += kChunk) {
        std::vector<std::string> words = Search(prefix + clean.substr(offset, kChunk), "<s>", &memo).second;
        const std::size_t keep = words.size() > 5 ? words.size() - 5 : 0;
        prefix.clear();
        for (std::size_t i = keep; i < words.size(); ++i) {
            prefix += words[i];
        }
        out.insert(out.end(), words.begin(), words.begin() + static_cast<std::ptrdiff_t>(keep));
    }
    const std::vector<std::string> last = Search(prefix, "<s>", &memo).second;
    out.insert(out.end(), last.begin(), last.end());
    return out;
}

}  // namespace tts::internal
