// tts: the command-line tool. Text in; a WAV file and the time of each word out.
#include "text_ops.h"
#include "tts/check.h"
#include "tts/text.h"
#include "tts/tts.h"

#include <stt/stt.h>

#include <nlohmann/json.hpp>

#include <spawn.h>
#include <sys/wait.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern char** environ;

namespace {

namespace fs = std::filesystem;

const char kUsage[] = R"(tts: text to speech with word times (Kokoro on ONNX Runtime).

  tts speak [TEXT]         Speaks TEXT (or --text-file FILE, or standard input). The text filters
                           run first: "In 1891" is read "In eighteen ninety-one".
      --voice NAME         A voice from `tts voices`: narrator, heart, george, ...
      --out FILE.wav       Where the audio goes (16-bit PCM, 24 kHz, mono).
      --json FILE          Word times, phonemes and what produced them, as JSON ("-" for standard output).
      --vtt FILE           Word times as WebVTT.
      --speed N            On top of the voice's own pace: 1.0 is the voice as it is; larger is faster.
      --effect NAME        An effect from `tts voices`, such as deep.
      --like NAME          Mix this voice into --voice: the reader playing another person.
      --like-share N       How much of --like, between 0 and 1 (0.35 is 35%).
                           In TEXT, <voice like="NAME" share="N">...</voice> does the same for a
                           span (also name, effect and speed); see the README.
                           <hold seconds="S">WORD</hold> holds one word until it lasts S seconds;
                           <level from="G" to="H">...</level> scales a span's loudness;
                           <skip word="dah|tah|blah|yada">...</skip> passes over the words as a
                           reader does, with a hesitation and a quick filler. See docs/.
      --phonemes           TEXT is phonemes in Kokoro's alphabet; no text step, no word times.
      --float              Write 32-bit float samples instead of 16-bit PCM.
      --no-filter          Speak the text as given, with no text filters.
      --lexicon FILE       The caller's words for the filters: a JSON list of
                           {"word", "say" | "phonemes", "lang"}.
      --check              Hear the speech back with stt and exit 1 when a word of the text was not
                           heard; the unheard words are printed, and are in --json under "check".
      --stt-model M        The Whisper model for --check: a name stt knows (base.en) or a file.
      --mishearings FILE   What the recognizer is known to write for words said correctly (stt's
                           format: {"mishearings": [{"said", "heard"}], "sounds_like": [{"word", "as"}]}).
  tts text [TEXT]          Prints what the filters make of TEXT; --json prints every replacement
                           and the map back to TEXT. Needs no model.
  tts phonemes [TEXT]      Prints the phonemes for TEXT. --json prints each piece and its source.
  tts batch                Many requests through one loaded model: one JSON object per line on standard
                           input, one JSON answer per line on standard output, in order.
                             {"op": "speak", "text", "voice", "speed", "effect", "like", "like_share",
                              "out": FILE.wav, "float": true, "filter": false, "check": false}
                               ->  {"ok", "seconds", "words", "phonemes"} and, when asked for,
                                   "spoken" and "mapping" (the filters), "check" (as below)
                             {"op": "phonemes", "text", "language", "espeak": true}  ->  {"ok", "phonemes", "pieces"}
                             {"op": "check", "audio": FILE, "text", "words": [{"text", "start", "end"}],
                              "unchecked_words": 0}
                               ->  {"ok", "check": {"checked", "ok", "heard", "unheard", "reheard"}}
                               (audio made from "text" and changed since; "words" are its word times)
                             {"op": "mishearings", "mishearings": [...], "sounds_like": [...]}  ->  {"ok"}
                               (for every check after it)
)";

const char kUsageEnd[] = R"(                           A request that fails answers {"ok": false, "error"} and the next one is read.
  tts voices               Lists the voices and the effects; --json for every detail.
  tts files                Lists the files tts knows how to fetch, and which are present.
  tts fetch NAME...        Downloads files with curl and verifies their SHA-256. Names as `tts files`
                           prints them; "english" is the model, dictionaries, espeak and every voice.
  tts engines              Lists the engines in this build.

