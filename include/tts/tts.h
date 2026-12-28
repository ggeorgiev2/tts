// tts: text to speech with word times.
//
// Text in, mono float samples and the time of each word out. One engine now: Kokoro-82M through
// ONNX Runtime, English (American and British). Nothing here knows what the text is for: no
// caches.
#ifndef TTS_TTS_H_
#define TTS_TTS_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tts {

// ---------------------------------------------------------------- phonemes

/// One piece of the text and how it is said. `phonemes` is in Kokoro's alphabet (IPA with a few
/// letters of its own, such as "A" for the vowel of "day"); empty for a piece that makes no sound.
struct PhonemeToken {
    std::string text;
    std::string phonemes;
    bool space_after = false;
    /// Where the pronunciation came from: "given" (the caller's markup), "dictionary" (words,
    /// and numbers and letters read through it), "espeak" (the fallback), "" (silent, such as a
    /// hyphen), or "unknown": no pronunciation was found and the piece would not be spoken.
    std::string source;
};

struct PhonemizerOptions {
    /// "en-us" or "en-gb".
    std::string language = "en-us";
    /// The folder with misaki's dictionaries: {us,gb}_{gold,silver}.json.
    std::string dictionaries_dir;
    /// Optional: the espeak-ng shared library and its data folder, for words in no dictionary.
    /// Without them such a word comes back with the source "unknown" (and Speak refuses it).
    std::string espeak_library;
    std::string espeak_data;
};

/// Text to phonemes, a port of misaki's English rules (see README). In the text,
/// "[word](/fəˈnimz/)" gives a word's phonemes, "[word](+1)" or "(-1)", "(0.5)" changes its stress.
class Phonemizer {
   public:
    virtual ~Phonemizer() = default;
    virtual std::vector<PhonemeToken> Phonemize(std::string_view text) = 0;
};

std::unique_ptr<Phonemizer> MakePhonemizer(const PhonemizerOptions& options);

/// The tokens' phonemes as one string, as the engine receives them.
std::string JoinPhonemes(const std::vector<PhonemeToken>& tokens);

// ---------------------------------------------------------------- speech

struct Word {
    std::string text;
    double start = 0.0;  // seconds from the start of the audio
    double end = 0.0;
};

/// What produced a result: enough for a caller to key a cache on.
struct Identity {
    std::string engine;          // "kokoro"
    std::string engine_version;  // the ONNX Runtime version
    std::string model;           // the model file's name
    std::string model_sha256;    // empty when not verified
    std::string settings;
    /// The voice and effect, with their revisions: "narrator@2" or "heart@1+deep@1". A text that uses
    /// marks, skips or voice spans adds what changed the sound: "heart@1+marks@1",
    /// "heart@1+marks@1+skip@2", "heart@1 | heart@1~george@1:0.35 | parts@1".
    std::string voice;
};

/// A word the text asked to be held longer (`<hold>`, below), as it was done.
struct Hold {
    std::size_t word = 0;        // its index in Speech::words
    std::string text;
    double own_seconds = 0.0;    // its sounding part as the voice said it
    double seconds = 0.0;        // as it is now
    /// How many times longer the drawn-out middle of the sound is. By ear, up to about five sounds
    /// human; seven and more does not.
    double factor = 1.0;
    bool clamped = false;        // the text asked for more than kMaxHoldFactor
};
inline constexpr double kMaxHoldFactor = 5.0;

