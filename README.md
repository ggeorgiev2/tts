# tts

Text to speech with word times, as a small C++ library and a command-line app: Kokoro-82M v1.0
run by ONNX Runtime, English (American and British). No Python, no network service.

Three parts, each usable alone:

| Part | Target | What it does |
| --- | --- | --- |
| Text filters | `//:text`, `include/tts/text.h` | Turns the text on the page into the text an engine reads: dates, years, numbers, handles, web addresses and more, with the span of every replacement. Composable filters, pipeline and caption restoration live in `include/tts/filter.h`, `filter_pipeline.h`, `filter_factory.h` and `restore.h`. No model. |
| Speech | `//:tts`, `include/tts/tts.h` | Text to samples and the time of each word. |
| Check | `//:check`, `include/tts/check.h` | Hears the speech back with [stt](https://github.com/ggeorgiev2/stt) and names every word of the text that was not heard. |

## Build and test

Needs Bazel (the version in `.bazelversion`) and a C++20 compiler. Built on macOS on Apple silicon and on Linux x86_64.

```bash
bazel build //:tts_cli
```

```bash
bazel test //...
```

The first test run downloads the model (325 MB), voices, dictionaries, word counts and espeak-ng,
each pinned by SHA-256 in `MODULE.bazel`, and the prebuilt stt release (`v0.2.0` in `MODULE.bazel`)
with its smallest Whisper model. Every download is public and needs no account.
`bazel test --config=nomodel //...` runs only the tests that need no model.

### One test, one layer

Each check of real speech is its own test, `test/voice/<name>_test.cc`, and depends only on the
layer it checks (`src/kokoro.cc` lists them), so Bazel reuses its result until that layer changes:

| Change in | Runs again |
| --- | --- |
| the model, the phonemes, the voices | every voice test |
| `<hold>` and `<level>` (`marked_speech`, `hold`) | the tests of marks, skips and the whole engine |
| `<skip>` (`skipped_speech`, `skip_tags`) | the tests of skips and the whole engine |
| spans in other voices (`joined_speech`) | the tests of spans and the whole engine |
| the silence around a clip (`edges`) | the test of edges and the whole engine |

The whole engine is tested by `identity`, the pinned sounds and the command line. A new test goes
to the lowest layer that can show what it checks. Only `check_test` and `cli_check_test` load a
speech recognizer: speech is heard back only when a caller asks for it.

### Pinned sounds

A sound accepted by listening is pinned by a test in the same change, so a later change cannot
alter it unnoticed. Each such test is a `test/voice/pinned_*_test.cc`: it says what it
pins, checks the rules that sound follows, and compares its samples with a fingerprint.

A pin does not stop the algorithm from changing. When a change renders a pinned sound
differently, its test fails: the new sound is listened to, and the pin is updated only once it is
accepted. A pin is never updated just to make the test pass.

The pinned tests run only on macOS on Apple silicon, where the sounds were listened to: on another
platform the model's arithmetic rounds a little differently, so the samples differ by amounts
nobody hears, and the tests are skipped there.

## Publish a release

Tag the commit, then test and publish this machine's package. That pushes the tag too:

```bash
git tag -a v1.2.3 -m v1.2.3
bazel test //... && bazel run -c opt //:publish_release
```

The tag starts `.github/workflows/release.yml`, which builds, tests and adds the platforms the
release still lacks (macOS arm64, Linux x86_64). Pushing only the tag makes GitHub build both. A
published package is never replaced. To add a missing platform to an earlier tag:

```bash
gh workflow run release.yml -f tag=v0.4.0
```

The tag is the single tag on `HEAD`. The working tree must be clean, and if `origin` has that
tag it must point at `HEAD`. The command builds the CLI binaries and the public libraries, writes
`tts-v0.1.0-<os>-<arch>.tar.gz` and its `.sha256`, and creates the release, or adds
to it when it lacks this platform. The tarball is a prebuilt Bazel repository: `bin/tts_cli`, `bin/text_cli`,
`include/tts/*.h`, `lib/libtts.a`, and a `BUILD.bazel` with the public targets.
`--dry-run` writes the files and prints the `http_archive` snippet without calling `gh`.
`--out-dir DIR` chooses where the files go. `--dry-run --tag v0.1.0` packs without reading git,
for a check that has no repository.

## The app

```bash
bazel-bin/tts_cli fetch english
```

```bash
bazel-bin/tts_cli speak "Nothing on this tray is baked." --voice heart --out a.wav --json a.json
```

`speak` runs the text filters first (`--no-filter` speaks the text as given), and with `--check
--stt-model base.en` hears the result back and exits 1 when a word was not heard.

```bash
bazel-bin/tts_cli text "On 16 June 1915, @MapleGate042 paid \$50k."
```

prints `On the sixteenth of June, nineteen fifteen, at Maple Gate 042 paid $50,000.`; `--json` adds
every replacement and the map back to the text.

`tts batch` serves many requests from one process (one JSON object per line in, one per line
out), for a caller in another language: `speak`, `phonemes`, `text`, `check` and a few more.
`tts help` lists the rest: `phonemes`, `voices`, `files`, `engines`, `--effect deep`, `--speed`.

`//:text_cli` builds `tts-text`: the filters alone (`filter`, `batch`, `filters`), with no engine
linked, for a caller that plans what will be said before anything is spoken.

## The library

`include/tts/tts.h`: `MakeSynthesizer(options)->Speak(text, {voice, speed, effect})` gives
samples at 24 kHz, each word's start and end, the phonemes and an identity for cache keys.
`MakePhonemizer` gives the phonemes alone. Engines are chosen by name (`Engines()`); Kokoro is the one.
In the text, `[word](/fəˈnimz/)` gives a word's phonemes.

## Voices

A caller asks for a voice of this library's own inventory by name (`Voices()`, `tts voices`), and
never for an engine's voice file: how a voice is made stays in `src/voices.cc`. Each voice has a
gender, an accent (which also picks how the text is read), a line on how it sounds and a revision
that goes up whenever its sound changes, for a caller's cache key (`Speech::identity.voice`, such as
`narrator@1`).