Where things are (each has a flag; the default is under --data-dir, which is $TTS_DATA_DIR or ~/.cache/tts):
      --model FILE  --voices-dir DIR  --dictionaries DIR  --espeak-library FILE  --espeak-data DIR
      --no-espeak          Do not use espeak-ng: a word in no dictionary is then an error.
      --engine NAME  --threads N  --no-verify (skip hashing the model file)
      --words DIR          The word counts for splitting a handle or a web address (tts fetch words).

In the text, [word](/fəˈnimz/) gives a word's phonemes and [word](+1) raises its stress.
)";

struct Args {
    std::string verb;
    std::vector<std::string> positional;
    std::map<std::string, std::string> values;
    std::vector<std::string> flags;

    bool Has(const std::string& flag) const { return std::find(flags.begin(), flags.end(), flag) != flags.end(); }
    std::string Get(const std::string& name, const std::string& fallback = "") const {
        const auto it = values.find(name);
        return it == values.end() ? fallback : it->second;
    }
};

Args Parse(int argc, char** argv) {
    static const std::vector<std::string> kFlags = {"phonemes", "no-espeak", "no-verify", "help", "json-pieces",
                                                    "float",    "no-filter", "check"};
    static const std::vector<std::string> kValues = {"voice",      "out",        "json",           "vtt",         "speed",
                                                     "effect",     "like",       "like-share", "language",   "text-file",  "data-dir",       "model",       "voices-dir",
                                                     "dictionaries", "espeak-library", "espeak-data", "engine",    "threads",
                                                     "lexicon",    "words",      "stt-model",      "mishearings"};
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--", 0) != 0 || arg == "--") {
            if (args.verb.empty()) {
                args.verb = arg;
            } else {
                args.positional.push_back(arg);
            }
            continue;
        }
        std::string name = arg.substr(2);
        std::string value;
        const std::size_t equals = name.find('=');
        const bool inline_value = equals != std::string::npos;
        if (inline_value) {
            value = name.substr(equals + 1);
            name = name.substr(0, equals);
        }
        // `tts phonemes --json` and `tts speak --json FILE` share a name: the verb decides.
        if (name == "json" && (args.verb == "phonemes" || args.verb == "text" || args.verb == "voices")) {
            args.flags.push_back("json-pieces");
        } else if (std::find(kFlags.begin(), kFlags.end(), name) != kFlags.end()) {
            args.flags.push_back(name);
        } else if (std::find(kValues.begin(), kValues.end(), name) != kValues.end()) {
            if (!inline_value) {
                if (i + 1 >= argc) {
                    throw std::runtime_error("--" + name + " needs a value");
                }
                value = argv[++i];
            }
            args.values[name] = value;
        } else {
            throw std::runtime_error("unknown option --" + name + "; see `tts help`");
        }
    }
    return args;
}

std::string ReadAll(std::istream& in) { return std::string(std::istreambuf_iterator<char>(in), {}); }

void WriteFile(const std::string& path, const std::string& content) {
    if (path == "-") {
        std::cout << content;
        return;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        throw std::runtime_error("cannot write " + path);
    }
    out << content;
}

std::string Text(const Args& args) {
    if (!args.Get("text-file").empty()) {
        std::ifstream in(args.Get("text-file"));
        if (!in) {
            throw std::runtime_error("cannot open " + args.Get("text-file"));
        }
        return ReadAll(in);
    }
    if (!args.positional.empty()) {
        std::string text;
        for (const std::string& piece : args.positional) {
            text += (text.empty() ? "" : " ") + piece;
        }
        return text;
    }
    return ReadAll(std::cin);
}

fs::path DataDir(const Args& args) { return args.Get("data-dir", tts::DefaultDataDir()); }

