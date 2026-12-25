#!/bin/bash
# The text filters on the command line: no engine and no model.
set -euo pipefail

out="$TEST_TMPDIR"
text_tool="$TEST_SRCDIR/_main/text_cli"
words="$(dirname "$TEST_SRCDIR/$TTS_TEST_WORDS")"

fail() {
    echo "cli_text_test: $*" >&2
    exit 1
}

read_as="In eighteen ninety-one he wrote to you at example dot com."
[ "$("$text_tool" filter "In 1891 he wrote to you@example.com." --words "$words")" = "$read_as" ] || fail "tts-text filter"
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
echo "cli_text_test: ok"