Each voice also describes the machinery under it in `synthesizer`: `model` (the synthesis
model or engine, `kModelRevision`), `g2p` (phonemizer, espeak and dictionaries,
`kG2pRevision`) and `master` (the finished-clip mastering, `kMasterRevision`). An empty
field means the voice does not depend on that component, so a change there leaves its speech as it
was. Raise a revision only when that part of the sound changes. A change to the text filters or the
pronunciation lexicon raises none of them: the text the engine reads (`ToSpeechText`'s `spoken`)
already changes, so a cache key that holds `spoken` makes again only the clips it changed.

`ToSpeechText` applies the built-in English pronunciation lexicon (`DefaultLexicon()`) by default
for English. A caller's `lexicon` entry for the same word takes its place.

| Voice | How it is made |
| --- | --- |
| `narrator` | A deep, steady storyteller: two male voices blended, slowed as a tape is (pitch and chest drop together), a small room, warmth below 150 Hz, less at 350 Hz, gentle compression |
| `counselor` | Deep, firm and clear, a trial lawyer: two male voices blended, slowed as a tape is, less at 320 Hz, more at 3.2 kHz where consonants are, gentle compression |
| `heart`, `bella`, `george`, `lewis` and 24 more | Kokoro's own voices as recorded, each under its own name without the engine's prefix |

An effect changes any voice and keeps its length and word times (`Effects()`, `--effect`):

| Effect | What it does |
| --- | --- |
| `deep` | A fourth lower with the formants kept (Rubber Band), more bass, a little presence, a bit louder |

A reader can take on another person's voice for that person's words: a span of the text marked
`<voice like="george">...</voice>` is said in the reader's voice with a share of george's mixed in
(35% for the other sex, 50% for the same, unless the tag says `share`), in one clip with word times
across it. The protocol is [docs/voice-imitation.md](docs/voice-imitation.md).

Marks change how a few words sound without splitting the text ([docs/marks.md](docs/marks.md)):
`<hold seconds="0.55">uh</hold>` holds one word longer, and `<level from="0.8" to="0.5">...</level>`
makes a span quieter or louder. `<skip word="dah">the skipped words</skip>` passes over the words as
a person reading aloud does, with a hesitation and a quick filler ([docs/skip.md](docs/skip.md)).
A text that uses these, or voice spans, has their revisions in `Speech::identity.voice`
(`heart@1+marks@1+skip@2`); a plain text's identity does not change. `<hold ...>`, `<level ...>`,
`<skip ...>` and `<voice ...>` are always read as tags, so a text cannot say them literally.

The effects (`src/effects.cc`) are a tape's slowing, the formant-keeping pitch shift, biquad
filters, a compressor, a small room and a limiter, run on the engine's samples. The filters and
the compressor follow ffmpeg's, so settings tried there carry over.

## The text filters

`ToSpeechText(text, {language, lexicon, say, words_dir})` gives the spoken text and every step
that changed it; `Source(begin, end)` maps a range of the spoken text back to the text. Callers
that want the built-in pronunciation rules, or decimals, percentages and dollar amounts spelled,
set `default_pronunciation` and `spell_surface_numbers`. `DefaultTextFilters` builds the same
pipeline as a list of `TextFilter`s, and `SpokenTextFilters` builds it with both of those on;
`RestoreTimedTextCues` undoes that history on caption cues.

The filters run in layers, and a layer leaves to a later one what that one reads:

| Layer | Filters | Example |
| --- | --- | --- |
| The caller's words | `lexicon` | "Phelan" as "Faylan", or as phonemes. What an entry writes, no other filter changes. |
| Words | `address`, `handle`, `abbreviation` | "support@example.com" as "support at example dot com"; "@MapleGate042" as "at Maple Gate 042"; "Sen." before a name as "Senator" |
| Notation, written in figures | `docket`, `court`, `party`, `evidence`, `verse`, `rate`, `scaled`, `percent range`, `date`, `tilde`, `money`, `roman`, `clock`, `fraction` | "John 3:16" as "John chapter 3 verse 16"; "$15/hour" as "$15 per hour"; "$50k" as "$50,000"; "10-15%" as "10 to 15 percent"; "16 June 1915" as "the 16th of June, 1915"; "Henry VIII" as "Henry the 8th" |
| Years | `decade`, `year range`, `year` | "1912" as "nineteen twelve"; "the 1890s" as "the eighteen nineties" |
| Numbers | `number` | "6,223" as "six thousand two hundred and twenty-three"; "25th" as "twenty-fifth" |

A number inside an identifier ("QX370", "8-K"), a decimal, one percentage and money in dollars are
left to the engine, which reads them. Another language than English gets the lexicon only.

Splitting a handle or an address into words ("gardenlibrary" as "garden library") needs word counts
of a web corpus: `tts fetch words`, or `//models:words` in Bazel. `src/segment.cc` is a port of
the Python package wordsegment and gives the same splits from the same files.

`test/text_cases.jsonl` holds texts with the reading each must have, the span of every replacement
and the map back. Where a notation has more than one reading, one rule is kept:

- Numbers have "and" after hundreds ("one hundred and five"), as the engine itself says them.
- Only 1000 to 2099 is a year; "5000" is "five thousand", not "fifty hundred".
- A scale letter needs no space before it, and without a currency sign only k, K, M and B count:
  "30 m" stays a length.
- A book of the Bible is written with a capital, so "the job 9:30" is not a verse.

## The check

`CheckSpeech(recognizer, speech, spoken)` transcribes the speech with stt and compares it with the
text word by word. The comparison is stt's (loose on case, punctuation, figures, names by sound,
the caller's list of known mishearings). tts adds what only the engine knows: its word times, so
an unheard word is heard again alone at the moment it was spoken, and its markup, so a word given
as phonemes is compared by how those phonemes sound. For audio changed after it was spoken
(effects, loudness) there is an overload that takes the audio and the word times.

## How close it is to the Python stack (kokoro 0.9.4, misaki 0.9.4)

- Same phonemes in, same speech out: for a two-sentence test text the sample count and word times are
  identical and the waveform correlates 0.99 with PyTorch's. The ONNX output is about 3 dB louder.
- Phonemes: `src/g2p_en.cc` ports misaki's English rules. On 4000 paragraphs 99.5% of
  words and 94.7% of paragraphs come out identical. spaCy is not ported, so words that depend on
  part of speech ("that", "lives", "records", "in" as an adverb) follow rules and sometimes differ.
- Speed on an M1: about 3.4 s for 7.75 s of speech when the machine is idle.

## Licences

The source of tts is under the MIT licence (`LICENSE`). What it uses keeps its own:

PCRE2: BSD-3-Clause. wordsegment's word counts and the ported code: Apache-2.0. stt and what it
uses (whisper.cpp, MIT): see its README. ONNX Runtime: MIT. Kokoro model and voices: Apache-2.0. misaki dictionaries and the ported rules:
Apache-2.0. Rubber Band (the pitch shift of the `deep` effect): GPL-2.0-or-later, linked. espeak-ng: GPL-3.0-or-later; optional, loaded at run time from a path the caller gives,
never linked. Without it a word in no dictionary is an error, not a silent gap.

**Rubber Band's licence covers any binary with it inside.** It is linked into `libtts.a` and
`tts_cli`, so whoever is given one of those, or a program linked with the library, must get the whole
program under GPL terms (version 2 or later) with its complete source or a written offer of it, unless
a commercial Rubber Band licence is bought. Use on one's own machines, with nothing given to others,
asks for none of this. `text_cli` does not link it. A release tarball carries the licence texts of
Rubber Band and ONNX Runtime in `licenses/`; the one of tts itself is `LICENSE` here.

## Left out

Caches, other engines (ElevenLabs, macOS say). A caller's own words
(its lexicon, its list of mishearings) are data it passes in.
