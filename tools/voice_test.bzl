"""Tests that speak with the pinned model."""

load("@rules_cc//cc:defs.bzl", "cc_test")

COPTS = [
    "-std=c++20",
    "-Wall",
    "-Wextra",
]

# The dictionaries, and espeak-ng for the words they lack.
DICTIONARY_DATA = [
    "//models:dictionaries",
    "@misaki//:misaki/data/us_gold.json",
]

DICTIONARY_ENV = {"TTS_TEST_US_GOLD": "$(rlocationpath @misaki//:misaki/data/us_gold.json)"}

ESPEAK_DATA = [
    "//models:espeak_data",
    "//models:espeak_library",
    "@espeakng//:espeakng_loader/espeak-ng-data/phontab",
]

ESPEAK_ENV = {
    "TTS_TEST_ESPEAK_LIBRARY": "$(rlocationpath //models:espeak_library)",
    "TTS_TEST_ESPEAK_PHONTAB": "$(rlocationpath @espeakng//:espeakng_loader/espeak-ng-data/phontab)",
}

def voice_data(voices):
    return DICTIONARY_DATA + ["//models:kokoro"] + ["//models:voice_" + voice for voice in voices]

def voice_env(voices):
    # The tests take the folder of the voice file.
    return DICTIONARY_ENV | {
        "TTS_TEST_MODEL": "$(rlocationpath //models:kokoro)",
        "TTS_TEST_VOICE": "$(rlocationpath //models:voice_%s)" % voices[0],
    }

MODEL_TAGS = [
    "cpu:4",  # the threads of one engine
    "model",
]

# One check of real speech, in test/voice/<name>_test.cc. `voices` are the voice files it speaks
# with and `deps` the layers it tests: nothing else reruns it. No recognizer: only check_test and
# cli_check_test hear speech back.
# `espeak`: for a text with a word the dictionaries lack.
def voice_test(name, voices, deps, espeak = False, **kwargs):
    cc_test(
        name = name + "_voice_test",
        size = "medium",
        srcs = ["test/voice/%s_test.cc" % name],
        copts = COPTS,
        data = voice_data(voices) + (ESPEAK_DATA if espeak else []),
        env = voice_env(voices) | (ESPEAK_ENV if espeak else {}),
        tags = MODEL_TAGS,
        deps = deps + [
            ":voice_test_tools",
            "@googletest//:gtest_main",
        ],
        **kwargs
    )