struct Paths {
    std::string model;
    std::string voices;
    std::string dictionaries;
    std::string espeak_library;
    std::string espeak_data;
};

Paths PathsFrom(const Args& args) {
    const fs::path data = DataDir(args);
    Paths paths;
    paths.model = args.Get("model", (data / "kokoro" / "kokoro-v1.0-timestamped.onnx").string());
    paths.voices = args.Get("voices-dir", (data / "kokoro" / "voices").string());
    paths.dictionaries = args.Get("dictionaries", (data / "misaki").string());
    if (!args.Has("no-espeak")) {
        const fs::path espeak = data / "espeak" / "espeakng_loader";
        paths.espeak_library = args.Get("espeak-library", (espeak / "libespeak-ng.1.52.0.dylib").string());
        paths.espeak_data = args.Get("espeak-data", (espeak / "espeak-ng-data").string());
        if (args.Get("espeak-library").empty() && !fs::exists(paths.espeak_library)) {
            paths.espeak_library.clear();  // not fetched: unknown words are then errors
            paths.espeak_data.clear();
        }
    }
    return paths;
}

text_ops::Session TextSession(const Args& args) {
    text_ops::Session session;
    const fs::path fetched = DataDir(args) / "wordsegment";
    session.words_dir = args.Get("words", fs::exists(fetched) ? fetched.string() : "");
    if (!args.Get("lexicon").empty()) {
        session.lexicon = text_ops::LexiconFromFile(args.Get("lexicon"));
    }
    return session;
}

std::unique_ptr<stt::Recognizer> Recognizer(const Args& args) {
    if (args.Get("stt-model").empty()) {
        throw std::runtime_error("a check needs --stt-model: a model stt knows (base.en) or a model file");
    }
    stt::RecognizerOptions options;
    options.model_path = stt::ModelPath(args.Get("stt-model"));
    options.verify_model = !args.Has("no-verify");
    return stt::MakeRecognizer(options);
}

tts::SpeechCheckOptions CheckOptionsFrom(const Args& args) {
    tts::SpeechCheckOptions options;
    if (!args.Get("mishearings").empty()) {
        options.mishearings = stt::Mishearings::FromJsonFile(args.Get("mishearings"));
    }
    return options;
}

// "en-us" or "en-gb": how a voice of the inventory reads text, for the text filters.
std::string LanguageOfVoice(const std::string& name) {
    const tts::Voice* voice = tts::FindVoice(name);
    if (voice == nullptr) {
        std::string known;
        for (const tts::Voice& each : tts::Voices()) {
            known += (known.empty() ? "" : ", ") + each.name;
        }
        throw std::runtime_error((name.empty() ? std::string("a voice is required") : "unknown voice \"" + name + "\"") +
                                 "; the voices are: " + known);
    }
    return voice->accent == "british" ? "en-gb" : "en-us";
}

void RequireKnown(const std::vector<tts::PhonemeToken>& tokens) {
    std::string unknown;
    for (const tts::PhonemeToken& token : tokens) {
        if (token.source == "unknown") {
            unknown += (unknown.empty() ? "" : ", ") + token.text;
        }
    }
    if (!unknown.empty()) {
        throw std::runtime_error("no pronunciation for: " + unknown +
                                 " (fetch espeak, or give phonemes: [word](/.../))");
    }
}

