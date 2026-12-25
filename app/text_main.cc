// tts-text: the text filters alone. No speech engine and no model, so it builds in seconds and a
// caller that only plans what will be said needs nothing else.
#include "text_ops.h"
#include "tts/text.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const char kUsage[] = R"(tts-text: the text on the page turned into the text a speech engine reads.

  tts-text filter [TEXT]   Prints what is read for TEXT (or standard input): "In 1891" as
                           "In eighteen ninety-one".
      --language L         en (default), en-us, en-gb: the English filters. Another language gets
                           the lexicon only.
      --lexicon FILE       The caller's words: a JSON list of {"word", "say" | "phonemes", "lang"}.
      --json               Prints {"spoken", "steps", "mapping"}: every replacement and the map back.
  tts-text batch           One JSON object per line on standard input, one answer per line:
)";

const char kUsageEnd[] = R"(                           A request that fails answers {"ok": false, "error"}.
  tts-text filters         Lists the filters in the order they run.

      --words DIR          The folder with unigrams.txt, bigrams.txt and words.txt, for splitting a
                           handle or a web address into words. Default: $TTS_DATA_DIR/wordsegment.
)";

struct Args {
    std::string verb;
    std::vector<std::string> positional;
    std::map<std::string, std::string> values;
    bool json = false;
};

Args Parse(int argc, char** argv) {
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--json") {
            args.json = true;
        } else if (arg == "--language" || arg == "--lexicon" || arg == "--words") {
            if (i + 1 >= argc) {
                throw std::runtime_error(arg + " needs a value");
            }
            args.values[arg.substr(2)] = argv[++i];
        } else if (arg.rfind("--", 0) == 0 && arg != "--help") {
            throw std::runtime_error("unknown option " + arg + "; see `tts-text help`");
        } else if (args.verb.empty()) {
            args.verb = arg == "--help" ? "help" : arg;
        } else {
            args.positional.push_back(arg);
        }
    }
    return args;
}

text_ops::Session SessionFrom(const Args& args) {
    text_ops::Session session;
    const auto words = args.values.find("words");
    if (words != args.values.end()) {
        session.words_dir = words->second;
    } else if (const char* data = std::getenv("TTS_DATA_DIR")) {
        session.words_dir = std::string(data) + "/wordsegment";
    }
    const auto lexicon = args.values.find("lexicon");
    if (lexicon != args.values.end()) {
        session.lexicon = text_ops::LexiconFromFile(lexicon->second);
    }
    return session;
}

int Filter(const Args& args) {
    std::string text;
    for (const std::string& piece : args.positional) {
        text += (text.empty() ? "" : " ") + piece;
    }
    if (args.positional.empty()) {
        text = std::string(std::istreambuf_iterator<char>(std::cin), {});
    }
    const auto language = args.values.find("language");
    const tts::SpeechText made = text_ops::Filter(text, language == args.values.end() ? "en" : language->second,
                                                  nlohmann::json::array(), SessionFrom(args));
    std::cout << (args.json ? tts::ToJson(made) : made.spoken) << (args.json || made.spoken.empty() || made.spoken.back() != '\n' ? "\n" : "");
    return 0;
}

int Batch(const Args& args) {
    text_ops::Session session = SessionFrom(args);
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        nlohmann::ordered_json answer;
        try {
            const nlohmann::json request = nlohmann::json::parse(line);
            if (request.contains("id")) {
                answer["id"] = request["id"];
            }
            const std::string op = request.value("op", "text");
            const auto made = text_ops::Answer(op, request, &session);
            if (!made) {
                throw std::runtime_error("unknown op \"" + op + "\"");
            }
            answer.update(*made);
        } catch (const std::exception& e) {
            answer["ok"] = false;
            answer["error"] = e.what();
        }
        std::cout << answer.dump() << "\n" << std::flush;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const Args args = Parse(argc, argv);
        if (args.verb.empty() || args.verb == "help") {
            std::cout << kUsage << text_ops::kUsage << kUsageEnd;
            return args.verb.empty() ? 2 : 0;
        }
        if (args.verb == "filter") {
            return Filter(args);
        }
        if (args.verb == "batch") {
            return Batch(args);
        }
        if (args.verb == "filters") {
            const auto language = args.values.find("language");
            for (const std::string& name : tts::TextFilters(language == args.values.end() ? "en" : language->second)) {
                std::cout << name << "\n";
            }
            return 0;
        }
        throw std::runtime_error("unknown command \"" + args.verb + "\"; see `tts-text help`");
    } catch (const std::exception& e) {
        std::cerr << "tts-text: " << e.what() << "\n";
        return 1;
    }
}