/// Words the text skipped (`<skip>`, below), as they were passed over.
struct Skip {
    std::string text;            // the skipped words, as written: not said
    std::string type;            // "hesitant" (a hesitation, then the filler) or "plain" (the filler alone)
    std::string word;            // the filler: "dah", "tah", "blah" or "yada"
    int repetitions = 3;
    /// When `repetitions="auto"` chose the count. A hesitant skip: from its target length (0.85 s +
    /// 0.075 s a skipped word), less the hesitation, over one repetition's length in this voice. A
    /// plain skip: 1.8 + 0.4 a skipped word (`exact_repetitions`; no target or repetition length).
    bool repetitions_auto = false;
    std::size_t skipped_words = 0;
    double target_seconds = 0.0;
    double repetition_seconds = 0.0;
    double exact_repetitions = 0.0;
    std::string place;           // "start", "middle" or "end" of the text
    double start = 0.0;          // when the skip is said: the hesitation's start, or the filler's
    double end = 0.0;            // the filler's end
    std::string hesitation;      // "uh"; empty for a plain skip
    double pause_before_start = 0.0;  // the silence before the hesitation
    double pause_before_end = 0.0;
    double hesitation_start = 0.0;
    double hesitation_end = 0.0;
    double own_seconds = 0.0;    // the hesitation's sounding part as the voice said it
    double seconds = 0.0;        // as it is now
    double factor = 1.0;         // how many times longer its held middle is; never past kMaxSkipHoldFactor
    double pause_start = 0.0;    // the silence between the hesitation and the filler
    double pause_end = 0.0;
    double filler_start = 0.0;
    double filler_end = 0.0;
    std::string phonemes;        // what was said: the hesitation's and the filler's, as given to the voice
};
/// A skip's hesitation is held to at most four times its own length: three to five passed by ear,
/// seven and more failed, and "uh" at 4.8 was too near the edge.
inline constexpr double kMaxSkipHoldFactor = 4.0;

struct Speech {
    /// Mono, in [-1, 1]. The silence around the speech is trimmed: it starts 50 ms before the first
    /// sound and ends 50 ms after the last one has faded out (kEdgesRevision).
    std::vector<float> samples;
    int sample_rate = 24000;
    std::vector<Word> words;     // every word that was spoken, in order
    std::vector<Hold> holds;     // every held word, in order (a skip's hesitation is in skips)
    /// Every skip, in order. Its hesitation and filler are not in `words`: those are the words of
    /// the text as read.
    std::vector<Skip> skips;
    std::string phonemes;        // what the engine was given, pieces joined by "\n"
    Identity identity;

    double Seconds() const { return sample_rate > 0 ? static_cast<double>(samples.size()) / sample_rate : 0.0; }
};

// ---------------------------------------------------------------- voices

/// The machinery under a voice, by the revision of each part, for a caller's cache key. An empty
/// string means the voice does not depend on that part, so a change there leaves its speech as it
/// was: a voice on another model does not change when Kokoro's kModelRevision goes up.
struct VoiceSynthesizer {
    std::string model;   // the synthesis model or engine: kModelRevision ("kokoro-v1.0")
    std::string g2p;     // phonemizer, espeak and dictionaries: kG2pRevision ("1"); empty if unused
    std::string master;  // finished-clip mastering: kMasterRevision ("1"); empty if unused
};

/// A voice of this library's own inventory: what a caller asks for by name. How a voice is made
/// (which engine, which of its voice files, how it is blended, slowed, filtered) stays inside the
/// library, so a voice can be remade without its callers changing.
struct Voice {
    std::string name;         // "narrator", "heart"
    std::string gender;       // "female" or "male"
    std::string accent;       // "american" or "british": also how the text is read
    std::string description;  // a line on how it sounds
    /// Changes whenever the voice's sound changes: put it in a cache key.
    std::string revision;
    /// The machinery under this voice: the revisions of the parts its sound depends on. Every
    /// Kokoro voice today depends on all three: {kModelRevision, kG2pRevision, kMasterRevision}.
    /// Text-filter and pronunciation-lexicon changes raise none of them, because `spoken`
    /// already changes.
    VoiceSynthesizer synthesizer;
};

/// Every voice, in a fixed order.
const std::vector<Voice>& Voices();
/// The voice of that name, or null.
const Voice* FindVoice(std::string_view name);

/// An effect any voice can be spoken with, by name.
struct Effect {
    std::string name;  // "deep"
    std::string description;
    std::string revision;
};
const std::vector<Effect>& Effects();

/// The revisions of what a tag in the text does to the sound (below), raised whenever that sound
/// changes. In Identity::voice only when the text uses them, so other cached speech stays valid;
/// a caller that keys its cache before speaking adds them itself.
inline constexpr char kPartsRevision[] = "1";  // voice spans joined into one clip
inline constexpr char kMarksRevision[] = "1";  // <hold> and <level>
inline constexpr char kEdgesRevision[] = "1";  // silence before and after the speech trimmed
inline constexpr char kSkipRevision[] = "2";   // <skip> (2: fillers at the reading level; skips in the blend)

