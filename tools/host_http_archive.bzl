"""Download a host-specific http_archive (ONNX Runtime, espeak-ng)."""

def _host_platform(repository_ctx):
    os_name = repository_ctx.os.name
    arch = repository_ctx.os.arch
    if os_name == "mac os x":
        os_key = "darwin"
    elif os_name == "linux":
        os_key = "linux"
    else:
        fail("unsupported OS %s" % os_name)
    if arch in ["aarch64", "arm64"]:
        arch_key = "arm64"
    elif arch in ["x86_64", "amd64"]:
        arch_key = "x86_64"
    else:
        fail("unsupported architecture %s" % arch)
    return "%s-%s" % (os_key, arch_key)

def _host_http_archive_impl(repository_ctx):
    platform = _host_platform(repository_ctx)
    urls = repository_ctx.attr.urls_by_platform
    sha256s = repository_ctx.attr.sha256_by_platform
    prefixes = repository_ctx.attr.strip_prefix_by_platform
    build_files = repository_ctx.attr.build_file_by_platform
    if platform not in urls or platform not in sha256s:
        fail("%s has no archive for %s" % (repository_ctx.attr.name, platform))
    kwargs = {
        "url": urls[platform],
        "sha256": sha256s[platform],
    }
    if platform in prefixes and prefixes[platform]:
        kwargs["stripPrefix"] = prefixes[platform]
    if repository_ctx.attr.type:
        kwargs["type"] = repository_ctx.attr.type
    repository_ctx.download_and_extract(**kwargs)
    build_file = build_files.get(platform, repository_ctx.attr.build_file)
    if build_file:
        repository_ctx.symlink(repository_ctx.path(build_file), "BUILD.bazel")

host_http_archive = repository_rule(
    implementation = _host_http_archive_impl,
    attrs = {
        "urls_by_platform": attr.string_dict(mandatory = True),
        "sha256_by_platform": attr.string_dict(mandatory = True),
        "strip_prefix_by_platform": attr.string_dict(),
        "build_file_by_platform": attr.string_keyed_label_dict(allow_files = True),
        "build_file": attr.label(allow_single_file = True),
        "type": attr.string(),
    },
)