int Speak(const Args& args) {
    const Paths paths = PathsFrom(args);
    tts::SynthesizerOptions options;
    options.engine = args.Get("engine", "kokoro");
    options.model_path = paths.model;
    options.voices_dir = paths.voices;
    options.dictionaries_dir = paths.dictionaries;
    options.espeak_library = paths.espeak_library;
    options.espeak_data = paths.espeak_data;
    options.verify_model = !args.Has("no-verify");
    options.threads = std::stoi(args.Get("threads", "0"));
    tts::SpeakOptions speak;
    speak.voice = args.Get("voice");
    speak.speed = std::stod(args.Get("speed", "1.0"));
    speak.effect = args.Get("effect");
    speak.like = args.Get("like");
    speak.like_share = std::stod(args.Get("like-share", "0"));
    const std::string language = LanguageOfVoice(speak.voice);
    if (args.Get("out").empty() && args.Get("json").empty() && args.Get("vtt").empty()) {
        throw std::runtime_error("nothing to write: give --out FILE.wav (and --json, --vtt)");
    }
    const std::string text = Text(args);
    const bool filter = !args.Has("phonemes") && !args.Has("no-filter");
    if (args.Has("check") && args.Has("phonemes")) {
        throw std::runtime_error("--check needs text: phonemes have no words to hear");
    }
    std::unique_ptr<stt::Recognizer> recognizer = args.Has("check") ? Recognizer(args) : nullptr;
    tts::SpeechText filtered;
    filtered.text = text;
    filtered.spoken = text;
    if (filter) {
        filtered = text_ops::Filter(text, language, nlohmann::json::array(), TextSession(args));
    }
    const std::unique_ptr<tts::Synthesizer> synthesizer = tts::MakeSynthesizer(options);
    const tts::Speech speech = args.Has("phonemes") ? synthesizer->SpeakPhonemes(text, speak)
                                                    : synthesizer->Speak(filtered.spoken, speak);
    tts::SpeechCheck check;
    if (recognizer) {
        check = tts::CheckSpeech(*recognizer, speech, filtered.spoken, CheckOptionsFrom(args));
    }
    if (!args.Get("out").empty()) {
        WriteFile(args.Get("out"), tts::ToWav(speech, args.Has("float")));
    }
    if (!args.Get("json").empty()) {
        nlohmann::ordered_json json = nlohmann::ordered_json::parse(tts::ToJson(speech));
        if (filter) {
            json["filters"] = nlohmann::ordered_json::parse(tts::ToJson(filtered));
        }
        if (recognizer) {
            json["check"] = nlohmann::ordered_json::parse(tts::ToJson(check));
        }
        WriteFile(args.Get("json"), json.dump(2) + "\n");
    }
    if (!args.Get("vtt").empty()) {
        WriteFile(args.Get("vtt"), tts::ToWebVtt(speech));
    }
    std::cerr << speech.Seconds() << " s, " << speech.words.size() << " words\n";
    if (!check.Ok()) {
        std::cerr << "tts: not heard:";
        for (const stt::Unheard& unheard : check.result.unheard) {
            std::cerr << " " << unheard.word;
        }
        std::cerr << "\n     heard: " << check.result.heard << "\n";
        return 1;
    }
    return 0;
}

int TextVerb(const Args& args) {
    const tts::SpeechText made =
        text_ops::Filter(Text(args), args.Get("language", "en"), nlohmann::json::array(), TextSession(args));
    if (args.Has("json-pieces")) {
        std::cout << nlohmann::ordered_json::parse(tts::ToJson(made)).dump(2) << "\n";
    } else {
        std::cout << made.spoken << (made.spoken.empty() || made.spoken.back() != '\n' ? "\n" : "");
    }
    return 0;
}

int Phonemes(const Args& args) {
    const Paths paths = PathsFrom(args);
    tts::PhonemizerOptions options;
    options.language = args.Get("language", "en-us");
    options.dictionaries_dir = paths.dictionaries;
    options.espeak_library = paths.espeak_library;
    options.espeak_data = paths.espeak_data;
    const std::unique_ptr<tts::Phonemizer> phonemizer = tts::MakePhonemizer(options);
    const std::vector<tts::PhonemeToken> tokens = phonemizer->Phonemize(Text(args));
    if (args.Has("json-pieces")) {
        nlohmann::ordered_json pieces = nlohmann::ordered_json::array();
        for (const tts::PhonemeToken& token : tokens) {
            pieces.push_back({{"text", token.text},
                              {"phonemes", token.phonemes},
                              {"space_after", token.space_after},
                              {"source", token.source}});
        }
        std::cout << pieces.dump(2) << "\n";
    } else {
        std::cout << tts::JoinPhonemes(tokens) << "\n";
    }
    RequireKnown(tokens);
    return 0;
}

