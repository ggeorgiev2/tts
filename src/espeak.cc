// The optional fallback for words in no dictionary: espeak-ng, loaded with dlopen from a path
// the caller gives. espeak-ng is GPL-3.0-or-later; tts neither links nor ships it.
//
// Called the way the Python stack calls it (phonemizer's EspeakBackend with stress marks, kept
// punctuation and "^" as the tie), so the same word gets the same phonemes.
#include "internal.h"

#include <dlfcn.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <regex>
#include <stdexcept>
#include <string>

namespace tts::internal {
namespace {

class DlEspeak : public Espeak {
   public:
    DlEspeak(const std::string& library, const std::string& data) {
        handle_ = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (handle_ == nullptr) {
            throw std::runtime_error("cannot load espeak-ng from " + library + ": " + dlerror());
        }
        initialize_ = reinterpret_cast<Initialize>(Symbol("espeak_Initialize"));
        set_voice_ = reinterpret_cast<SetVoice>(Symbol("espeak_SetVoiceByName"));
        text_to_phonemes_ = reinterpret_cast<TextToPhonemes>(Symbol("espeak_TextToPhonemes"));
        // espeak-ng keeps its data path in a buffer of about 160 bytes: reach a long path through
        // a short link.
        std::string path = data;
        if (path.size() > 120) {
            char pattern[] = "/tmp/tts-espeak-XXXXXX";
            if (mkdtemp(pattern) == nullptr) {
                throw std::runtime_error("cannot make a folder for the espeak-ng data link");
            }
            link_dir_ = pattern;
            path = link_dir_ + "/espeak-ng-data";
            std::filesystem::create_symlink(std::filesystem::absolute(data), path);
        }
        if (initialize_(2 /* synchronous, no playback */, 0, path.c_str(), 0) <= 0) {
            throw std::runtime_error("espeak-ng did not start with data at " + data);
        }
    }

    ~DlEspeak() override {
        if (!link_dir_.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(link_dir_, ignored);
        }
    }

    std::string Ipa(const std::string& text, bool british) override {
        std::lock_guard<std::mutex> lock(mutex_);
        // The voice is set every time: the library keeps one voice for the whole process.
        const char* voice = british ? "gmw/en" : "gmw/en-US";
        if (set_voice_(voice) != 0) {
            throw std::runtime_error(std::string("espeak-ng has no voice ") + voice);
        }
        // UTF-8 in; IPA out with U+0361 as the tie within one sound.
        const int phoneme_mode = 0x02 | (0x01 << 7) | (0x0361 << 8);
        std::string out;
        const void* cursor = text.c_str();
        while (cursor != nullptr) {
            const char* piece = text_to_phonemes_(&cursor, 1, phoneme_mode);
            if (piece != nullptr && *piece != '\0') {
                if (!out.empty()) {
                    out += ' ';
                }
                out += piece;
            }
        }
        // phonemizer's clean-up: one line, single spaces, no stray separators.
        for (char& c : out) {
            if (c == '\n') {
                c = ' ';
            }
        }
        out = Trim(out);
        out = ReplaceAll(out, "  ", " ");
        static const std::regex underscores("_+");
        out = std::regex_replace(out, underscores, "_");
        out = ReplaceAll(out, "_ ", " ");
        std::string joined;
        std::size_t at = 0;
        while (at <= out.size()) {
            std::size_t end = out.find(' ', at);
            if (end == std::string::npos) {
                end = out.size();
            }
            joined += Trim(out.substr(at, end - at));
            joined += ' ';
            at = end + 1;
        }
        joined = ReplaceAll(joined, "\xCD\xA1", "^");
        return Trim(joined);
    }

   private:
    using Initialize = int (*)(int, int, const char*, int);
    using SetVoice = int (*)(const char*);
    using TextToPhonemes = const char* (*)(const void**, int, int);

    void* Symbol(const char* name) {
        void* symbol = dlsym(handle_, name);
        if (symbol == nullptr) {
            throw std::runtime_error(std::string("espeak-ng library lacks ") + name);
        }
        return symbol;
    }

    static std::string Trim(const std::string& s) {
        const std::size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) {
            return "";
        }
        return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
    }

    static std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
        for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) {
            s.replace(at, from.size(), to);
        }
        return s;
    }

    void* handle_ = nullptr;
    Initialize initialize_ = nullptr;
    SetVoice set_voice_ = nullptr;
    TextToPhonemes text_to_phonemes_ = nullptr;
    std::string link_dir_;
    std::mutex mutex_;
};

// espeak-ng has one state for the whole process: it is started once and shared.
class SharedEspeak : public Espeak {
   public:
    explicit SharedEspeak(Espeak* shared) : shared_(shared) {}
    std::string Ipa(const std::string& text, bool british) override { return shared_->Ipa(text, british); }

   private:
    Espeak* shared_;
};

}  // namespace

std::unique_ptr<Espeak> LoadEspeak(const std::string& library, const std::string& data) {
    if (library.empty()) {
        return nullptr;
    }
    static std::mutex mutex;
    static Espeak* shared = nullptr;
    static std::string shared_library;
    std::lock_guard<std::mutex> lock(mutex);
    if (shared == nullptr) {
        shared = new DlEspeak(library, data);
        shared_library = library;
    } else if (shared_library != library) {
        throw std::runtime_error("espeak-ng is already loaded from " + shared_library);
    }
    return std::make_unique<SharedEspeak>(shared);
}


}  // namespace tts::internal
