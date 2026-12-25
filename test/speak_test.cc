// Real synthesis with the pinned Kokoro model and voices (325 MB, fetched once).
#include "tts/tts.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

namespace {

std::string Runfile(const char* variable) {
    const char* value = std::getenv(variable);
    EXPECT_NE(value, nullptr) << variable;
    return std::string(std::getenv("TEST_SRCDIR")) + "/" + (value != nullptr ? value : "");
}

tts::SynthesizerOptions Options(bool espeak) {
    tts::SynthesizerOptions options;
    options.model_path = Runfile("TTS_TEST_MODEL");
    options.voices_dir = std::filesystem::path(Runfile("TTS_TEST_VOICE")).parent_path().string();
    options.dictionaries_dir = std::filesystem::path(Runfile("TTS_TEST_US_GOLD")).parent_path().string();
    if (espeak) {
        options.espeak_library = Runfile("TTS_TEST_ESPEAK_LIBRARY");
        options.espeak_data = std::filesystem::path(Runfile("TTS_TEST_ESPEAK_PHONTAB")).parent_path().string();
    }
    return options;
}

tts::Synthesizer& Shared() {
    static const std::unique_ptr<tts::Synthesizer> synthesizer = tts::MakeSynthesizer(Options(true));
    return *synthesizer;
}

tts::SpeakOptions Voice(const std::string& name) {
    tts::SpeakOptions options;
    options.voice = name;
    return options;
}

double Rms(const std::vector<float>& samples) {
    double sum = 0.0;
    for (float sample : samples) {
        sum += static_cast<double>(sample) * sample;
    }
    return samples.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(samples.size()));
}

constexpr char kText[] =
    "The quick brown fox jumps over the lazy dog. Tobin left this ladder at the office, and nothing on this tray "
    "is baked.";

TEST(SpeakTest, ASentenceComesOutAsSpeechWithEveryWordTimed) {
    const tts::Speech speech = Shared().Speak(kText, Voice("heart"));
    EXPECT_EQ(speech.sample_rate, 24000);
    // The Python stack (kokoro 0.9.4, same voice) gave 7.75 s for a text with four other words of as
    // many phonemes (see timing_test), with the engine's silence of about 0.3 s before the speech and
    // up to 0.9 s after it; that silence is trimmed to 50 ms each side.
    EXPECT_GT(speech.Seconds(), 6.0);
    EXPECT_LT(speech.Seconds(), 7.75);
    EXPECT_LT(speech.words.front().start, 0.15);
    EXPECT_LT(speech.Seconds() - speech.words.back().end, 0.1);
    EXPECT_GT(Rms(speech.samples), 0.02);
    EXPECT_EQ(speech.phonemes,
              "ðə kwˈɪk bɹˈWn fˈɑks ʤˈʌmps ˈOvəɹ ðə lˈAzi dˈɔɡ. tˈɑbɪn lˈɛft ðɪs lˈædəɹ æt ði ˈɔfəs, ænd nˈʌθɪŋ ˌɔn "
              "ðɪs tɹˈA ɪz bˈAkt.");
    ASSERT_EQ(speech.words.size(), 23u);
    EXPECT_EQ(speech.words.front().text, "The");
    EXPECT_EQ(speech.words.back().text, "baked");
    double last = 0.0;
    for (const tts::Word& word : speech.words) {
        EXPECT_GE(word.start, last - 1e-9) << word.text;
        EXPECT_GT(word.end, word.start) << word.text;
        EXPECT_LE(word.end, speech.Seconds() + 1e-9) << word.text;
        last = word.end;
    }
    // "fox" as the Python stack timed it in the same first sentence: 0.9875 to 1.4375 s, which is
    // 0.45 s long and 0.69 s after "The" starts.
    EXPECT_NEAR(speech.words[3].end - speech.words[3].start, 0.45, 0.15);
    EXPECT_NEAR(speech.words[3].start - speech.words[0].start, 0.69, 0.15);
    EXPECT_EQ(speech.identity.engine, "kokoro");
    EXPECT_EQ(speech.identity.model_sha256, "651ea8291843a92276a4a003581a215cb07d15e47dde6fcfb1b768f9a1682054");
}

TEST(SpeakTest, TheSameInputGivesTheSameSamples) {
    const tts::Speech a = Shared().Speak("Nothing on this tray is baked.", Voice("heart"));
    const tts::Speech b = Shared().Speak("Nothing on this tray is baked.", Voice("heart"));
    EXPECT_EQ(a.samples, b.samples);
}

