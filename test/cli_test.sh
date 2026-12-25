#!/bin/bash
# The command-line tool end to end with the pinned model, then the speech back through stt:
# what was said must be what was asked for.
set -euo pipefail

tts="$TEST_SRCDIR/_main/tts_cli"
stt="$TEST_SRCDIR/$TTS_TEST_STT"
out="$TEST_TMPDIR"
common=(
    --model "$TEST_SRCDIR/$TTS_TEST_MODEL"
    --voices-dir "$(dirname "$TEST_SRCDIR/$TTS_TEST_VOICE")"
    --dictionaries "$(dirname "$TEST_SRCDIR/$TTS_TEST_US_GOLD")"
    --espeak-library "$TEST_SRCDIR/$TTS_TEST_ESPEAK_LIBRARY"
    --espeak-data "$(dirname "$TEST_SRCDIR/$TTS_TEST_ESPEAK_PHONTAB")"
)
text="The teacher thanked the gardener on Tuesday, and nothing on this tray is baked."
text_tool="$TEST_SRCDIR/_main/text_cli"
words="$(dirname "$TEST_SRCDIR/$TTS_TEST_WORDS")"
ears="$TEST_SRCDIR/$TTS_TEST_STT_MODEL"

fail() {
    echo "cli_test: $*" >&2
    exit 1
}

"$tts" engines | grep -qx kokoro || fail "engines"
"$tts" voices | grep -q "^narrator	male, american	" || fail "voices"
"$tts" voices --json | grep -q '"name": "deep"' || fail "voices --json"
[ "$("$tts" phonemes "Hello, world!" "${common[@]}")" = "həlˈO, wˈɜɹld!" ] || fail "phonemes"
"$tts" phonemes "Hello, world!" --json "${common[@]}" | grep -q '"source": "dictionary"' || fail "phonemes --json"

# The text filters need no model: the small tool and `tts text` give the same reading.
read_as="In eighteen ninety-one he wrote to you at example dot com."
[ "$("$text_tool" filter "In 1891 he wrote to you@example.com." --words "$words")" = "$read_as" ] || fail "tts-text filter"
[ "$("$tts" text "In 1891 he wrote to you@example.com." --words "$words")" = "$read_as" ] || fail "tts text"
"$tts" text "In 1891." --json | grep -q '"name": "year"' || fail "tts text --json"
"$text_tool" filters | grep -qx number || fail "tts-text filters"
if "$text_tool" filter "By @plantseedx." --words "$out/nowhere" 2> "$out/t.err"; then
    fail "a handle was read with no word counts"
fi
printf '%s\n' \
    '{"id": 1, "op": "lexicon", "entries": [{"word": "Phelan", "say": "Faylan"}]}' \
    '{"id": 2, "op": "text", "text": "Nora Phelan, 1913.", "language": "en-us"}' \
    '{"id": 3, "op": "handle", "handle": "@plantseedx"}' \
    '{"id": 4, "op": "number", "n": 21, "form": "ordinal"}' \
    '{"id": 5, "op": "speak", "text": "No engine here."}' \
    | "$text_tool" batch --words "$words" > "$out/text.jsonl"
sed -n 2p "$out/text.jsonl" | grep -q '"spoken":"Nora Faylan, nineteen thirteen."' || fail "text batch 2: $(cat "$out/text.jsonl")"
sed -n 2p "$out/text.jsonl" | grep -q '"mapping":\[\[0,0\]' || fail "text batch mapping"
sed -n 3p "$out/text.jsonl" | grep -q '"reading":"at plant seed X"' || fail "text batch 3"
sed -n 4p "$out/text.jsonl" | grep -q '"words":"twenty-first"' || fail "text batch 4"
sed -n 5p "$out/text.jsonl" | grep -q '"ok":false' || fail "text batch 5"

# speak: a WAV file, word times as JSON and as WebVTT.
"$tts" speak "$text" --voice heart "${common[@]}" --out "$out/a.wav" --json "$out/a.json" --vtt "$out/a.vtt"
[ "$(head -c 4 "$out/a.wav")" = "RIFF" ] || fail "wav header"
[ "$(grep -c '"start":' "$out/a.json")" = 14 ] || fail "expected 14 words: $(cat "$out/a.json")"
grep -q '"engine": "kokoro"' "$out/a.json" || fail "identity"
[ "$(head -1 "$out/a.vtt")" = "WEBVTT" ] || fail "vtt header"

# speak filters the text first, and --check hears the speech back.
"$tts" speak "On 16 June 1915 the bridge opened." --voice heart "${common[@]}" --out "$out/g.wav" --json "$out/g.json" \
    --check --stt-model "$ears" || fail "speak --check refused its own speech: $(cat "$out/g.json")"
grep -q '"spoken": "On the sixteenth of June, nineteen fifteen the bridge opened."' "$out/g.json" || fail "filters in json"
grep -q '"text": "sixteenth"' "$out/g.json" || fail "the filtered text was not what was spoken"
grep -q '"checked": true' "$out/g.json" || fail "check in json"
"$tts" speak "In 1912." --voice heart "${common[@]}" --no-filter --json "$out/h.json"
grep -q '"text": "1912"' "$out/h.json" || fail "--no-filter"

