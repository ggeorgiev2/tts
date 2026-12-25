# Voice imitation: one reader, other people's words

A reader reading a document aloud takes on a little of the voice of each person it quotes. tts does
the same: a span of the text is said in the reader's own voice with a share of another voice mixed
in, so the words of another person sound like someone else while the reader is still the reader.

This page is the protocol: what a caller gives, what it gets back, and the rules.

## What the caller gives

**1. The reader.** The call's voice, as for any speech: `SpeakOptions::voice`, `--voice`, or
`"voice"` in a batch request. A name from `tts voices`.

**2. Which words belong to whom.** Mark each span of another person's words in the text:

```text
What did the note say? <voice like="george">"Water the roses."</voice> Did you expect that? <voice like="fable">Yes.</voice>
```

| Attribute | Meaning | Left out |
| --- | --- | --- |
| `like` | The person's voice, a name from `tts voices`: mixed into the reader's | the reader alone |
| `share` | How much of `like`, between 0 and 1 (`0.35` is 35%) | the default below |
| `speed` | On top of the call's speed (`0.9` is a little slower) | the call's speed |
| `name` | Say the span in another voice altogether, not the reader's | the reader's voice |
| `effect` | An effect from `tts voices`, or `none` | the call's effect |

Text outside the tags is the reader's own. Attributes are written `key="value"`, double quotes. A
span does not hold another span. A whole text in one person's voice needs no tag: the same thing
goes in the options (`SpeakOptions::like` and `like_share`, `--like NAME --like-share N`, or
`"like"` and `"like_share"` in a batch request).

**The default share** is chosen by ear (`DefaultLikeShare`): 35% of a person of the other sex
(`kLikeShareOtherSex`), 50% of a person of the same sex (`kLikeShareSameSex`), whose voice is
nearer the reader's own. A caller gives `share` only to differ from it.

## What the caller gets

One clip, as from any call (`Speech`):

- each span in its voice, one after another, with `kVoiceChangePauseSeconds` (0.25 s) of silence
  where the voice changes (spans in the same voice in a row are one span, and a span with no word
  in it, such as a stop left after a closing quote, is said with the span before it);
- each span as loud as the reader's own text (the first span when there is none), so a mixed
  voice is not louder or quieter than the reader;
- `words`: every word of every span, its times across the whole clip; the tags are not words;
- `identity.voice`: every voice used, in order, such as
  `bella@1 | bella@1~george@1:0.35 | parts@1`, where `parts@1` (`kPartsRevision`) is how the spans
  are joined and is there when there is more than one; it
  changes when a share or a voice changes, the default share included, so a cache keyed on it
  stays right. A cache keyed on the text alone does not see a change of the default share: key it
  on `kLikeShareOtherSex` and `kLikeShareSameSex` too.

The same text and options give the same samples.

## What tts does to the text

- The text filters leave a tag exactly as written (no filter reads the `0.35`); the text inside
  a span is filtered like any text.
- The check (`--check`, `CheckSpeech`) hears the words, not the tags.
- `SplitVoiceParts(text, options)` gives the spans and the options each is spoken with, for a
  caller that wants to know before speaking.

## Refused, with a reason

A tag tts cannot read; an attribute it does not know; `share` with no `like`; a share not between 0
and 1 (0 and 1 excluded); a voice or effect it does not have; a `<voice>` inside another; a `<voice>` with no
`</voice>`, or a `</voice>` with none open. A `<` that does not start `<voice` or `</voice>` is
text.

## Who decides what

tts knows voices, not people. Which words in a text are whose, and which voice stands for each
person, are the caller's: an app reading a document knows who asked and who answered.