TEST(SpeakTest, SpeedVoiceAndEffectChangeTheSpeech) {
    const tts::Speech normal = Shared().Speak("Nothing on this tray is baked.", Voice("heart"));
    EXPECT_EQ(normal.identity.voice, "heart@1");
    tts::SpeakOptions fast = Voice("heart");
    fast.speed = 1.5;
    EXPECT_LT(Shared().Speak("Nothing on this tray is baked.", fast).Seconds(), normal.Seconds() * 0.85);
    // A British voice reads with British rules.
    const tts::Speech george = Shared().Speak("Nothing on this tray is baked.", Voice("george"));
    EXPECT_NE(george.samples, normal.samples);
    EXPECT_NE(george.phonemes, normal.phonemes);
    // An effect keeps the word times and changes the sound; its length is the same but for the
    // trimmed edges.
    tts::SpeakOptions deep = Voice("heart");
    deep.effect = "deep";
    const tts::Speech deeper = Shared().Speak("Nothing on this tray is baked.", deep);
    EXPECT_EQ(deeper.identity.voice, "heart@1+deep@1");
    EXPECT_NEAR(deeper.Seconds(), normal.Seconds(), 0.1);
    EXPECT_NE(deeper.samples, normal.samples);
    ASSERT_EQ(deeper.words.size(), normal.words.size());
    EXPECT_NEAR(deeper.words.back().end - deeper.words.front().start,
                normal.words.back().end - normal.words.front().start, 1e-6);
    EXPECT_GT(Rms(deeper.samples), 0.02);
}

TEST(SpeakTest, AReaderPlaysAnotherPersonInATaggedSpan) {
    const std::string plain = "Did you mention that to the gardener? Yes.";
    const std::string tagged =
        "Did you mention that to the gardener? <voice like=\"george\" share=\"0.35\">Yes.</voice>";
    const tts::Speech whole = Shared().Speak(plain, Voice("heart"));
    const tts::Speech parts = Shared().Speak(tagged, Voice("heart"));
    EXPECT_EQ(parts.identity.voice, "heart@1 | heart@1~george@1:0.35 | parts@1");
    // Every word, in order, its times rising across the join, the pause where the voice changes.
    ASSERT_EQ(parts.words.size(), whole.words.size());
    for (std::size_t i = 0; i < parts.words.size(); ++i) {
        EXPECT_EQ(parts.words[i].text, whole.words[i].text);
        EXPECT_LE(parts.words[i].end, parts.Seconds() + 1e-9);
        if (i > 0) {
            EXPECT_GE(parts.words[i].start, parts.words[i - 1].end - 1e-9);
        }
    }
    EXPECT_GE(parts.words.back().start - parts.words[parts.words.size() - 2].end,
              tts::kVoiceChangePauseSeconds - 1e-9);
    // The engine's own silence at the join is trimmed: the clip is barely longer than the text
    // said in one voice, not a second of silence longer per change.
    EXPECT_LT(parts.Seconds(), whole.Seconds() + tts::kVoiceChangePauseSeconds + 0.6);
    // The played person sounds different from the reader saying the same word.
    tts::SpeakOptions played = Voice("heart");
    played.like = "george";
    played.like_share = 0.35;
    EXPECT_NE(Shared().Speak("Yes.", played).samples, Shared().Speak("Yes.", Voice("heart")).samples);
    EXPECT_EQ(Shared().Speak(tagged, Voice("heart")).samples, parts.samples);
    // With no share, a woman's voice takes 35% of a man's.
    played.like_share = 0.0;
    EXPECT_EQ(Shared().Speak("Yes.", played).identity.voice, "heart@1~george@1:0.35");
    played.like_share = 1.5;
    EXPECT_THROW(Shared().Speak("Yes.", played), std::runtime_error);
}