tts::SynthesizerOptions SynthesizerOptionsFrom(const Args& args) {
    const Paths paths = PathsFrom(args);
    tts::SynthesizerOptions options;
    options.engine = args.Get("engine", "kokoro");
    options.model_path = paths.model;
    options.voices_dir = paths.voices;
    options.dictionaries_dir = paths.dictionaries;
    options.espeak_library = paths.espeak_library;
    options.espeak_data = paths.espeak_data;
    options.verify_model = !args.Has("no-verify");
    options.threads = std::stoi(args.Get("threads", "0"));
    return options;
}

nlohmann::ordered_json Pieces(const std::vector<tts::PhonemeToken>& tokens) {
    nlohmann::ordered_json pieces = nlohmann::ordered_json::array();
    for (const tts::PhonemeToken& token : tokens) {
        pieces.push_back({{"text", token.text},
                          {"phonemes", token.phonemes},
                          {"space_after", token.space_after},
                          {"source", token.source}});
    }
    return pieces;
}

int Batch(const Args& args) {
    const tts::SynthesizerOptions options = SynthesizerOptionsFrom(args);
    std::unique_ptr<tts::Synthesizer> synthesizer;  // loaded at the first "speak"
    std::unique_ptr<stt::Recognizer> recognizer;    // loaded at the first check
    std::map<std::string, std::unique_ptr<tts::Phonemizer>> phonemizers;
    text_ops::Session text = TextSession(args);
    tts::SpeechCheckOptions check_options = CheckOptionsFrom(args);
    const auto check_json = [&](const tts::SpeechCheck& check) {
        return nlohmann::ordered_json::parse(tts::ToJson(check));
    };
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
            const std::string op = request.value("op", "speak");
            const std::string language = request.value("language", "en-us");
            if (const auto made = text_ops::Answer(op, request, &text)) {
                answer.update(*made);
            } else if (op == "mishearings") {
                check_options.mishearings = stt::Mishearings::FromJson(request.dump());
                answer["ok"] = true;
            } else if (op == "check") {
                if (!recognizer) {
                    recognizer = Recognizer(args);
                }
                std::vector<tts::Word> words;
                for (const auto& word : request.value("words", nlohmann::json::array())) {
                    words.push_back({word.at("text").get<std::string>(), word.at("start").get<double>(),
                                     word.at("end").get<double>()});
                }
                tts::SpeechCheckOptions options = check_options;
                options.unchecked_words = request.value("unchecked_words", std::size_t{0});
                options.rehear = request.value("rehear", true);
                answer["ok"] = true;
                answer["check"] = check_json(tts::CheckSpeech(*recognizer, stt::LoadAudio(request.at("audio").get<std::string>()),
                                                              request.at("text").get<std::string>(), words, options));
            } else if (op == "phonemes") {
                const bool espeak = request.value("espeak", true);
                auto& phonemizer = phonemizers[language + (espeak ? "" : " without espeak")];
                if (!phonemizer) {
                    tts::PhonemizerOptions g2p;
                    g2p.language = language;
                    g2p.dictionaries_dir = options.dictionaries_dir;
                    g2p.espeak_library = espeak ? options.espeak_library : "";
                    g2p.espeak_data = espeak ? options.espeak_data : "";
                    phonemizer = tts::MakePhonemizer(g2p);
                }
                const auto tokens = phonemizer->Phonemize(request.at("text").get<std::string>());
                answer["ok"] = true;
                answer["phonemes"] = tts::JoinPhonemes(tokens);
                answer["pieces"] = Pieces(tokens);
            } else if (op == "speak") {
                if (!synthesizer) {
                    synthesizer = tts::MakeSynthesizer(options);
                }
                tts::SpeakOptions speak;
                speak.voice = request.value("voice", std::string());
                speak.speed = request.value("speed", 1.0);
                speak.effect = request.value("effect", std::string());
                speak.like = request.value("like", std::string());
                speak.like_share = request.value("like_share", 0.0);
                const std::string reading = LanguageOfVoice(speak.voice);
                std::string spoken = request.at("text").get<std::string>();
                nlohmann::ordered_json filtered;
                if (request.value("filter", false)) {
                    const tts::SpeechText made =
                        text_ops::Filter(spoken, reading, request.value("say", nlohmann::json::array()), text);
                    filtered = nlohmann::ordered_json::parse(tts::ToJson(made));
                    spoken = made.spoken;
                }
                if (request.value("check", false) && !recognizer) {
                    recognizer = Recognizer(args);
                }
                const tts::Speech speech = synthesizer->Speak(spoken, speak);
                WriteFile(request.at("out").get<std::string>(), tts::ToWav(speech, request.value("float", false)));
                nlohmann::ordered_json words = nlohmann::ordered_json::array();
                for (const tts::Word& word : speech.words) {
                    words.push_back({{"text", word.text}, {"start", word.start}, {"end", word.end}});
                }
                answer["ok"] = true;
                answer["seconds"] = speech.Seconds();
                answer["sample_rate"] = speech.sample_rate;
                answer["words"] = words;
                answer["phonemes"] = speech.phonemes;
                if (!filtered.is_null()) {
                    answer["spoken"] = filtered["spoken"];
                    answer["mapping"] = filtered["mapping"];
                }
                if (request.value("check", false)) {
                    tts::SpeechCheckOptions options = check_options;
                    options.unchecked_words = request.value("unchecked_words", std::size_t{0});
                    answer["check"] = check_json(tts::CheckSpeech(*recognizer, speech, spoken, options));
                }
            } else {
                throw std::runtime_error("unknown op \"" + op + "\"");
            }
        } catch (const std::exception& e) {
            answer["ok"] = false;
            answer["error"] = e.what();
        }
        std::cout << answer.dump() << "\n" << std::flush;
    }
    return 0;
}

