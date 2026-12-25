#!/bin/bash
# The command-line tool with --check: its speech heard back by stt must be what was asked for.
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
ears="$TEST_SRCDIR/$TTS_TEST_STT_MODEL"

fail() {
    echo "cli_check_test: $*" >&2
    exit 1
}

"$tts" speak "On 16 June 1915 the bridge opened." --voice heart "${common[@]}" --out "$out/g.wav" --json "$out/g.json" \
    --check --stt-model "$ears" || fail "speak --check refused its own speech: $(cat "$out/g.json")"
grep -q '"spoken": "On the sixteenth of June, nineteen fifteen the bridge opened."' "$out/g.json" || fail "filters in json"
grep -q '"text": "sixteenth"' "$out/g.json" || fail "the filtered text was not what was spoken"
grep -q '"checked": true' "$out/g.json" || fail "check in json"

# Every word is heard in the narrator too (slowed and filtered), with an effect.
"$tts" speak "$text" --voice narrator --effect deep "${common[@]}" --json "$out/b.json" --check --stt-model "$ears" \
    || fail "the narrator was not heard: $(cat "$out/b.json")"
"$tts" speak "$text" --voice heart "${common[@]}" --out "$out/a.wav" --json "$out/a.json" --check --stt-model "$ears" \
    || fail "the text was not heard: $(cat "$out/a.json")"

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
echo "cli_check_test: ok"