TEST(SpeakTest, AHeldWordIsLengthenedInPlaceAndLaterWordsMoveWithIt) {
    const std::string plain = "Ask the gardener and remind him that path has reopened, uh dadada, she has finished.";
    const std::string held =
        "Ask the gardener and remind him that path has reopened, <level from=\"0.8\"><hold seconds=\"0.55\">uh</hold> "
        "dadada,</level> she has finished.";
    const tts::Speech whole = Shared().Speak(plain, Voice("heart"));
    const tts::Speech speech = Shared().Speak(held, Voice("heart"));
    ASSERT_EQ(speech.words.size(), whole.words.size());
    ASSERT_EQ(speech.holds.size(), 1u);
    const tts::Hold& hold = speech.holds[0];
    EXPECT_EQ(hold.text, "uh");
    EXPECT_EQ(speech.words[hold.word].text, "uh");
    EXPECT_LE(hold.factor, tts::kMaxHoldFactor + 1e-9);
    EXPECT_GT(hold.seconds, hold.own_seconds);
    const double added = hold.seconds - hold.own_seconds;
    // The end is cut on a 10 ms step after the last sound, so the length may differ by one.
    EXPECT_NEAR(speech.Seconds() - whole.Seconds(), added, 0.0101);
    // Words before the hold keep their times; every word after it moves by what was added.
    for (std::size_t i = 0; i < speech.words.size(); ++i) {
        EXPECT_EQ(speech.words[i].text, whole.words[i].text);
        const double shift = i > hold.word ? added : 0.0;
        EXPECT_NEAR(speech.words[i].start, whole.words[i].start + shift, 0.002) << speech.words[i].text;
    }
    EXPECT_NEAR(speech.words[hold.word].end, whole.words[hold.word].end + added, 0.002);
    // The level span is quieter than the same words unmarked.
    const auto span = [](const tts::Speech& s, std::size_t first, std::size_t last) {
        const auto a = static_cast<long>(s.words[first].start * s.sample_rate);
        const auto b = static_cast<long>(s.words[last].end * s.sample_rate);
        return Rms(std::vector<float>(s.samples.begin() + a, s.samples.begin() + b));
    };
    const std::size_t filler = hold.word + 1;
    EXPECT_NEAR(span(speech, filler, filler) / span(whole, filler, filler), 0.8, 0.03);
    // Inside a voice span too, and the JSON reports the hold.
    const tts::Speech tagged = Shared().Speak(
        "Yes. <voice like=\"george\">Late, <hold seconds=\"0.5\">uh</hold> tired.</voice>", Voice("heart"));
    ASSERT_EQ(tagged.holds.size(), 1u);
    EXPECT_EQ(tagged.words[tagged.holds[0].word].text, "uh");
    EXPECT_NE(tts::ToJson(tagged).find("\"holds\""), std::string::npos);
    EXPECT_THROW(Shared().Speak("<hold seconds=\"0.5\">uh dadada</hold>", Voice("heart")), std::runtime_error);
    EXPECT_THROW(Shared().Speak("<hold seconds=\"lots\">uh</hold>", Voice("heart")), std::runtime_error);
}

TEST(SpeakTest, ASkipPassesOverItsWordsWithAHesitationAndAFiller) {
    const std::string text =
        "Ask the gardener and remind him that that path has reopened <skip word=\"dah\">in the North-East; that we "
        "are walking East-North-East, and that</skip> she has planted altogether seven roses.";
    const tts::Speech speech = Shared().Speak(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "hesitant");
    EXPECT_EQ(skip.place, "middle");
    EXPECT_EQ(skip.hesitation, "uh");
    EXPECT_LE(skip.factor, tts::kMaxSkipHoldFactor + 0.01);
    EXPECT_GE(skip.seconds, skip.own_seconds);
    // The words are the text as read: no skipped word, no hesitation, no filler.
    std::string read;
    for (const tts::Word& word : speech.words) {
        read += word.text + " ";
    }
    EXPECT_EQ(read.find("North"), std::string::npos) << read;
    EXPECT_EQ(read.find("dadada"), std::string::npos) << read;
    EXPECT_EQ(read.find("uh"), std::string::npos) << read;
    // In order: the hesitation, a silent pause of kHesitationPauseSeconds, the filler.
    const auto reopened = std::find_if(speech.words.begin(), speech.words.end(),
                                          [](const tts::Word& w) { return w.text == "reopened"; });
    ASSERT_NE(reopened, speech.words.end());
    EXPECT_GE(skip.start + 1e-6, reopened->end);
    EXPECT_NEAR(skip.pause_start, skip.hesitation_end, 0.07);
    EXPECT_NEAR(skip.pause_end - skip.pause_start, 0.2, 0.001);
    EXPECT_NEAR(skip.filler_start, skip.pause_end, 1e-6);
    EXPECT_NEAR(skip.start, skip.pause_before_start, 1e-6);
    EXPECT_NEAR(skip.pause_before_end - skip.pause_before_start, 0.2, 0.001);
    EXPECT_NEAR(skip.hesitation_start, skip.pause_before_end, 0.07);
    for (const auto& [from, to] : {std::pair{skip.pause_before_start, skip.pause_before_end},
                                   std::pair{skip.pause_start, skip.pause_end}}) {
        const auto first = static_cast<std::size_t>(std::lround(from * speech.sample_rate));
        const auto last = static_cast<std::size_t>(std::lround(to * speech.sample_rate));
        float loudest = 0.0f;
        for (std::size_t i = first + 1; i + 1 < last; ++i) {
            loudest = std::max(loudest, std::abs(speech.samples[i]));
        }
        EXPECT_LT(loudest, 1e-4f);
    }
    EXPECT_GT(skip.filler_end, skip.filler_start);
    EXPECT_LE((reopened + 1)->start, skip.end + 0.6);
    EXPECT_GE((reopened + 1)->start, skip.end);
    EXPECT_EQ((reopened + 1)->text, "she");
    EXPECT_NE(tts::ToJson(speech).find("\"skips\""), std::string::npos);
    EXPECT_TRUE(speech.holds.empty());
    // The same input gives the same samples.
    EXPECT_EQ(Shared().Speak(text, Voice("bella")).samples, speech.samples);
}

