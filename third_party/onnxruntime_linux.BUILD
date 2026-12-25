load("@rules_cc//cc:defs.bzl", "cc_import", "cc_library")

# Linux packages ship the SONAME as libonnxruntime.so.1.
cc_import(
    name = "onnxruntime_so",
    shared_library = "lib/libonnxruntime.so.1",
)

cc_library(
    name = "onnxruntime",
    hdrs = glob([
        "include/**/*.h",
        "include/**/*.inc",
    ]),
    includes = ["include"],
    visibility = ["//visibility:public"],
    deps = [":onnxruntime_so"],
)

exports_files([
    "LICENSE",
    "ThirdPartyNotices.txt",
])