struct SpeakOptions {
    /// A name from Voices().
    std::string voice;
    /// On top of the voice's own pace: 1.0 is the voice as it is; larger is faster.
    double speed = 1.0;
    /// Empty, or a name from Effects(). Word times stay true to the changed audio.
    std::string effect;
    /// Empty, or a name from Voices() mixed into `voice`: the voice playing another person, as a
    /// reader does when reading someone's words aloud. `like_share` of it, 0 < share < 1; 0 picks
    /// DefaultLikeShare. See docs/voice-imitation.md.
    std::string like;
    double like_share = 0.0;
};

/// How much of another person's voice a reader takes on when none is given: enough to be heard
/// as someone else, chosen by ear: 35% for a person of the other sex, 50%
/// for one of the same sex, whose voice is nearer the reader's own.
inline constexpr double kLikeShareOtherSex = 0.35;
inline constexpr double kLikeShareSameSex = 0.50;
/// kLikeShareSameSex or kLikeShareOtherSex, by the two voices' gender. Throws on an unknown name.
double DefaultLikeShare(std::string_view voice, std::string_view like);

/// A text can give a span of itself to another person, the way a reader takes on someone's voice
/// to read their words:
///
///   What did the note say? <voice like="george" share="0.35">Water the roses.</voice> Yes.
///
/// In a tag: `like` mixes a voice from Voices() into the call's voice (SpeakOptions::like),
/// `share` of it (DefaultLikeShare when left out); `name` speaks the span in another voice altogether; `effect` is a name from Effects(),
/// or "none"; `speed` is on top of the call's speed. What a tag leaves out is the call's own.
/// Speak says the spans one after another in one clip: a short pause where the voice changes,
/// each span as loud as the text in the call's own voice, word times across the whole clip. Spans
/// do not nest. The text filters leave the tags as they are, and the check does not hear them.
struct VoicePart {
    std::string text;
    SpeakOptions options;
};
/// The text's spans and the voice of each, in order; one part, the whole text, with no tags.
std::vector<VoicePart> SplitVoiceParts(std::string_view text, const SpeakOptions& options);
/// The silence Speak puts where the voice changes.
inline constexpr double kVoiceChangePauseSeconds = 0.25;

/// Marks change how part of a text sounds without splitting it: the voice says the whole text in
/// one pass, words joined as they would be, and the marks then change the sound it made.
///
///   She was late, <level from="0.8"><hold seconds="0.55">uh</hold> [dadada](/dˌʌdˌʌdˈʌ/),</level> and tired.
///
/// `<hold seconds="S">word</hold>` holds one word until its sounding part lasts S seconds: only
/// that sound is lengthened, in place, one voice period at a time, so it keeps the voice's own
/// movement and its joins with the words around it. Never more than kMaxHoldFactor times: past
/// that the hold is clamped, and Speech::holds says so. A hold of less than the word's own length
/// leaves it as it is. `<level from="G" to="H">...</level>` scales the span's words by a gain going
/// from G to H (H left out: G throughout), eased in and out. A hold may sit inside a level, and
/// both inside a voice span; a mark does not hold another of its own kind. Word times stay true:
/// words after a hold move later. The text filters leave the tags as they are, and the check does
/// not hear them.
///
///   Tell him that that path has reopened <skip word="dah">in the North-East; and that</skip> she has finished.
///
/// `<skip type="hesitant|plain" word="dah|tah|blah|yada" repetitions="auto|N">words</skip>`
/// passes over the words the way a reader does: they are not said; a hesitation ("uh" held in
/// place) and then a quick filler are said in their place. The library owns how;
/// the rules were chosen by ear:
///   - hesitant: the reader looks for where to resume, so a hesitation, then the filler; plain:
///     the filler alone. With no `type`, a skip at the start or end of the text is plain, one in
///     the middle hesitant.
///   - 0.2 s of silence, the hesitation "uh" (/ˈʌː/) held to 0.55 s, 0.2 s of silence, the filler: the
///     only one; never "er" or "ah"; never past kMaxSkipHoldFactor.
///   - the fillers, one quick run each: dah /dˌʌdˌʌdˈʌ/, tah /tˌʌtˌʌtˈɑ/, blah /blˈʌblʌblʌ/ (first
///     strongest, fading from 0.8 to 0.5), yada /jˌɑdəjˌɑdəjˈɑdə/ (or "yada, yada-yada").
///   - the filler muttered: said on its own at about 0.17 s a syllable and half the reading's level
///     (chosen by ear); the hesitation at 0.8 of the reading;
///   - said in the reader's own voice: inside a <voice like> span the
///     blend stops for the skip.
///   - `repetitions`: the filler's repetitions; "auto" (the default) follows the skipped words'
///     count: hesitant, with the voice, three to five (AutoRepetitionsFor in src/skip_tags.h);
///     plain, two to five (PlainAutoRepetitionsFor).
///   - a skip at the end closes the sentence.
///   - every draw is seeded by the voice, the text and the skip's place in it.
/// Speech::skips reports each, with its times.
///
/// A speech engine. Another engine implements these two and is added to src/engines.cc.
class Synthesizer {
   public:
    virtual ~Synthesizer() = default;
    virtual Speech Speak(std::string_view text, const SpeakOptions& options) = 0;
    /// Speaks phonemes as given (at most 510), with no text step. `words` is then empty.
    virtual Speech SpeakPhonemes(std::string_view phonemes, const SpeakOptions& options) = 0;
    virtual Identity GetIdentity() const = 0;
};