TEST(SpeakTest, ASkipAtTheEndIsPlainAndClosesTheSentence) {
    const tts::Speech speech = Shared().Speak(
        "We had planted seven white roses at the far end of this other garden; <skip word=\"dah\">that this "
        "garden was reopening in the N.E.</skip>",
        Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    EXPECT_EQ(speech.skips[0].type, "plain");
    EXPECT_EQ(speech.skips[0].place, "end");
    EXPECT_TRUE(speech.skips[0].hesitation.empty());
    EXPECT_EQ(speech.words.back().text, "garden");
    EXPECT_GT(speech.skips[0].filler_start, speech.words.back().end - 1e-6);
}

// Inside another person's voice the reader keeps playing them through the skip: the skip is in
// the blend, said differently from the reader's own voice.
TEST(SpeakTest, InsideAnotherPersonsVoiceTheSkipIsInTheBlend) {
    const std::string text =
        "Tell him that that path has reopened <skip word=\"dah\">in the North-East; and that</skip> she has "
        "planted seven roses.";
    tts::SpeakOptions played = Voice("bella");
    played.like = "george";
    const tts::Speech own = Shared().Speak(text, Voice("bella"));
    const tts::Speech blend = Shared().Speak(text, played);
    ASSERT_EQ(own.skips.size(), 1u);
    ASSERT_EQ(blend.skips.size(), 1u);
    EXPECT_EQ(blend.skips[0].hesitation, own.skips[0].hesitation);
    const auto from = [](const tts::Speech& s) { return static_cast<long>(std::lround(s.skips[0].start * s.sample_rate)); };
    const long n = static_cast<long>(std::lround(std::min(own.skips[0].end - own.skips[0].start,
                                                          blend.skips[0].end - blend.skips[0].start) *
                                                 own.sample_rate)) - 2;
    ASSERT_GT(n, 1000);
    long same = 0;
    for (long i = 0; i < n; ++i) {
        same += blend.samples[static_cast<std::size_t>(from(blend) + i)] ==
                own.samples[static_cast<std::size_t>(from(own) + i)];
    }
    EXPECT_LT(same, n / 2);
    // Around it the voice is the blend.
    EXPECT_NE(blend.samples, own.samples);
    EXPECT_EQ(blend.words.size(), own.words.size());
}

namespace {
// The RMS of `speech` from `from` to `to` seconds.
double RmsBetween(const tts::Speech& speech, double from, double to) {
    const auto a = static_cast<long>(std::lround(from * speech.sample_rate));
    const auto b = static_cast<long>(std::lround(to * speech.sample_rate));
    return Rms(std::vector<float>(speech.samples.begin() + a, speech.samples.begin() + b));
}
double Db(double ratio) { return 20.0 * std::log10(ratio); }

// The speech starts and ends 50 ms from its first and last sound: the quiet "s" that ends "Yes" has
// faded out before the cut, and no silence is left after it.
TEST(SpeakTest, TheEdgesAreCutWhereTheSoundHasFaded) {
    const tts::Speech speech = Shared().Speak("Did you see the ferry leave? Yes.", Voice("bella"));
    const double end = speech.Seconds();
    EXPECT_LT(Db(RmsBetween(speech, 0.0, 0.04)), -55.0);
    EXPECT_GT(Db(RmsBetween(speech, 0.05, 0.1)), -55.0);
    EXPECT_LT(Db(RmsBetween(speech, end - 0.04, end)), -55.0);
    EXPECT_GT(Db(RmsBetween(speech, end - 0.075, end - 0.045)), -60.0);
    ASSERT_FALSE(speech.words.empty());
    EXPECT_EQ(speech.words.back().text, "Yes");
    EXPECT_LE(speech.words.back().end, end + 1e-9);
}

}  // namespace

// Every filler at the reading's level: a plain one muttered at about 0.17 s a syllable (yada has
// two to a repetition), a hesitant one at the voice's own pace; two skips in one text each said
// so, and no word ending in a pause.
TEST(SpeakTest, EachFillerIsSaidAtTheReadingsLevel) {
    for (const char* word : {"dah", "blah", "yada"}) {
        const std::string text = std::string("Tell the gardener and all his friends that path has gone <skip word=\"") + word +
                                 "\" repetitions=\"3\">in the North-East and that</skip> she has carried eight baskets, "
                                 "and <skip type=\"plain\" word=\"dah\" repetitions=\"4\">we are walking home</skip> "
                                 "now at full speed.";
        const tts::Speech speech = Shared().Speak(text, Voice("bella"));
        ASSERT_EQ(speech.skips.size(), 2u) << word;
        // The reading's level: its median word.
        std::vector<double> levels;
        for (const tts::Word& w : speech.words) {
            levels.push_back(RmsBetween(speech, w.start, w.end));
        }
        std::sort(levels.begin(), levels.end());
        const double reading = levels[levels.size() / 2];
        for (const tts::Skip& skip : speech.skips) {
            const int syllables = skip.repetitions * (skip.word == "yada" ? 2 : 1);
            const double pace = (skip.filler_end - skip.filler_start) / syllables;
            const bool comma = skip.phonemes.find(',') != std::string::npos;
            if (skip.type == "plain") {
                // A comma's pause inside "yada, yada-yada" is not a syllable: it may lengthen the span.
                EXPECT_GE(pace, 0.14) << skip.word;
                EXPECT_LE(pace, comma ? 0.30 : 0.21) << skip.word;
            } else {
                EXPECT_GE(pace, 0.08) << skip.word;
                EXPECT_LE(pace, 0.35) << skip.word;
            }
            const double under = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) / reading);
            EXPECT_GT(under, -4.0) << skip.word << " " << under;
            EXPECT_LT(under, 2.0) << skip.word << " " << under;
            // The word before the skip ends where the skip (its pause, or the filler) starts.
            for (const tts::Word& w : speech.words) {
                if (w.start < skip.start) {
                    EXPECT_LE(w.end, skip.start + 1e-6) << w.text;
                }
            }
        }
        EXPECT_LT(speech.skips[0].end, speech.skips[1].start) << word;
        EXPECT_EQ(speech.skips[1].type, "plain");
    }
}

