// A text's voice tags: how it splits into parts, what each part's voice is, and
// what is refused.
#include "tts/tts.h"
#include "voice_tags.h"

#include <gtest/gtest.h>

#include <stdexcept>

namespace {

tts::SpeakOptions Call() {
  tts::SpeakOptions options;
  options.voice = "michael";
  options.speed = 1.2;
  return options;
}

TEST(VoicePartsTest, AnUntaggedTextIsOnePartInTheCallsVoice) {
  const auto parts = tts::SplitVoiceParts("Did you expect that? Yes.", Call());
  ASSERT_EQ(parts.size(), 1u);
  EXPECT_EQ(parts[0].text, "Did you expect that? Yes.");
  EXPECT_EQ(parts[0].options.voice, "michael");
  EXPECT_TRUE(parts[0].options.like.empty());
}

TEST(VoicePartsTest, ATagGivesItsSpanToAnotherPerson) {
  const auto parts = tts::SplitVoiceParts(
      "What did the note say? <voice like=\"emma\" share=\"0.35\" "
      "speed=\"0.9\">\"Water the roses.\"</voice>"
      " Did you expect that? <voice like=\"isabella\" "
      "share=\"0.35\">Yes.</voice>",
      Call());
  ASSERT_EQ(parts.size(), 4u);
  EXPECT_EQ(parts[0].text, "What did the note say?");
  EXPECT_TRUE(parts[0].options.like.empty());
  EXPECT_EQ(parts[1].text, "\"Water the roses.\"");
  EXPECT_EQ(parts[1].options.voice,
            "michael"); // the reader's voice, playing emma
  EXPECT_EQ(parts[1].options.like, "emma");
  EXPECT_DOUBLE_EQ(parts[1].options.like_share, 0.35);
  EXPECT_DOUBLE_EQ(parts[1].options.speed,
                   1.2 * 0.9); // on top of the call's speed
  EXPECT_EQ(parts[2].text, "Did you expect that?");
  EXPECT_EQ(parts[3].options.like, "isabella");
  EXPECT_DOUBLE_EQ(parts[3].options.speed, 1.2);
}

TEST(VoicePartsTest, NameAndEffectChangeTheVoiceItself) {
  const auto parts = tts::SplitVoiceParts(
      "<voice name=\"lewis\" effect=\"deep\">Yes.</voice>", Call());
  ASSERT_EQ(parts.size(), 1u);
  EXPECT_EQ(parts[0].options.voice, "lewis");
  EXPECT_EQ(parts[0].options.effect, "deep");
  tts::SpeakOptions deep = Call();
  deep.effect = "deep";
  EXPECT_EQ(tts::SplitVoiceParts("<voice effect=\"none\">Yes.</voice>", deep)[0]
                .options.effect,
            "");
}

TEST(VoicePartsTest, MistakesAreRefusedWithAReason) {
  for (const char *text : {
           "<voice share=\"0.3\">no like</voice>",
           "<voice like=\"emma\" share=\"lots\">not a number</voice>",
           "<voice pitch=\"2\">unknown</voice>",
           "<voice like='emma' share='0.3'>single quotes</voice>",
           "<voice like=\"emma\" share=\"0.3\">not closed",
           "closed with none open</voice>",
           "<voice like=\"emma\" share=\"0.3\"><voice like=\"lily\" "
           "share=\"0.3\">nested</voice></voice>",
           "<voice like=\"emma\" share=\"0\">no share at all</voice>",
           "<voice like=\"emma\" share=\"1\">all of emma</voice>",
       }) {
    EXPECT_THROW(tts::SplitVoiceParts(text, Call()), std::runtime_error)
        << text;
  }
}

TEST(VoicePartsTest, AStopLeftOutsideAQuoteIsSaidWithTheQuote) {
  // British style puts the stop after the closing quote: alone it would be a silent part.
  const auto parts = tts::SplitVoiceParts(
      "<voice like=\"emma\">\"Stop\"</voice>. And then?", Call());
  ASSERT_EQ(parts.size(), 2u);
  EXPECT_EQ(parts[0].text, "\"Stop\".");
  EXPECT_EQ(parts[0].options.like, "emma");
  EXPECT_EQ(parts[1].text, "And then?");

  const auto first = tts::SplitVoiceParts(
      "\" <voice like=\"emma\">Stop.</voice>", Call());
  ASSERT_EQ(first.size(), 1u);
  EXPECT_EQ(first[0].text, "\" Stop.");
  EXPECT_EQ(first[0].options.like, "emma");
}

TEST(VoicePartsTest, ACurlyQuoteOrADashAloneIsNoPartOfItsOwn) {
  const auto quote = tts::SplitVoiceParts(
      "<voice like=\"emma\">\u201cStop.</voice>\u201d", Call());
  ASSERT_EQ(quote.size(), 1u);
  EXPECT_EQ(quote[0].text, "\u201cStop. \u201d");
  EXPECT_EQ(quote[0].options.like, "emma");
  const auto dash = tts::SplitVoiceParts(
      "<voice like=\"emma\">Stop.</voice> \u2014 <voice like=\"lily\">No.</voice>",
      Call());
  ASSERT_EQ(dash.size(), 2u);
  EXPECT_EQ(dash[0].options.like, "emma");
  EXPECT_EQ(dash[1].options.like, "lily");
  // A word in letters outside ASCII is a word.
  EXPECT_EQ(tts::SplitVoiceParts(
                "<voice like=\"emma\">Stop.</voice> \u00c9a", Call())
                .size(),
            2u);
}

TEST(VoicePartsTest, PartsInTheSameVoiceInARowAreOne) {
  const auto parts = tts::SplitVoiceParts(
      "<voice like=\"emma\">Yes.</voice> <voice like=\"emma\">I did.</voice> Then?",
      Call());
  ASSERT_EQ(parts.size(), 2u);
  EXPECT_EQ(parts[0].text, "Yes. I did.");
  EXPECT_EQ(parts[1].text, "Then?");
}

TEST(VoicePartsTest, AttributesMaySitOnTheirOwnLines) {
  const auto parts = tts::SplitVoiceParts(
      "Asked: <voice\n  like=\"emma\"\tshare=\"0.4\">Yes.</voice>", Call());
  ASSERT_EQ(parts.size(), 2u);
  EXPECT_EQ(parts[1].options.like, "emma");
  EXPECT_DOUBLE_EQ(parts[1].options.like_share, 0.4);
}

TEST(VoicePartsTest, WithNoShareTheTwoVoicesGenderPicksIt) {
  const auto parts =
      tts::SplitVoiceParts("<voice like=\"emma\">Yes.</voice>", Call());
  EXPECT_EQ(parts[0].options.like_share, 0.0); // the engine picks
  EXPECT_DOUBLE_EQ(tts::DefaultLikeShare("michael", "emma"),
                   tts::kLikeShareOtherSex);
  EXPECT_DOUBLE_EQ(tts::DefaultLikeShare("bella", "george"), 0.35);
  EXPECT_DOUBLE_EQ(tts::DefaultLikeShare("michael", "george"),
                   tts::kLikeShareSameSex);
  EXPECT_DOUBLE_EQ(tts::DefaultLikeShare("bella", "isabella"), 0.50);
  EXPECT_THROW(tts::DefaultLikeShare("bella", "nobody"), std::runtime_error);
}

TEST(VoicePartsTest, OtherAngleBracketsAreText) {
  const auto parts =
      tts::SplitVoiceParts("a < b and <voices> are text", Call());
  ASSERT_EQ(parts.size(), 1u);
}

TEST(VoicePartsTest, WithoutVoiceTagsIsWhatIsSaid) {
  EXPECT_EQ(
      tts::internal::WithoutVoiceTags(
          "Note? <voice like=\"emma\" share=\"0.35\">Water them.</voice> Yes."),
      "Note? Water them. Yes.");
}

} // namespace