struct SynthesizerOptions {
    /// Which engine: a name from Engines().
    std::string engine = "kokoro";
    /// The model file, the folder of the engine's voice files, and the dictionaries folder.
    std::string model_path;
    std::string voices_dir;
    std::string dictionaries_dir;
    std::string espeak_library;
    std::string espeak_data;
    /// Hash the model file when loading and fill Identity::model_sha256.
    bool verify_model = true;
    /// Threads for inference; 0 picks min(4, cores).
    int threads = 0;
};

std::vector<std::string> Engines();
std::unique_ptr<Synthesizer> MakeSynthesizer(const SynthesizerOptions& options);

// ---------------------------------------------------------------- files to fetch

struct FileInfo {
    std::string name;    // "kokoro", "voice:af_heart", "dictionaries", "espeak"
    std::string path;    // where it goes under the data folder
    std::string url;
    std::string sha256;
    std::string licence;
};

const std::vector<FileInfo>& KnownFiles();
/// $TTS_DATA_DIR, else ~/.cache/tts.
std::string DefaultDataDir();
std::string Sha256File(const std::string& path);

// ---------------------------------------------------------------- output

/// A WAV file's bytes: 16-bit PCM, or 32-bit float samples as they came from the engine.
std::string ToWav(const Speech& speech, bool float32 = false);
/// {"seconds", "sample_rate", "words": [{"text", "start", "end"}], "phonemes", "identity"}.
std::string ToJson(const Speech& speech);
/// One cue per word.
std::string ToWebVtt(const Speech& speech);


// ---------------------------------------------------------------- mastering & MP3

// Revisions of the sound, for a caller's cache key. Each is raised only when that part of the
// sound changes for every voice that depends on it; a voice names the ones it depends on in its
// Voice fields below.
//
//   kModelRevision   the synthesis model or engine (Kokoro and how it is run). Raise it when the
//                    model or engine changes, even if every voice keeps its name.
//   kG2pRevision     turning words into phonemes: the phonemizer, espeak, and the pronunciation
//                    dictionaries it reads. Raise it when those change how words are sounded.
//   kMasterRevision  the finished-clip mastering pipeline (pause tightening, edge trim, loudness,
//                    MP3). Raise it when those settings change.
//   Voice::revision  one voice's own sound: its blend, pitch, formants, effects and pace.
//
// A change to the text filters or to the pronunciation lexicon raises NONE of them: the text the
// engine reads (ToSpeechText's `spoken`) already changes, and a cache key that holds `spoken`
// makes again only the clips whose spoken text changed.
inline constexpr char kModelRevision[] = "kokoro-v1.0";
inline constexpr char kG2pRevision[] = "1";
/// Revision of the finished-clip mastering pipeline (pause tightening, edge trim, loudness, MP3).
inline constexpr char kMasterRevision[] = "1";