// A skip that is a voice part of its own (only the skip, in the reader's voice) is not levelled
// as speech: it is never the reference, and its filler stays under the voices around it.
TEST(SpeakTest, ASkipAloneBetweenVoicesIsNotLevelledAsSpeech) {
    const std::string voice = "<voice like=\"george\" share=\"0.35\">Yes, I did water them all in the morning.</voice>";
    const tts::Speech alone = Shared().Speak(voice, Voice("bella"));
    // First: the george part keeps its own level, not the filler's.
    const tts::Speech first = Shared().Speak(
        "<skip type=\"plain\" word=\"dah\" repetitions=\"3\">and so on and so on</skip> " + voice, Voice("bella"));
    ASSERT_EQ(first.skips.size(), 1u);
    ASSERT_FALSE(first.words.empty());
    const double a = RmsBetween(alone, alone.words.front().start, alone.words.back().end);
    const double b = RmsBetween(first, first.words.front().start, first.words.back().end);
    EXPECT_NEAR(Db(b / a), 0.0, 0.5);
    // Between two voices: the filler is not raised to them.
    const tts::Speech between = Shared().Speak(
        voice + " <skip type=\"plain\" word=\"dah\" repetitions=\"3\">and so on and so on</skip> "
                "<voice like=\"fable\" share=\"0.35\">No, I never did.</voice>",
        Voice("bella"));
    ASSERT_EQ(between.skips.size(), 1u);
    const tts::Skip& skip = between.skips[0];
    const double filler = RmsBetween(between, skip.filler_start, skip.filler_end);
    const double around = RmsBetween(between, between.words.front().start, between.words.back().end);
    EXPECT_LT(Db(filler / around), -5.0);
}

// A level inside a voice span is heard, and it quietens nothing outside its own words.
TEST(SpeakTest, ALevelIsNotUndoneWhereTheVoicesAreMatched) {
    const std::string call = "Water the roses.";
    const auto ends = [](const tts::Speech& s) {  // the levels of "Now listen." and the call
        return std::pair{RmsBetween(s, s.words[0].start, s.words[1].end), RmsBetween(s, s.words[2].start, s.words[4].end)};
    };
    const auto say = [&](const std::string& first, const std::string& second) {
        const tts::Speech s = Shared().Speak(first + " <voice like=\"george\">" + second + "</voice>", Voice("bella"));
        EXPECT_EQ(s.words.size(), 5u);
        return ends(s);
    };
    const auto quiet = [](const std::string& text) { return "<level from=\"0.5\">" + text + "</level>"; };
    const auto [reader, played] = say("Now listen.", call);
    const auto [reader1, played1] = say("Now listen.", quiet(call));
    EXPECT_NEAR(reader1 / reader, 1.0, 0.02);
    EXPECT_NEAR(played1 / played, 0.5, 0.05);
    const auto [reader2, played2] = say(quiet("Now listen."), call);
    EXPECT_NEAR(reader2 / reader, 0.5, 0.05);
    EXPECT_NEAR(played2 / played, 1.0, 0.05);
}

