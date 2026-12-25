# Marks: a word held longer, a span said quieter

A reader who skips part of a text says a hesitation and a quick filler in its place ("uh,
dah-dah-dah"). The voice engine says words at its own length and loudness, so tts can change the
sound after the voice has made it. These changes are marks in the text.

```text
that path has reopened, <level from="0.8"><hold seconds="0.55">uh</hold> [dadada](/dˌʌdˌʌdˈʌ/),</level> she has finished
```

| Tag | What it does |
| --- | --- |
| `<hold seconds="S">word</hold>` | The word's sounding part is lengthened in place until it lasts `S` seconds. One word only. |
| `<level from="G" to="H">...</level>` | The span's words are scaled by a gain going from `G` to `H` (`to` left out: `G` throughout), eased in and out over 60 ms. |

## How a hold is made

The voice says the whole text in one pass, the held word joined to its neighbours as usual. Then:

1. The word's sounding part is found from its own word time and its own peak (the loudest 5 ms
   in the middle half of its time, never a neighbour's): first to last moment above a tenth of it.
2. Its first and last eighth (the onset and the way into the next word) stay as they are.
3. The middle is drawn out one voice period at a time: each output period is a blend of the two
   neighbouring source periods, so the sound keeps the voice's own movement. It sags by a third of
   a semitone and returns to the voice's pitch at the join.
4. It is never drawn out more than `kMaxHoldFactor` (5) times. Chosen by ear: up to five times has
   sounded human, seven times and more has not. A longer hold is clamped.

`Speech::holds` (and `"holds"` in the JSON) says, for each hold, the word, its own length, its
length now, the factor and whether it was clamped. Read the factor before listening.

`Speech::identity.voice` gains `+marks@1` (`kMarksRevision`) when a text has a mark, so a cache keyed
on it is made again when the marks' sound changes. Lengths are those of the finished clip, in a
slowed voice such as `narrator` too. In a text with voice spans the voices are matched as if there
were no levels, so a level is heard inside a span and moves nothing outside it. A level that would
pass full scale is limited just under it.

Word times stay true: words after a hold move later by what was added. The same text gives the
same samples.

## Rules

- A hold may sit inside a level, and both inside a voice span (`<voice>`); a mark does not hold
  another of its own kind, and a level does not sit inside a hold.
- The text filters leave the tags as written; the check does not hear them.
- Refused: a mark with no word in it, a hold on more than one word, a number that is not a number
  (`seconds` 0 to 10, gains 0 to 4), an unknown attribute, a tag not closed.
