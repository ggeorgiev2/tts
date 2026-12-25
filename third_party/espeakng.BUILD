_MAC = glob(["espeakng_loader/libespeak-ng.1.52.0.dylib"], allow_empty = True)

_LINUX = glob(["espeakng_loader/libespeak-ng.so.1.52.0"], allow_empty = True)

filegroup(
    name = "library",
    srcs = _MAC + _LINUX,
    visibility = ["//visibility:public"],
)

filegroup(
    name = "data",
    srcs = glob(["espeakng_loader/espeak-ng-data/**"]),
    visibility = ["//visibility:public"],
)

exports_files(["espeakng_loader/espeak-ng-data/phontab"])