TEST(SpeakTest, ALoudLevelStaysWithinFullScale) {
    const tts::Speech speech = Shared().Speak("<level from=\"4\">Nothing is baked.</level>", Voice("bella"));
    float peak = 0.0f;
    for (float sample : speech.samples) {
        peak = std::max(peak, std::abs(sample));
    }
    EXPECT_LE(peak, 1.0f);
    EXPECT_GT(peak, 0.9f);
}

// The narrator is slowed as a tape is: the lengths a text asks for are those of the finished clip.
TEST(SpeakTest, LengthsAreTheFinishedClipsInASlowedVoice) {
    const tts::Speech held = Shared().Speak("She was late, <hold seconds=\"0.55\">uh</hold> and tired.", Voice("narrator"));
    ASSERT_EQ(held.holds.size(), 1u);
    EXPECT_FALSE(held.holds[0].clamped);
    EXPECT_NEAR(held.holds[0].seconds, 0.55, 0.02);
    const tts::Speech skipped = Shared().Speak(
        "The path has closed <skip word=\"dah\" repetitions=\"3\">in the North-East</skip> she has finished.", Voice("narrator"));
    ASSERT_EQ(skipped.skips.size(), 1u);
    const tts::Skip& skip = skipped.skips[0];
    EXPECT_NEAR(skip.pause_end - skip.pause_start, 0.2, 0.002);
    EXPECT_NEAR(skip.pause_before_end - skip.pause_before_start, 0.2, 0.002);
    EXPECT_NEAR(skip.seconds, 0.55, 0.02);
}

// What a cache is keyed on: a revision for each thing the text uses, and none for plain text.
TEST(SpeakTest, TheIdentityNamesWhatTheTextUsesAndPlainTextIsUnchanged) {
    const auto identity = [](const std::string& text) { return Shared().Speak(text, Voice("bella")).identity.voice; };
    EXPECT_EQ(identity("Gone."), "bella@1");
    EXPECT_EQ(identity("a < b [gone](/ɡˈɔn/)."), "bella@1");
    EXPECT_EQ(identity("<voice like=\"george\">Gone.</voice>"), "bella@1~george@1:0.35");  // one part: nothing joined
    EXPECT_EQ(identity("<level from=\"0.8\">Gone.</level>"), std::string("bella@1+marks@") + tts::kMarksRevision);
    EXPECT_EQ(identity("Gone <skip word=\"dah\" repetitions=\"2\">far away</skip>"),
              std::string("bella@1+marks@") + tts::kMarksRevision + "+skip@" + tts::kSkipRevision);
    EXPECT_EQ(identity("Gone. <voice like=\"george\"><level from=\"0.8\">Yes.</level></voice>"),
              std::string("bella@1 | bella@1~george@1:0.35+marks@") + tts::kMarksRevision + " | parts@" +
                  tts::kPartsRevision);
}

TEST(SpeakTest, SignsAndCurlyQuotesAroundMarksAreNotWords) {
    const tts::Speech euro = Shared().Speak("He was paid \u20ac5 <hold seconds=\"0.5\">then</hold> left.", Voice("bella"));
    ASSERT_EQ(euro.holds.size(), 1u);
    EXPECT_EQ(euro.words[euro.holds[0].word].text, "then");
    const tts::Speech pound = Shared().Speak("He was paid \u00a35 <hold seconds=\"0.5\">then</hold> left.", Voice("bella"));
    ASSERT_EQ(pound.holds.size(), 1u);
    EXPECT_EQ(pound.words[pound.holds[0].word].text, "then");
    for (const char* text : {"He said <hold seconds=\"0.6\">\u201cno\u201d</hold> to it.",
                             "He said \u201c<hold seconds=\"0.6\">no</hold>\u201d to it."}) {
        const tts::Speech speech = Shared().Speak(text, Voice("bella"));
        ASSERT_EQ(speech.holds.size(), 1u) << text;
        EXPECT_EQ(speech.words[speech.holds[0].word].text, "no") << text;
        EXPECT_EQ(speech.words.size(), 5u) << text;  // He said no to it: the quotes are not words
    }
    // The library's own attribute on a level is not the caller's.
    EXPECT_THROW(Shared().Speak("Gone <level from=\"0.8\" skip=\"0\">far away</level> now.", Voice("bella")),
                 std::runtime_error);
}

