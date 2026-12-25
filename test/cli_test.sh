#!/bin/bash
# The command-line tool end to end with the pinned model. Nothing is heard back: that is
# cli_check_test.
set -euo pipefail

tts="$TEST_SRCDIR/_main/tts_cli"
out="$TEST_TMPDIR"
common=(
    --model "$TEST_SRCDIR/$TTS_TEST_MODEL"
    --voices-dir "$(dirname "$TEST_SRCDIR/$TTS_TEST_VOICE")"
    --dictionaries "$(dirname "$TEST_SRCDIR/$TTS_TEST_US_GOLD")"
    --espeak-library "$TEST_SRCDIR/$TTS_TEST_ESPEAK_LIBRARY"
    --espeak-data "$(dirname "$TEST_SRCDIR/$TTS_TEST_ESPEAK_PHONTAB")"
)
text="The teacher thanked the gardener on Tuesday, and nothing on this tray is baked."
words="$(dirname "$TEST_SRCDIR/$TTS_TEST_WORDS")"

fail() {
    echo "cli_test: $*" >&2
    exit 1
}

"$tts" engines | grep -qx kokoro || fail "engines"
"$tts" voices | grep -q "^narrator	male, american	" || fail "voices"
"$tts" voices --json | grep -q '"name": "deep"' || fail "voices --json"
[ "$("$tts" phonemes "Hello, world!" "${common[@]}")" = "həlˈO, wˈɜɹld!" ] || fail "phonemes"
"$tts" phonemes "Hello, world!" --json "${common[@]}" | grep -q '"source": "dictionary"' || fail "phonemes --json"

# `tts text` gives the reading of the small text tool (cli_text_test).
read_as="In eighteen ninety-one he wrote to you at example dot com."
[ "$("$tts" text "In 1891 he wrote to you@example.com." --words "$words")" = "$read_as" ] || fail "tts text"
"$tts" text "In 1891." --json | grep -q '"name": "year"' || fail "tts text --json"

# speak: a WAV file, word times as JSON and as WebVTT.
"$tts" speak "$text" --voice heart "${common[@]}" --out "$out/a.wav" --json "$out/a.json" --vtt "$out/a.vtt"
[ "$(head -c 4 "$out/a.wav")" = "RIFF" ] || fail "wav header"
[ "$(grep -c '"start":' "$out/a.json")" = 14 ] || fail "expected 14 words: $(cat "$out/a.json")"
grep -q '"engine": "kokoro"' "$out/a.json" || fail "identity"
[ "$(head -1 "$out/a.vtt")" = "WEBVTT" ] || fail "vtt header"

# speak filters the text first.
"$tts" speak "On 16 June 1915 the bridge opened." --voice heart "${common[@]}" --out "$out/g.wav" --json "$out/g.json"
grep -q '"spoken": "On the sixteenth of June, nineteen fifteen the bridge opened."' "$out/g.json" || fail "filters in json"
grep -q '"text": "sixteenth"' "$out/g.json" || fail "the filtered text was not what was spoken"
if grep -q '"checked"' "$out/g.json"; then
    fail "speech was checked though nobody asked"
fi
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

echo "cli_test: ok"
