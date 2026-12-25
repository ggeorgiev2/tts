// g2p_compare REFERENCE.jsonl DICTIONARIES [ESPEAK_LIBRARY ESPEAK_DATA] [--show N] [--min-percent P]
//
// Each line of the reference is {"lang": "a"|"b", "text", "phonemes"} from misaki (the Python
// stack). Prints how many texts get the same phonemes here, and the first differences.
#include "tts/tts.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    std::vector<std::string> args;
    int show = 20;
    double min_percent = 0.0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--show" && i + 1 < argc) {
            show = std::atoi(argv[++i]);
        } else if (arg == "--min-percent" && i + 1 < argc) {
            min_percent = std::atof(argv[++i]);
        } else {
            args.push_back(arg);
        }
    }
    if (args.size() < 2) {
        std::cerr << "usage: g2p_compare REFERENCE.jsonl DICTIONARIES [ESPEAK_LIBRARY ESPEAK_DATA]\n";
        return 2;
    }
    std::map<std::string, std::unique_ptr<tts::Phonemizer>> phonemizers;
    for (const char* language : {"en-us", "en-gb"}) {
        tts::PhonemizerOptions options;
        options.language = language;
        options.dictionaries_dir = args[1];
        if (args.size() >= 4) {
            options.espeak_library = args[2];
            options.espeak_data = args[3];
        }
        phonemizers[language] = tts::MakePhonemizer(options);
    }
    std::ifstream in(args[0]);
    if (!in) {
        std::cerr << "cannot open " << args[0] << "\n";
        return 2;
    }
    std::string line;
    int total = 0;
    int same = 0;
    long words = 0;
    long words_same = 0;
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const nlohmann::json row = nlohmann::json::parse(line);
        const std::string language = row.at("lang").get<std::string>() == "b" ? "en-gb" : "en-us";
        const std::string text = row.at("text").get<std::string>();
        const std::string want = row.at("phonemes").get<std::string>();
        std::string got;
        try {
            got = tts::JoinPhonemes(phonemizers[language]->Phonemize(text));
        } catch (const std::exception& e) {
            got = std::string("ERROR: ") + e.what();
        }
        ++total;
        // Word-level agreement, by position, when both have the same number of words.
        std::vector<std::string> a;
        std::vector<std::string> b;
        for (const auto& [source, target] : {std::pair<const std::string*, std::vector<std::string>*>{&want, &a}, std::pair<const std::string*, std::vector<std::string>*>{&got, &b}}) {
            std::string current;
            for (char c : *source + " ") {
                if (c == ' ') {
                    if (!current.empty()) {
                        target->push_back(current);
                    }
                    current.clear();
                } else {
                    current.push_back(c);
                }
            }
        }
        words += static_cast<long>(a.size());
        if (a.size() == b.size()) {
            for (std::size_t i = 0; i < a.size(); ++i) {
                words_same += a[i] == b[i] ? 1 : 0;
            }
        }
        if (got == want) {
            ++same;
        } else if (show-- > 0) {
            std::cout << "TEXT  " << text << "\nWANT  " << want << "\nGOT   " << got << "\n";
            if (a.size() == b.size()) {
                for (std::size_t i = 0; i < a.size(); ++i) {
                    if (a[i] != b[i]) {
                        std::cout << "  DIFF  " << a[i] << "  |  " << b[i] << "\n";
                    }
                }
            }
            std::cout << "\n";
        }
    }
    const double percent = total > 0 ? 100.0 * same / total : 0.0;
    std::cout << "texts: " << same << " of " << total << " identical (" << percent << "%)\n";
    std::cout << "words: " << words_same << " of " << words << " identical ("
              << (words > 0 ? 100.0 * static_cast<double>(words_same) / static_cast<double>(words) : 0.0) << "%)\n";
    return percent + 1e-9 >= min_percent ? 0 : 1;
}