TEST(SpeakTest, AQuoteOrDashLeftBetweenVoicesDoesNotMakeThemQuieter) {
    const std::string call = "<voice like=\"george\">Water the roses.</voice>";
    const std::string yes = "<voice like=\"fable\">Yes, at once.</voice>";
    const double quote = Rms(Shared().Speak("<voice like=\"george\">\u201cWater the roses.</voice>\u201d",
                                            Voice("bella")).samples);
    EXPECT_NEAR(quote / Rms(Shared().Speak(call, Voice("bella")).samples), 1.0, 0.2);
    const double dash = Rms(Shared().Speak(call + " \u2014 " + yes, Voice("bella")).samples);
    EXPECT_NEAR(dash / Rms(Shared().Speak(call + " " + yes, Voice("bella")).samples), 1.0, 0.2);
}

TEST(SpeakTest, AVoiceSpanAroundNothingSaysNothingAsAnEmptyTextDoes) {
    for (const char* text : {"<voice like=\"george\"></voice>", "<voice like=\"george\">   </voice>"}) {
        const tts::Speech speech = Shared().Speak(text, Voice("bella"));
        EXPECT_TRUE(speech.words.empty()) << text;
        EXPECT_TRUE(speech.samples.empty()) << text;
    }
}

TEST(SpeakTest, TheNarratorIsMadeFromTheInventoryAndItsWordsStayInItsAudio) {
    const tts::Speech narrator = Shared().Speak("Nothing on this tray is baked.", Voice("narrator"));
    EXPECT_EQ(narrator.identity.voice, "narrator@1");
    ASSERT_EQ(narrator.words.size(), 6u);
    EXPECT_LE(narrator.words.back().end, narrator.Seconds() + 1e-9);
    EXPECT_GT(narrator.words.back().end, narrator.Seconds() * 0.7);
    EXPECT_GT(Rms(narrator.samples), 0.02);
    float peak = 0.0f;
    for (float sample : narrator.samples) {
        peak = std::max(peak, std::abs(sample));
    }
    EXPECT_LE(peak, 0.95f + 1e-4f);
    EXPECT_EQ(Shared().Speak("Nothing on this tray is baked.", Voice("narrator")).samples, narrator.samples);
}

TEST(SpeakTest, ParagraphsFollowEachOtherAndWordTimesKeepRising) {
    const tts::Speech speech = Shared().Speak("First line here.\nSecond line there.", Voice("heart"));
    ASSERT_EQ(speech.words.size(), 6u);
    EXPECT_GT(speech.words[3].start, speech.words[2].end - 1e-9);
    EXPECT_NE(speech.phonemes.find('\n'), std::string::npos);
}

TEST(SpeakTest, PhonemesCanBeSpokenAsGiven) {
    const tts::Speech speech = Shared().SpeakPhonemes("həlˈO wˈɜɹld.", Voice("heart"));
    EXPECT_GT(speech.Seconds(), 0.5);
    EXPECT_TRUE(speech.words.empty());
    EXPECT_THROW(Shared().SpeakPhonemes(std::string(600, 'a'), Voice("heart")), std::runtime_error);
}

TEST(SpeakTest, MistakesAreRefusedWithAReason) {
    EXPECT_THROW(Shared().Speak("Hello.", Voice("no_such_voice")), std::runtime_error);
    EXPECT_THROW(Shared().Speak("Hello.", Voice("af_heart")), std::runtime_error);  // the engine's name, not ours
    EXPECT_THROW(Shared().Speak("Hello.", tts::SpeakOptions{}), std::runtime_error);
    tts::SpeakOptions effect = Voice("heart");
    effect.effect = "no_such_effect";
    EXPECT_THROW(Shared().Speak("Hello.", effect), std::runtime_error);
    tts::SpeakOptions stopped = Voice("heart");
    stopped.speed = 0.0;
    EXPECT_THROW(Shared().Speak("Hello.", stopped), std::runtime_error);
    const auto without = tts::MakeSynthesizer(Options(false));
    try {
        without->Speak("Call Zyxqvort now.", Voice("heart"));
        FAIL() << "expected a throw";
    } catch (const std::runtime_error& e) {
        EXPECT_NE(std::string(e.what()).find("Zyxqvort"), std::string::npos) << e.what();
    }
    tts::SynthesizerOptions missing = Options(false);
    missing.model_path = "/no/such/model.onnx";
    EXPECT_THROW(tts::MakeSynthesizer(missing), std::runtime_error);
}

