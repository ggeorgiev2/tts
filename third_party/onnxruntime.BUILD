load("@rules_cc//cc:defs.bzl", "cc_import", "cc_library")

# The library asks to be found as libonnxruntime.1.dylib (its install name), so it is given
# that file name.
genrule(
    name = "named_dylib",
    srcs = ["lib/libonnxruntime.1.32.0.dylib"],
    outs = ["libonnxruntime.1.dylib"],
    cmd = "cp $< $@",
)

cc_import(
    name = "onnxruntime_dylib",
    shared_library = ":libonnxruntime.1.dylib",
)

cc_library(
    name = "onnxruntime",
    hdrs = glob([
        "include/**/*.h",
        "include/**/*.inc",
    ]),
    includes = ["include"],
    visibility = ["//visibility:public"],
    deps = [":onnxruntime_dylib"],
)

exports_files([
    "LICENSE",
    "ThirdPartyNotices.txt",
])
