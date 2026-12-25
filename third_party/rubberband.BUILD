load("@rules_cc//cc:defs.bzl", "cc_library")

package(default_visibility = ["//visibility:public"])

exports_files(["COPYING"])

# The sources match upstream rubberband-4.0.0/meson.build (library_sources + builtin resampler).
_RUBBERBAND_CPP = [
    "src/rubberband-c.cpp",
    "src/RubberBandStretcher.cpp",
    "src/RubberBandLiveShifter.cpp",
    "src/faster/AudioCurveCalculator.cpp",
    "src/faster/CompoundAudioCurve.cpp",
    "src/faster/HighFrequencyAudioCurve.cpp",
    "src/faster/SilentAudioCurve.cpp",
    "src/faster/PercussiveAudioCurve.cpp",
    "src/faster/R2Stretcher.cpp",
    "src/faster/StretcherChannelData.cpp",
    "src/faster/StretcherProcess.cpp",
    "src/common/Allocators.cpp",
    "src/common/FFT.cpp",
    "src/common/Log.cpp",
    "src/common/Profiler.cpp",
    "src/common/Resampler.cpp",
    "src/common/BQResampler.cpp",
    "src/common/StretchCalculator.cpp",
    "src/common/sysutils.cpp",
    "src/common/mathmisc.cpp",
    "src/common/Thread.cpp",
    "src/finer/R3Stretcher.cpp",
    "src/finer/R3LiveShifter.cpp",
]

# Release-style defines match meson when not building with debug.
_RB_RELEASE_DEFINES = [
    "-DNO_THREAD_CHECKS",
    "-DNO_TIMING",
    "-DNDEBUG",
]

cc_library(
    name = "upstream_headers",
    hdrs = glob([
        "rubberband/*.h",
    ]),
    includes = ["."],
)

cc_library(
    name = "upstream_dsp",
    srcs = _RUBBERBAND_CPP + glob(["src/**/*.h"]),
    includes = [
        ".",
        "src/common",
        "src/faster",
        "src/finer",
    ],
    copts = select({
        "@platforms//os:osx": [
            "-DHAVE_VDSP",
            "-DUSE_PTHREADS",
            "-DMALLOC_IS_ALIGNED",
            "-DUSE_BQRESAMPLER",
        ] + _RB_RELEASE_DEFINES,
        "@platforms//os:linux": [
            "-DUSE_BUILTIN_FFT",
            "-DUSE_PTHREADS",
            "-DHAVE_POSIX_MEMALIGN",
            "-DUSE_BQRESAMPLER",
        ] + _RB_RELEASE_DEFINES,
        "//conditions:default": [
            "-DUSE_BUILTIN_FFT",
            "-DUSE_PTHREADS",
            "-DUSE_BQRESAMPLER",
        ] + _RB_RELEASE_DEFINES,
    }),
    linkopts = select({
        "@platforms//os:osx": [
            "-framework",
            "Accelerate",
        ],
        "@platforms//os:linux": [
            "-pthread",
        ],
        "//conditions:default": [],
    }),
    deps = [
        ":upstream_headers",
    ],
)