TEST(SpeakTest, OutputFormats) {
    const tts::Speech speech = Shared().Speak("Nothing is baked.", Voice("heart"));
    const std::string wav = tts::ToWav(speech);
    EXPECT_EQ(wav.substr(0, 4), "RIFF");
    EXPECT_EQ(wav.size(), 44 + speech.samples.size() * 2);
    const nlohmann::json json = nlohmann::json::parse(tts::ToJson(speech));
    EXPECT_EQ(json.at("words").size(), 3u);
    EXPECT_EQ(json.at("words")[0].at("text"), "Nothing");
    EXPECT_EQ(json.at("identity").at("engine"), "kokoro");
    EXPECT_EQ(tts::ToWebVtt(speech).substr(0, 6), "WEBVTT");
}

// Where pinned sounds were listened to and are compared: macOS on Apple silicon.
#if defined(__APPLE__) && defined(__aarch64__)
constexpr bool kPinnedPlatform = true;
#else
constexpr bool kPinnedPlatform = false;
#endif

// A fingerprint of samples as 16-bit PCM (FNV-1a over the little-endian bytes): the same as the
// fingerprint of a 16-bit WAV of them.
std::uint64_t Fingerprint(const std::vector<float>& samples) {
    std::uint64_t h = 1469598103934665603ull;
    for (float v : samples) {
        const auto q = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
        for (int k = 0; k < 2; ++k) {
            h ^= static_cast<std::uint8_t>((q >> (8 * k)) & 0xff);
            h *= 1099511628211ull;
        }
    }
    return h;
}

// Pinned (see README, "Pinned sounds"): a plain skip at the end of a span in another person's
// voice: dah five times, muttered, in the blend, at the reading's loudness.
TEST(SpeakTest, PinnedPlainSkipAtTheEndOfAnotherPersonsVoice) {
    if (!kPinnedPlatform) {
        GTEST_SKIP() << "pinned sounds are compared on macOS on Apple silicon only (README, \"Pinned sounds\")";
    }
    const std::string text =
        "What did the keeper ask you to do? <voice like=\"george\" share=\"0.35\">He asked me to walk down to "
        "the harbour and find out from the ferryman whether the last boat had left, and if it had, <skip "
        "type=\"plain\" word=\"dah\" repetitions=\"5\">to come straight back before the lamps were lit.</skip>"
        "</voice>";
    const tts::Speech speech = Shared().Speak(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "plain");
    EXPECT_EQ(skip.word, "dah");
    EXPECT_EQ(skip.repetitions, 5);
    EXPECT_EQ(skip.phonemes, "dˌʌdˌʌdˌʌdˌʌdˈʌ");
    const double pace = (skip.filler_end - skip.filler_start) / 5;
    EXPECT_NEAR(pace, 0.18, 0.03);
    const double level = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) /
                            RmsBetween(speech, std::max(0.0, skip.start - 2.0), skip.start));
    EXPECT_NEAR(level, 0.0, 4.0);
    EXPECT_EQ(speech.samples.size(), 224401u);
    EXPECT_EQ(Fingerprint(speech.samples), 5848684732501411624ull);
}

// Pinned (see README, "Pinned sounds"): a hesitant skip of yada three times in another person's
// voice: a pause, "uh" held to 0.55 s, a pause, then the whole run as the voice says it alone, its
// first yada at full stress, at the reading's loudness.
TEST(SpeakTest, PinnedHesitantSkipOfYadaInAnotherPersonsVoice) {
    if (!kPinnedPlatform) {
        GTEST_SKIP() << "pinned sounds are compared on macOS on Apple silicon only (README, \"Pinned sounds\")";
    }
    const std::string text =
        "What were you told to say when the ferry left? <voice like=\"george\" share=\"0.35\">\"Tell the keeper "
        "that the ferry has gone <skip type=\"hesitant\" word=\"yada\" repetitions=\"3\">past the lighthouse and "
        "out towards the open sea, and that</skip> it will not come back tonight.\"</voice>";
    const tts::Speech speech = Shared().Speak(text, Voice("bella"));
    ASSERT_EQ(speech.skips.size(), 1u);
    const tts::Skip& skip = speech.skips[0];
    EXPECT_EQ(skip.type, "hesitant");
    EXPECT_EQ(skip.hesitation, "uh");
    EXPECT_NEAR(skip.seconds, 0.55, 0.01);  // the "uh" held
    const double level = Db(RmsBetween(speech, skip.filler_start, skip.filler_end) /
                            RmsBetween(speech, std::max(0.0, skip.start - 2.0), skip.start));
    EXPECT_NEAR(level, 0.0, 4.0);
    EXPECT_EQ(speech.samples.size(), 180480u);
    EXPECT_EQ(Fingerprint(speech.samples), 1402091012145421747ull);
}

}  // namespace
