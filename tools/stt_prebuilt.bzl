"""Fetch the prebuilt @stt GitHub Release tarball for this host."""

_REPO = "ggeorgiev2/stt"

def _host_platform(repository_ctx):
    os_name = repository_ctx.os.name
    arch = repository_ctx.os.arch
    if os_name == "mac os x":
        os_key = "darwin"
    elif os_name == "linux":
        os_key = "linux"
    else:
        fail("unsupported OS %s for prebuilt stt (need macOS or Linux)" % os_name)
    if arch in ["aarch64", "arm64"]:
        arch_key = "arm64"
    elif arch in ["x86_64", "amd64"]:
        arch_key = "x86_64"
    else:
        fail("unsupported architecture %s for prebuilt stt (need arm64 or x86_64)" % arch)
    return "%s-%s" % (os_key, arch_key)

def _stt_prebuilt_impl(repository_ctx):
    tag = repository_ctx.attr.tag
    platform = _host_platform(repository_ctx)
    sha256s = repository_ctx.attr.sha256s
    if platform not in sha256s:
        fail(("no prebuilt stt for %s at %s. Check out %s in ggeorgiev2/stt, " +
              "run bazel run -c opt //:publish_release, and add the printed sha256 " +
              "to MODULE.bazel.") % (platform, tag, tag))
    asset = "stt-%s-%s.tar.gz" % (tag, platform)
    url = "https://github.com/%s/releases/download/%s/%s" % (_REPO, tag, asset)
    repository_ctx.download_and_extract(url = url, sha256 = sha256s[platform])

stt_prebuilt_repo = repository_rule(
    implementation = _stt_prebuilt_impl,
    attrs = {
        "tag": attr.string(mandatory = True),
        "sha256s": attr.string_dict(mandatory = True),
    },
)

def _stt_prebuilt_extension_impl(module_ctx):
    tag = None
    sha256s = None
    for mod in module_ctx.modules:
        for release in mod.tags.release:
            if tag != None:
                fail("define the stt release tag in one place in MODULE.bazel")
            tag = release.tag
            sha256s = release.sha256s
    if tag == None:
        fail("MODULE.bazel must call stt_prebuilt.release(tag = ..., sha256s = ...)")
    stt_prebuilt_repo(
        name = "stt",
        tag = tag,
        sha256s = sha256s,
    )

stt_prebuilt = module_extension(
    implementation = _stt_prebuilt_extension_impl,
    tag_classes = {
        "release": tag_class(attrs = {
            "tag": attr.string(mandatory = True),
            "sha256s": attr.string_dict(mandatory = True),
        }),
    },
)