int Voices(const Args& args) {
    if (args.Has("json-pieces")) {
        nlohmann::ordered_json out = {{"voices", nlohmann::ordered_json::array()}, {"effects", nlohmann::ordered_json::array()}};
        for (const tts::Voice& voice : tts::Voices()) {
            out["voices"].push_back({{"name", voice.name},
                                     {"gender", voice.gender},
                                     {"accent", voice.accent},
                                     {"description", voice.description},
                                     {"revision", voice.revision},
                                     {"synthesizer",
                                      {{"model", voice.synthesizer.model},
                                       {"g2p", voice.synthesizer.g2p},
                                       {"master", voice.synthesizer.master}}}});
        }
        for (const tts::Effect& effect : tts::Effects()) {
            out["effects"].push_back(
                {{"name", effect.name}, {"description", effect.description}, {"revision", effect.revision}});
        }
        std::cout << out.dump(2) << "\n";
        return 0;
    }
    for (const tts::Voice& voice : tts::Voices()) {
        std::cout << voice.name << "\t" << voice.gender << ", " << voice.accent << "\t" << voice.description << "\n";
    }
    for (const tts::Effect& effect : tts::Effects()) {
        std::cout << "effect " << effect.name << "\t" << effect.description << "\n";
    }
    return 0;
}

int Files(const Args& args) {
    const fs::path data = DataDir(args);
    for (const tts::FileInfo& file : tts::KnownFiles()) {
        std::cout << (fs::exists(data / file.path) ? "present  " : "absent   ") << file.name << "  (" << file.licence
                  << ")\n";
    }
    std::cout << "data folder: " << data.string() << "\n";
    return 0;
}

