# Skips

`<skip type="hesitant|plain" word="dah|tah|blah|yada" repetitions="auto|N">the skipped words</skip>`
passes over the words the way a person reading aloud does. The words are not said; a hesitation
and a quick filler are said in their place. The library owns how; the rules were chosen by ear:

| Part | Rule |
| ---- | ---- |
| Type | `hesitant`: the reader looks for where to resume, so a hesitation, then the filler. `plain`: the filler alone. With no `type`, a skip at the start or end of the text is plain, one in the middle hesitant. |
| Hesitation | 0.2 s of silence, then "uh" (`/ˈʌː/`) held in place to 0.55 s, then 0.2 s of silence before the filler. Never "er" or "ah". Never held past four times its own length (`kMaxSkipHoldFactor`): three to five passed by ear, seven and more failed, 4.8 was too near the edge. |
| Fillers | One run each: dah `dˌʌdˌʌdˈʌ`, tah `tˌʌtˌʌtˈɑ`, blah `blˈʌblʌblʌ` (first strongest, fading to 0.625 of its start), yada `jˈædəjˌædəjˈædə`. The first repetition never has the weaker stress (`ˌ`): a weaker first one loses the phrase's opening beat. |
| Joins | The voice says the hesitation and filler in the sentence; the silences are cut in at the quietest 10 ms within 60 ms of each join, faded 10 ms. A skip at the end closes the sentence. |
| Loudness | A plain skip's hesitation level is 0.8 of the reading; a hesitant skip is at the reading's level: the reader has lost the place, not dropped their voice. Every filler is put in at the level of the reading's speech in the two seconds before the skip (after it, when less than half a second is read before): a reader keeps their loudness. |
| Filler | Said again on its own and put in place. Plain: muttered at about 0.17 s a syllable (a "yada" is two; the pause at the comma of "yada, yada-yada" is not counted), from half to twice the reading's pace, faded 10 ms at each end; the speed is from real skims (0.16 to 0.19 s for the quick ones). Hesitant: the whole run as the voice says it on its own at its own pace, kept as said: only the silence around it (under -60 dBFS) goes, with no fade, no fall and no stretch. |
| Voice | The part's: inside a `<voice like>` span the reader keeps playing the other person through the skip, so the skip is in the blend too. |
| Repetitions | How many times the filler is said, 1 to 8, or `auto`, which follows the length of the skipped text. A hesitant skip: real recordings give a skip of about 0.85 s + 0.075 s a skipped word; the hesitation and its pauses come out of that and the rest is divided by one muttered repetition, kept from 3 to 5 as the recordings ran. A plain skip has no hesitation, so that timing would give five for any length: it is 1.8 + 0.4 a skipped word, rounded, from 2 to 5 (two for one or two words, three for three, five from seven). |
| Randomness | Every draw is seeded by the voice, the text and the skip's place in it: the same input gives the same samples. |

`Speech::skips` (JSON `skips`) reports each skip: its words, type, filler, place, when it starts
and ends, the hesitation (its sound, times, own length, held length and factor), the filler's
times, and the phonemes said. Its hesitation and filler are not in `words`, which are the words
of the text as read. The check does not hear a skip's words. `identity.voice` gains
`+marks@1+skip@2` (`kSkipRevision`): the revision goes up when the way a skip is said changes.

The skip is built from the lower marks (`docs/marks.md`): a `<level>` around a `<hold>` of the
hesitation and the filler. A caller may still use those directly; a caller that wants a skip
writes `<skip>`.