# The narrator (a blend, slowed and filtered inside tts) with an effect, text from standard input.
echo "$text" | "$tts" speak --voice narrator --effect deep "${common[@]}" --out "$out/b.wav" --json "$out/b.json"
[ -s "$out/b.wav" ] || fail "narrator"
grep -q '"voice": "narrator@1+deep@1"' "$out/b.json" || fail "narrator identity"

# A missing voice and a missing output are refused with a reason.
if "$tts" speak "$text" --voice nobody "${common[@]}" --out "$out/c.wav" 2> "$out/c.err"; then
    fail "an unknown voice was accepted"
fi
grep -q 'unknown voice "nobody"; the voices are: narrator, ' "$out/c.err" || fail "c.err: $(cat "$out/c.err")"
if "$tts" speak "$text" --voice heart "${common[@]}" 2> "$out/d.err"; then
    fail "no output was accepted"
fi

# batch: several requests through one process; a bad one answers with an error and the rest go on.
printf '%s\n' \
    '{"id": 1, "op": "phonemes", "text": "Hello, world!"}' \
    '{"id": 2, "op": "speak", "text": "Nothing is baked.", "voice": "heart", "out": "'"$out"'/e.wav", "float": true}' \
    '{"id": 3, "op": "speak", "text": "Hello.", "voice": "nobody", "out": "'"$out"'/f.wav"}' \
    '{"id": 4, "op": "phonemes", "text": "Colour.", "language": "en-gb"}' \
    | "$tts" batch "${common[@]}" > "$out/batch.jsonl"
[ "$(wc -l < "$out/batch.jsonl")" -eq 4 ] || fail "batch answers: $(cat "$out/batch.jsonl")"
sed -n 1p "$out/batch.jsonl" | grep -q '"id":1,"ok":true,"phonemes":"həlˈO, wˈɜɹld!","pieces":\[{"text":"Hello"' || fail "batch 1"
sed -n 2p "$out/batch.jsonl" | grep -q '"ok":true,"seconds":.*"words":\[{"text":"Nothing"' || fail "batch 2"
sed -n 3p "$out/batch.jsonl" | grep -q '"ok":false,"error":"unknown voice' || fail "batch 3"
sed -n 4p "$out/batch.jsonl" | grep -q '"ok":true' || fail "batch 4"
[ -s "$out/e.wav" ] || fail "batch wav"

# batch with filters and checks: the text ops, a speak that filters and checks itself, and a check
# of audio against a text it does not say.
printf '%s\n' \
    '{"id": 1, "op": "text", "text": "In 1891."}' \
    '{"id": 2, "op": "speak", "text": "The bridge opened on 16 June 1915.", "voice": "heart", "out": "'"$out"'/i.wav", "filter": true, "check": true}' \
    '{"id": 3, "op": "mishearings", "mishearings": [{"said": "elephant", "heard": "gardener"}]}' \
    '{"id": 4, "op": "check", "audio": "'"$out"'/a.wav", "text": "The teacher thanked the elephant on Tuesday, and nothing on this tray is baked."}' \
    '{"id": 5, "op": "check", "audio": "'"$out"'/a.wav", "text": "The teacher thanked the giraffe on Tuesday, and nothing on this tray is baked."}' \
    '{"id": 6, "op": "check", "audio": "'"$out"'/a.wav", "text": "Three words only.", "unchecked_words": 3}' \
    | "$tts" batch "${common[@]}" --stt-model "$ears" > "$out/check.jsonl"
sed -n 1p "$out/check.jsonl" | grep -q '"spoken":"In eighteen ninety-one."' || fail "check batch 1"
sed -n 2p "$out/check.jsonl" | grep -q '"spoken":"The bridge opened on the sixteenth of June, nineteen fifteen.".*"check":{"checked":true,"ok":true' || fail "check batch 2: $(sed -n 2p "$out/check.jsonl")"
sed -n 4p "$out/check.jsonl" | grep -q '"check":{"checked":true,"ok":true' || fail "check batch 4: $(sed -n 4p "$out/check.jsonl")"
sed -n 5p "$out/check.jsonl" | grep -q '"ok":false.*"unheard":\[{"index":4,"word":"giraffe"' || fail "check batch 5: $(sed -n 5p "$out/check.jsonl")"
sed -n 6p "$out/check.jsonl" | grep -q '"check":{"checked":false,"ok":true}' || fail "check batch 6: $(sed -n 6p "$out/check.jsonl")"

# Round trip: stt hears every word that was asked for, and the word times agree with what it hears.
"$stt" check "$out/a.wav" --model "$TEST_SRCDIR/$TTS_TEST_STT_MODEL" --text "$text" --json "$out/check.json" \
    || fail "stt did not hear the text: $(cat "$out/check.json")"
grep -q '"ok": true' "$out/check.json" || fail "check.json"
"$stt" check "$out/b.wav" --model "$TEST_SRCDIR/$TTS_TEST_STT_MODEL" --text "$text" \
    || fail "stt did not hear the narrator"
echo "cli_test: ok"