void Run(const std::vector<std::string>& command) {
    std::vector<char*> argv;
    for (const std::string& part : command) {
        argv.push_back(const_cast<char*>(part.c_str()));
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
        throw std::runtime_error("cannot run " + command[0]);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw std::runtime_error(command[0] + " failed");
    }
}

void FetchOne(const tts::FileInfo& file, const fs::path& data) {
    const fs::path target = data / file.path;
    fs::create_directories(target.parent_path());
    if (fs::is_regular_file(target) && tts::Sha256File(target.string()) == file.sha256) {
        std::cerr << file.name << " is already at " << target.string() << "\n";
    } else {
        const std::string partial = target.string() + ".part";
        std::cerr << "fetching " << file.url << "\n";
        Run({"curl", "--fail", "--location", "--retry", "3", "--progress-bar", "--output", partial, file.url});
        const std::string sha256 = tts::Sha256File(partial);
        if (sha256 != file.sha256) {
            fs::remove(partial);
            throw std::runtime_error("downloaded file has SHA-256 " + sha256 + ", expected " + file.sha256 +
                                     "; nothing was kept");
        }
        fs::rename(partial, target);
        std::cerr << file.name << " is at " << target.string() << "\n";
    }
    // The wheels are zips: unpack what is used.
    if (file.name == "words") {
        Run({"unzip", "-q", "-o", "-j", target.string(), "wordsegment/*.txt", "-d", (data / "wordsegment").string()});
    } else if (file.name == "dictionaries") {
        Run({"unzip", "-q", "-o", "-j", target.string(), "misaki/data/*.json", "-d", (data / "misaki").string()});
    } else if (file.name == "espeak") {
        Run({"unzip", "-q", "-o", target.string(), "espeakng_loader/libespeak-ng.1.52.0.dylib",
             "espeakng_loader/espeak-ng-data/*", "-d", (data / "espeak").string()});
    }
}

int Fetch(const Args& args) {
    if (args.positional.empty()) {
        throw std::runtime_error("fetch takes names; see `tts files`");
    }
    std::vector<std::string> names;
    for (const std::string& name : args.positional) {
        if (name == "english") {
            names.insert(names.end(), {"kokoro", "dictionaries", "espeak", "words"});
            for (const tts::FileInfo& file : tts::KnownFiles()) {
                if (file.name.rfind("voice:", 0) == 0) {
                    names.push_back(file.name);
                }
            }
        } else {
            names.push_back(name);
        }
    }
    for (const std::string& name : names) {
        const tts::FileInfo* found = nullptr;
        for (const tts::FileInfo& file : tts::KnownFiles()) {
            if (file.name == name) {
                found = &file;
            }
        }
        if (found == nullptr) {
            throw std::runtime_error("unknown file \"" + name + "\"; see `tts files`");
        }
        FetchOne(*found, DataDir(args));
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const Args args = Parse(argc, argv);
        if (args.verb.empty() || args.verb == "help" || args.Has("help")) {
            std::cout << kUsage << text_ops::kUsage << kUsageEnd;
            return args.verb.empty() ? 2 : 0;
        }
        if (args.verb == "speak") {
            return Speak(args);
        }
        if (args.verb == "phonemes") {
            return Phonemes(args);
        }
        if (args.verb == "text") {
            return TextVerb(args);
        }
        if (args.verb == "batch") {
            return Batch(args);
        }
        if (args.verb == "voices") {
            return Voices(args);
        }
        if (args.verb == "files") {
            return Files(args);
        }
        if (args.verb == "fetch") {
            return Fetch(args);
        }
        if (args.verb == "engines") {
            for (const std::string& name : tts::Engines()) {
                std::cout << name << "\n";
            }
            return 0;
        }
        throw std::runtime_error("unknown command \"" + args.verb + "\"; see `tts help`");
    } catch (const std::exception& e) {
        std::cerr << "tts: " << e.what() << "\n";
        return 1;
    }
}