struct MasterOptions {
    /// Shorten internal pauses longer than this (seconds) down to this length. <= 0 disables.
    double max_pause_seconds = 0.45;
    /// Threshold (dBFS) below which a 20 ms window counts as silence for pause tightening.
    double pause_level_db = -45.0;
    /// Silence (seconds) kept before the first sound and after the last sound. < 0 disables.
    double edge_silence_seconds = 0.15;
    /// Threshold (dBFS) for edge silence detection.
    double edge_level_db = -50.0;
    /// Target integrated loudness (ITU-R BS.1770-4, LUFS).
    double target_lufs = -18.0;
    /// Maximum allowed 4x oversampled true peak of the decoded MP3 (dBTP).
    double max_true_peak_db = -1.5;
    /// Lookahead limiter window (seconds).
    double limiter_lookahead_seconds = 0.003;
    /// Mono MP3 bitrate in kbps (e.g. 64).
    int mp3_bitrate_kbps = 64;
    /// LAME encoder quality (0 = best/slowest, 2 = high, 9 = fastest).
    int mp3_quality = 2;
};

struct MasteredClip {
    /// Encoded mono MP3 bytes.
    std::vector<std::uint8_t> mp3;
    /// Mono float32 samples decoded back from `mp3` (for STT checks and measurement).
    std::vector<float> decoded_samples;
    int sample_rate = 24000;
    /// Word and skip timings adjusted for pause tightening and edge trimming.
    std::vector<Word> words;
    std::vector<Skip> skips;
    /// WebVTT cues for `words`.
    std::string vtt;
    /// Integrated loudness of `decoded_samples` (LUFS).
    double lufs = -70.0;
    /// 4x oversampled true peak of `decoded_samples` (dBTP).
    double true_peak_db = -120.0;
    /// Duration of `decoded_samples` in seconds.
    double seconds = 0.0;
    /// Identity of the speech that produced this clip.
    Identity identity;
};

/// Tighten internal pauses, trim edges, normalize loudness to target_lufs with lookahead limiting,
/// encode to mono MP3, decode back, and iterate the limiter ceiling until the decoded 4x true peak
/// is <= max_true_peak_db (up to 5 attempts).
MasteredClip MasterClip(const Speech& speech, const MasterOptions& options = {});

/// ITU-R BS.1770-4 integrated loudness (LUFS) of mono float samples.
double IntegratedLoudnessLufs(const std::vector<float>& samples, int sample_rate);
/// 4x oversampled true peak (dBTP) of mono float samples.
double TruePeakDb(const std::vector<float>& samples);
/// Encode mono float samples to mono MP3 bytes via LAME.
std::vector<std::uint8_t> EncodeMp3(const std::vector<float>& samples, int sample_rate,
                                    int bitrate_kbps = 64, int quality = 2);
/// Decode MP3 bytes to mono float32 samples and output its sample rate.
std::vector<float> DecodeMp3(const std::uint8_t* data, std::size_t size, int* sample_rate = nullptr);

// ---------------------------------------------------------------- acoustic measurement

struct VoiceMetrics {
    /// Median fundamental frequency (Hz) over voiced frames in [75, 600] Hz.
    double pitch_hz = 0.0;
    /// Mean harmonics-to-noise ratio (dB) over voiced frames.
    double hnr_db = 0.0;
    /// Spectral centroid (Hz).
    double brightness_hz = 0.0;
    /// Speaking rate (words per minute) from word timings, or 0 when words is empty.
    double pace_wpm = 0.0;
};

/// Measure acoustic features (pitch, HNR, brightness, pace) of mono float samples.
VoiceMetrics MeasureAudio(const std::vector<float>& samples, int sample_rate,
                          const std::vector<Word>& words = {});
/// Measure acoustic features of a synthesized Speech clip.
VoiceMetrics MeasureSpeech(const Speech& speech);

}  // namespace tts

#endif  // TTS_TTS_H_
