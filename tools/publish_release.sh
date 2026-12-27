#!/bin/bash
# Pack this host's tts CLI binaries and static library as a GitHub Release tarball.
# bazel run -c opt //:publish_release
# bazel run -c opt //:publish_release -- --dry-run --tag v0.1.0
set -euo pipefail

fail() {
    echo "publish_release: $*" >&2
    exit 1
}

usage() {
    cat <<'EOF'
publish_release: pack this host's tts as a GitHub Release tarball.

  bazel run -c opt //:publish_release
  bazel run -c opt //:publish_release -- --dry-run [--tag TAG] [--out-dir DIR]

  The release tag is the single tag on git HEAD. Tag that commit; a tag that is not on
  the remote yet is pushed once the package is ready, just before the upload.
  --tag is accepted only with --dry-run, for a packaging check that has no git tree.

  --platform NAME      darwin-arm64, darwin-x86_64, linux-x86_64 or linux-arm64
  --out-dir DIR        where to write the tarball (default: a new temp directory)
  --dry-run            write and verify the tarball; do not call gh or touch GitHub
  --remote NAME        git remote the tag is on, or is pushed to (default origin)
  --repo OWNER/NAME    GitHub repository (default ggeorgiev2/tts)
EOF
}

# --- locate files built by Bazel ------------------------------------------------

script_dir() {
    local src="${BASH_SOURCE[0]}"
    while [ -L "$src" ]; do
        local dir
        dir="$(cd "$(dirname "$src")" && pwd)"
        src="$(readlink "$src")"
        [[ "$src" != /* ]] && src="$dir/$src"
    done
    cd "$(dirname "$src")" && pwd
}

runfiles_root() {
    if [ -n "${RUNFILES_DIR:-}" ] && [ -d "$RUNFILES_DIR" ]; then
        echo "$RUNFILES_DIR"
        return
    fi
    if [ -d "${0}.runfiles" ]; then
        echo "${0}.runfiles"
        return
    fi
    local dir
    dir="$(script_dir)"
    if [ -d "$dir/publish_release.runfiles" ]; then
        echo "$dir/publish_release.runfiles"
        return
    fi
    if [ -d "$dir/../publish_release.runfiles" ]; then
        echo "$dir/../publish_release.runfiles"
        return
    fi
    echo ""
}

find_file() {
    local name="$1"
    shift
    local root candidate
    root="$(runfiles_root)"
    for candidate in "$@"; do
        if [ -n "$candidate" ] && [ -e "$candidate" ]; then
            echo "$candidate"
            return
        fi
    done
    if [ -n "$root" ]; then
        for candidate in \
            "$root/_main/$name" \
            "$root/tts/$name" \
            "$root/_main/${name#./}"; do
            if [ -e "$candidate" ]; then
                echo "$candidate"
                return
            fi
        done
        local found
        found="$(find "$root" -name "$(basename "$name")" -print -quit 2>/dev/null || true)"
        if [ -n "$found" ]; then
            echo "$found"
            return
        fi
    fi
    if [ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]; then
        for candidate in \
            "$BUILD_WORKSPACE_DIRECTORY/bazel-bin/$name" \
            "$BUILD_WORKSPACE_DIRECTORY/$name"; do
            if [ -e "$candidate" ]; then
                echo "$candidate"
                return
            fi
        done
    fi
    if [ -e "bazel-bin/$name" ]; then
        echo "bazel-bin/$name"
        return
    fi
    if [ -e "$name" ]; then
        echo "$name"
        return
    fi
    return 1
}

sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | awk '{print $1}'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | awk '{print $1}'
    else
        fail "need sha256sum or shasum"
    fi
}

detect_platform() {
    local os arch
    os="$(uname -s)"
    arch="$(uname -m)"
    case "$os" in
        Darwin) os="darwin" ;;
        Linux) os="linux" ;;
        *) fail "unsupported OS $os (need Darwin or Linux)" ;;
    esac
    case "$arch" in
        arm64 | aarch64) arch="arm64" ;;
        x86_64 | amd64) arch="x86_64" ;;
        *) fail "unsupported architecture $arch (need arm64 or x86_64)" ;;
    esac
    echo "${os}-${arch}"
}

valid_platform() {
    case "$1" in
        darwin-arm64 | darwin-x86_64 | linux-x86_64 | linux-arm64) return 0 ;;
        *) return 1 ;;
    esac
}

valid_tag() {
    local tag="$1"
    [ -n "$tag" ] || return 1
    # Clean tag: letters, digits, dots, underscores, plus, hyphen. No slash or space.
    [[ "$tag" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]] || return 1
    git check-ref-format "refs/tags/$tag" >/dev/null 2>&1
}

git_workspace() {
    if [ -n "${BUILD_WORKSPACE_DIRECTORY:-}" ]; then
        echo "$BUILD_WORKSPACE_DIRECTORY"
    else
        pwd
    fi
}

# The single tag that points at HEAD. Fails when HEAD is untagged or has more than one tag.
detect_head_tag() {
    local workspace tags count tag
    workspace="$(git_workspace)"
    git -C "$workspace" rev-parse --is-inside-work-tree >/dev/null 2>&1 \
        || fail "no git repository at $workspace; tag HEAD first"
    tags="$(git -C "$workspace" tag --points-at HEAD)"
    count=0
    tag=""
    if [ -n "$tags" ]; then
        count="$(printf '%s\n' "$tags" | grep -c . || true)"
        tag="$(printf '%s\n' "$tags" | head -n 1)"
    fi
    if [ "$count" -eq 0 ]; then
        fail "HEAD has no tag; tag this commit first"
    fi
    if [ "$count" -gt 1 ]; then
        fail "HEAD has multiple tags ($(printf '%s' "$tags" | tr '\n' ' ')); keep exactly one tag on HEAD"
    fi
    # Confirm describe agrees that this is an exact tag on HEAD.
    local described
    described="$(git -C "$workspace" describe --tags --exact-match HEAD 2>/dev/null)" \
        || fail "HEAD has no tag; tag this commit first"
    [ "$described" = "$tag" ] || fail "HEAD tag \"$tag\" does not match git describe \"$described\""
    echo "$tag"
}

verify_clean_work_tree() {
    local workspace status
    workspace="$(git_workspace)"
    status="$(git -C "$workspace" status --porcelain)"
    if [ -n "$status" ]; then
        fail "working tree is not clean; commit or stash changes before publishing"$'\n'"$status"
    fi
}

# A tag on the remote must resolve to the same commit as HEAD. Returns 1 when it is not there yet.
# Annotated tags are compared by the peeled refs/tags/TAG^{} SHA.
verify_remote_tag() {
    local tag="$1"
    local remote="$2"
    local workspace head_sha remote_out peeled plain remote_sha
    workspace="$(git_workspace)"
    head_sha="$(git -C "$workspace" rev-parse HEAD)"
    remote_out="$(git -C "$workspace" ls-remote --tags "$remote" "refs/tags/${tag}" "refs/tags/${tag}^{}")" \
        || fail "cannot read the tags of remote $remote"
    [ -n "$remote_out" ] || return 1
    peeled="$(printf '%s\n' "$remote_out" | awk -v ref="refs/tags/${tag}^{}" '$2 == ref { print $1; exit }')"
    plain="$(printf '%s\n' "$remote_out" | awk -v ref="refs/tags/${tag}" '$2 == ref { print $1; exit }')"
    if [ -n "$peeled" ]; then
        remote_sha="$peeled"
    else
        remote_sha="$plain"
    fi
    [ -n "$remote_sha" ] || fail "cannot read tag $tag on remote $remote"
    if [ "$remote_sha" != "$head_sha" ]; then
        fail "tag $tag on $remote is $remote_sha, but HEAD is $head_sha"
    fi
}

is_system_lib() {
    local path="$1"
    local base
    base="$(basename "$path")"
    case "$path" in
        /usr/lib/* | /usr/lib64/* | /lib/* | /lib64/* | /lib/x86_64-linux-gnu/* | /lib/aarch64-linux-gnu/* | /usr/lib/x86_64-linux-gnu/* | /usr/lib/aarch64-linux-gnu/*)
            return 0
            ;;
        /System/* | /usr/lib/system/* | /Library/Apple/*)
            return 0
            ;;
    esac
    case "$base" in
        linux-vdso.so.* | ld-linux*.so.* | ld-linux-*.so.* | libc.so.* | libm.so.* | libdl.so.* | libpthread.so.* | librt.so.* | libgcc_s.so.* | libstdc++.so.* | libresolv.so.* | libutil.so.*)
            return 0
            ;;
        libSystem*.dylib | libc++*.dylib | libobjc*.dylib | libc++abi*.dylib)
            return 0
            ;;
    esac
    return 1
}

# --- arguments -----------------------------------------------------------------

tag=""
platform=""
out_dir=""
dry_run=0
remote="origin"
push_tag=0
repo="ggeorgiev2/tts"
tag_from_flag=0

while [ $# -gt 0 ]; do
    case "$1" in
        -h | --help)
            usage
            exit 0
            ;;
        --tag)
            [ $# -ge 2 ] || fail "--tag needs a value"
            tag="$2"
            tag_from_flag=1
            shift 2
            ;;
        --tag=*)
            tag="${1#--tag=}"
            tag_from_flag=1
            shift
            ;;
        --remote)
            [ $# -ge 2 ] || fail "--remote needs a value"
            remote="$2"
            shift 2
            ;;
        --remote=*)
            remote="${1#--remote=}"
            shift
            ;;
        --platform)
            [ $# -ge 2 ] || fail "--platform needs a value"
            platform="$2"
            shift 2
            ;;
        --platform=*)
            platform="${1#--platform=}"
            shift
            ;;
        --out-dir)
            [ $# -ge 2 ] || fail "--out-dir needs a value"
            out_dir="$2"
            shift 2
            ;;
        --out-dir=*)
            out_dir="${1#--out-dir=}"
            shift
            ;;
        --repo)
            [ $# -ge 2 ] || fail "--repo needs a value"
            repo="$2"
            shift 2
            ;;
        --repo=*)
            repo="${1#--repo=}"
            shift
            ;;
        --dry-run)
            dry_run=1
            shift
            ;;
        --)
            shift
            ;;
        -*)
            fail "unknown option $1"
            ;;
        *)
            fail "unexpected argument $1; the release tag comes from git HEAD"
            ;;
    esac
done

if [ "$tag_from_flag" = 1 ] && [ "$dry_run" != 1 ]; then
    fail "--tag is only allowed with --dry-run; a real publish uses the tag on git HEAD"
fi

if [ "$tag_from_flag" = 1 ]; then
    [ -n "$tag" ] || fail "--tag needs a non-empty value"
    valid_tag "$tag" || fail "tag \"$tag\" is empty or not a clean git tag"
else
    tag="$(detect_head_tag)"
    valid_tag "$tag" || fail "tag \"$tag\" is empty or not a clean git tag"
    verify_clean_work_tree
    verify_remote_tag "$tag" "$remote" || push_tag=1
fi

if [ -z "$platform" ]; then
    platform="$(detect_platform)"
fi
valid_platform "$platform" || fail "platform \"$platform\" must be darwin-arm64, darwin-x86_64, linux-x86_64 or linux-arm64"

if [ -z "$out_dir" ]; then
    out_dir="$(mktemp -d "${TMPDIR:-/tmp}/tts-publish.XXXXXX")"
else
    mkdir -p "$out_dir"
    out_dir="$(cd "$out_dir" && pwd)"
fi

# --- gather build outputs ------------------------------------------------------

tts_cli="$(find_file tts_cli)" || fail "cannot find the built tts_cli; run through bazel run //:publish_release"
[ -f "$tts_cli" ] || fail "tts_cli is not a file: $tts_cli"
[ -x "$tts_cli" ] || chmod +x "$tts_cli"

text_cli="$(find_file text_cli)" || fail "cannot find the built text_cli; run through bazel run //:publish_release"
[ -f "$text_cli" ] || fail "text_cli is not a file: $text_cli"
[ -x "$text_cli" ] || chmod +x "$text_cli"

tts_static="$(find_file libtts_static.a)" || fail "cannot find libtts_static.a; run through bazel run //:publish_release"
tts_header="$(find_file include/tts/tts.h tts/tts.h)" || fail "cannot find include/tts/tts.h"
text_header="$(find_file include/tts/text.h tts/text.h)" || fail "cannot find include/tts/text.h"
check_header="$(find_file include/tts/check.h tts/check.h)" || fail "cannot find include/tts/check.h"
filter_header="$(find_file include/tts/filter.h tts/filter.h)" || fail "cannot find include/tts/filter.h"
filter_factory_header="$(find_file include/tts/filter_factory.h tts/filter_factory.h)" || fail "cannot find include/tts/filter_factory.h"
filter_pipeline_header="$(find_file include/tts/filter_pipeline.h tts/filter_pipeline.h)" || fail "cannot find include/tts/filter_pipeline.h"
restore_header="$(find_file include/tts/restore.h tts/restore.h)" || fail "cannot find include/tts/restore.h"
stt_header="$(find_file include/stt/stt.h stt/stt.h)" || fail "cannot find include/stt/stt.h"
module_bazel="$(find_file MODULE.bazel)" || true

workspace="${BUILD_WORKSPACE_DIRECTORY:-}"
if [ -z "$workspace" ]; then
    workspace="$(pwd)"
fi

# --- stage the prebuilt Bazel repository --------------------------------------

stage="$(mktemp -d "${TMPDIR:-/tmp}/tts-stage.XXXXXX")"
cleanup() {
    rm -rf "$stage"
}
trap cleanup EXIT

mkdir -p "$stage/bin" "$stage/lib" "$stage/include/tts" "$stage/include/stt"
cp "$tts_cli" "$stage/bin/tts_cli"
chmod u+w,a+x "$stage/bin/tts_cli"
cp "$text_cli" "$stage/bin/text_cli"
chmod u+w,a+x "$stage/bin/text_cli"
cp "$tts_static" "$stage/lib/libtts.a"
cp "$tts_header" "$stage/include/tts/tts.h"
cp "$text_header" "$stage/include/tts/text.h"
cp "$check_header" "$stage/include/tts/check.h"
cp "$filter_header" "$stage/include/tts/filter.h"
cp "$filter_factory_header" "$stage/include/tts/filter_factory.h"
cp "$filter_pipeline_header" "$stage/include/tts/filter_pipeline.h"
cp "$restore_header" "$stage/include/tts/restore.h"
cp "$stt_header" "$stage/include/stt/stt.h"

# The licence texts of what is linked in or shipped, from their own archives.
copy_licence() {
    local name="$1" file="$2" root found
    root="$(runfiles_root)"
    [ -n "$root" ] || fail "no runfiles to take the licence texts from; run through bazel run //:publish_release"
    found="$(find -L "$root" -path "*$name*/$file" -print -quit 2>/dev/null || true)"
    [ -n "$found" ] || fail "cannot find $file of $name"
    cp -L "$found" "$stage/licenses/$name-$file"
    chmod u+w "$stage/licenses/$name-$file"
}
mkdir -p "$stage/licenses"
copy_licence rubberband COPYING
copy_licence lame COPYING
copy_licence dr_libs LICENSE
copy_licence onnxruntime LICENSE
copy_licence onnxruntime ThirdPartyNotices.txt

copy_shared_lib() {
    local lib="$1"
    local real
    [ -e "$lib" ] || return 0
    if is_system_lib "$lib"; then
        return 0
    fi
    cp -L "$lib" "$stage/lib/$(basename "$lib")"
    chmod u+w "$stage/lib/$(basename "$lib")" || true
    real="$(readlink -f "$lib" || true)"
    if [ -n "$real" ] && [ -e "$real" ]; then
        cp -L "$real" "$stage/lib/$(basename "$real")"
        chmod u+w "$stage/lib/$(basename "$real")" || true
    fi
}

# Bundle any non-system shared libraries and point the binary at lib/.
# Inspect the original Bazel binary: a copied binary's $ORIGIN runpath no longer
# finds the solib directory, so ldd on the copy would miss libonnxruntime.
bundle_shared_libs() {
    local original="$1"
    local binary="$2"
    local os="${platform%%-*}"
    local bundled=0
    if [ "$os" = "linux" ]; then
        if command -v ldd >/dev/null 2>&1; then
            local line lib
            while IFS= read -r line; do
                lib="$(echo "$line" | awk '/=>/ {print $3}')"
                [ -n "$lib" ] && [ "$lib" != "not" ] || continue
                [ -e "$lib" ] || continue
                if is_system_lib "$lib"; then
                    continue
                fi
                copy_shared_lib "$lib"
                bundled=1
            done < <(ldd "$original")
        fi
        if command -v patchelf >/dev/null 2>&1; then
            patchelf --set-rpath '$ORIGIN/../lib' "$binary" \
                || fail "patchelf could not set rpath on $binary"
        elif command -v chrpath >/dev/null 2>&1; then
            chrpath -r '$ORIGIN/../lib' "$binary" \
                || fail "chrpath could not set rpath on $binary"
        elif [ "$bundled" = 1 ]; then
            fail "need patchelf or chrpath to point $binary at bundled libraries in lib/"
        fi
    elif [ "$os" = "darwin" ]; then
        if command -v otool >/dev/null 2>&1; then
            local lib
            while IFS= read -r lib; do
                [ -n "$lib" ] || continue
                case "$lib" in
                    @rpath/* | @loader_path/* | @executable_path/*) continue ;;
                esac
                [ -e "$lib" ] || continue
                if is_system_lib "$lib"; then
                    continue
                fi
                copy_shared_lib "$lib"
                bundled=1
                if command -v install_name_tool >/dev/null 2>&1; then
                    install_name_tool -change "$lib" "@executable_path/../lib/$(basename "$lib")" "$binary" || true
                fi
            done < <(otool -L "$original" | awk 'NR>1 {print $1}')
        fi
        if command -v install_name_tool >/dev/null 2>&1; then
            install_name_tool -add_rpath "@executable_path/../lib" "$binary" 2>/dev/null || true
        fi
    fi
}

bundle_shared_libs "$tts_cli" "$stage/bin/tts_cli"
bundle_shared_libs "$text_cli" "$stage/bin/text_cli"

# ONNX Runtime is also loaded with dlopen, so keep the SONAME next to the other libs.
ort_lib=""
for candidate in \
    "$(find_file libonnxruntime.so.1 || true)" \
    "$(find_file libonnxruntime.1.dylib || true)" \
    "$(find_file libonnxruntime.1.32.0.dylib || true)"; do
    if [ -n "$candidate" ] && [ -e "$candidate" ]; then
        ort_lib="$candidate"
        break
    fi
done
if [ -n "$ort_lib" ]; then
    copy_shared_lib "$ort_lib"
fi

# BUILD.bazel for the tarball: public libraries and CLIs.
os="${platform%%-*}"
linux_linkopts='"-lm", "-lpthread", "-ldl"'
macos_linkopts='"-framework", "Accelerate"'  # Rubber Band (vDSP)
if [ "$os" = "linux" ]; then
    default_linkopts="$linux_linkopts"
else
    default_linkopts="$macos_linkopts"
fi

cat > "$stage/BUILD.bazel" <<EOF
# Prebuilt tts for ${platform}. Depend on //:tts, //:text and //:check; //:tts_cli and //:text_cli are the binaries.
load("@rules_cc//cc:defs.bzl", "cc_import", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_import(
    name = "tts_native",
    static_library = "lib/libtts.a",
    alwayslink = True,
)

cc_library(
    name = "text",
    hdrs = [
        "include/tts/text.h",
        "include/tts/filter.h",
        "include/tts/filter_factory.h",
        "include/tts/filter_pipeline.h",
        "include/tts/restore.h",
    ],
    includes = ["include"],
    linkopts = select({
        "@platforms//os:linux": [${linux_linkopts}],
        "@platforms//os:macos": [${macos_linkopts}],
        "//conditions:default": [${default_linkopts}],
    }),
    deps = [":tts_native"],
)

cc_library(
    name = "tts",
    hdrs = ["include/tts/tts.h"],
    includes = ["include"],
    linkopts = select({
        "@platforms//os:linux": [${linux_linkopts}],
        "@platforms//os:macos": [${macos_linkopts}],
        "//conditions:default": [${default_linkopts}],
    }),
    deps = [":tts_native"],
)

cc_library(
    name = "check",
    hdrs = [
        "include/tts/check.h",
        "include/stt/stt.h",
        "include/tts/tts.h",
    ],
    includes = ["include"],
    linkopts = select({
        "@platforms//os:linux": [${linux_linkopts}],
        "@platforms//os:macos": [${macos_linkopts}],
        "//conditions:default": [${default_linkopts}],
    }),
    deps = [
        ":tts",
        ":tts_native",
    ],
)

alias(
    name = "tts_cli",
    actual = "bin/tts_cli",
)

alias(
    name = "text_cli",
    actual = "bin/text_cli",
)

exports_files([
    "bin/tts_cli",
    "bin/text_cli",
])
EOF

version="${tag#v}"
python3 - "$stage/MODULE.bazel" "$version" "${module_bazel:-}" <<'PY'
import pathlib, sys
dst, version, src = sys.argv[1], sys.argv[2], sys.argv[3]
pathlib.Path(dst).write_text(
    f'''"""tts: prebuilt text-to-speech library and command-line tool."""

module(
    name = "tts",
    version = "{version}",
)

bazel_dep(name = "apple_support", version = "2.14.0")
bazel_dep(name = "rules_cc", version = "0.2.30")
bazel_dep(name = "platforms", version = "1.0.0")
'''
)
PY

# --- tarball and checksum ------------------------------------------------------

asset="tts-${tag}-${platform}.tar.gz"
tarball="$out_dir/$asset"
checksum_file="$tarball.sha256"

# Deterministic-enough archive: sorted names, numeric owners.
tar -C "$stage" -czf "$tarball" \
    BUILD.bazel MODULE.bazel bin include lib licenses

sha="$(sha256_file "$tarball")"
printf '%s  %s\n' "$sha" "$asset" > "$checksum_file"

# --- verify the extracted tree -------------------------------------------------

verify_dir="$(mktemp -d "${TMPDIR:-/tmp}/tts-verify.XXXXXX")"
tar -C "$verify_dir" -xzf "$tarball"

[ -x "$verify_dir/bin/tts_cli" ] || fail "tarball is missing bin/tts_cli"
[ -x "$verify_dir/bin/text_cli" ] || fail "tarball is missing bin/text_cli"
[ -f "$verify_dir/include/tts/tts.h" ] || fail "tarball is missing include/tts/tts.h"
[ -f "$verify_dir/include/tts/text.h" ] || fail "tarball is missing include/tts/text.h"
[ -f "$verify_dir/include/tts/check.h" ] || fail "tarball is missing include/tts/check.h"
[ -f "$verify_dir/include/tts/filter.h" ] || fail "tarball is missing include/tts/filter.h"
[ -f "$verify_dir/include/tts/filter_factory.h" ] || fail "tarball is missing include/tts/filter_factory.h"
[ -f "$verify_dir/include/tts/filter_pipeline.h" ] || fail "tarball is missing include/tts/filter_pipeline.h"
[ -f "$verify_dir/include/tts/restore.h" ] || fail "tarball is missing include/tts/restore.h"
[ -f "$verify_dir/include/stt/stt.h" ] || fail "tarball is missing include/stt/stt.h"
[ -f "$verify_dir/BUILD.bazel" ] || fail "tarball is missing BUILD.bazel"
[ -f "$verify_dir/lib/libtts.a" ] || fail "tarball is missing lib/libtts.a"

help_out="$verify_dir/help.out"
if ! (cd "$verify_dir" && env -u RUNFILES_DIR -u RUNFILES_MANIFEST_FILE -u JAVA_RUNFILES -u TEST_SRCDIR \
        ./bin/tts_cli help > "$help_out"); then
    fail "extracted bin/tts_cli help failed"
fi
grep -q "text to speech" "$help_out" || fail "extracted bin/tts_cli help printed unexpected output"

text_help_out="$verify_dir/text-help.out"
if ! (cd "$verify_dir" && env -u RUNFILES_DIR -u RUNFILES_MANIFEST_FILE -u JAVA_RUNFILES -u TEST_SRCDIR \
        ./bin/text_cli help > "$text_help_out"); then
    fail "extracted bin/text_cli help failed"
fi
grep -q "tts-text" "$text_help_out" || fail "extracted bin/text_cli help printed unexpected output"

# Link a tiny program against the prebuilt headers and archive: no missing symbols.
smoke_cc="$verify_dir/smoke.cc"
smoke_bin="$verify_dir/smoke"
cat > "$smoke_cc" <<'EOF'
#include <tts/check.h>
#include <tts/filter.h>
#include <tts/filter_factory.h>
#include <tts/filter_pipeline.h>
#include <tts/restore.h>
#include <tts/text.h>
#include <tts/tts.h>
#include <iostream>
int main() {
    if (tts::Engines().empty() || tts::TextFilters().empty()) {
        return 1;
    }
    std::cout << tts::Engines()[0] << "\n";
    return tts::Engines()[0] == "kokoro" ? 0 : 1;
}
EOF

pick_cxx() {
    local candidate
    if [ -n "${CXX:-}" ]; then
        echo "$CXX"
        return
    fi
    for candidate in g++ clang++ c++; do
        if command -v "$candidate" >/dev/null 2>&1; then
            if echo '#include <cstddef>' | "$candidate" -std=c++20 -x c++ -c - -o /dev/null >/dev/null 2>&1; then
                echo "$candidate"
                return
            fi
        fi
    done
    fail "need a C++20 compiler to verify the prebuilt library"
}

cxx="$(pick_cxx)"

# System clang on macOS defaults to an older deployment target than the objects
# Bazel just built, and ld then warns about every archive member.
if [ "$os" = "darwin" ] && [ -z "${MACOSX_DEPLOYMENT_TARGET:-}" ]; then
    MACOSX_DEPLOYMENT_TARGET="$(vtool -show-build "$verify_dir/bin/tts_cli" | awk '/minos / { print $2; exit }')"
    [ -n "$MACOSX_DEPLOYMENT_TARGET" ] || fail "cannot read the macOS deployment target of bin/tts_cli"
    export MACOSX_DEPLOYMENT_TARGET
fi

link_libs=(-framework Accelerate)  # Rubber Band (vDSP)
if [ "$os" = "linux" ]; then
    link_libs=(-lm -lpthread -ldl)
fi

# GNU ld scans an archive once; --whole-archive matches alwayslink in the tarball BUILD.
whole_start=()
whole_end=()
if [ "$os" = "linux" ]; then
    whole_start=(-Wl,--whole-archive)
    whole_end=(-Wl,--no-whole-archive)
fi

# bash 3.2 with set -u treats "${arr[@]}" as unbound when arr is empty (macOS /bin/bash).
if ! "$cxx" -std=c++20 -O0 -I "$verify_dir/include" "$smoke_cc" \
        ${whole_start[@]+"${whole_start[@]}"} "$verify_dir/lib/libtts.a" ${whole_end[@]+"${whole_end[@]}"} \
        ${link_libs[@]+"${link_libs[@]}"} -o "$smoke_bin"; then
    fail "smoke link against lib/libtts.a failed"
fi
smoke_out="$("$smoke_bin")" || fail "smoke binary failed to run"
[ "$smoke_out" = "kokoro" ] || fail "smoke binary printed $smoke_out"

rm -rf "$verify_dir"

url="https://github.com/${repo}/releases/download/${tag}/${asset}"

print_snippet() {
    cat <<EOF

sha256: ${sha}

http_archive(
    name = "tts",
    sha256 = "${sha}",
    urls = ["${url}"],
)

# The same tarball works as:
archive_override(
    module_name = "tts",
    sha256 = "${sha}",
    urls = ["${url}"],
)
EOF
}

echo "wrote $tarball"
echo "wrote $checksum_file"
echo "out-dir: $out_dir"
echo "platform: $platform"
print_snippet

if [ "$dry_run" = 1 ]; then
    echo
    [ "$push_tag" = 0 ] || echo "tag $tag is not on $remote yet; publishing pushes it"
    echo "dry-run: GitHub was not touched"
    exit 0
fi

# --- publish -------------------------------------------------------------------

command -v gh >/dev/null 2>&1 || fail "gh is not installed; install GitHub CLI or pass --dry-run"
gh auth status >/dev/null 2>&1 || fail "gh is not authenticated; run gh auth login"

cd "$(git_workspace)"

upload_missing="$(find_file tools/upload_missing.sh)" || fail "cannot find tools/upload_missing.sh"
# Pushed only now: the tag starts the release workflow, which builds the platforms that the release
# still lacks a moment later.
[ "$push_tag" = 0 ] || git push "$remote" "refs/tags/$tag"
bash "$upload_missing" "$repo" "$tag" "$tarball"
# A package published before stays, so its checksum is the one to pin.
sha="$(gh release download "$tag" --repo "$repo" --pattern "$asset.sha256" --output - | awk '{print $1}')"

release_url="$(gh release view "$tag" --repo "$repo" --json url -q .url)"
asset_url="https://github.com/${repo}/releases/download/${tag}/${asset}"
sha_url="${asset_url}.sha256"

echo
echo "release: $release_url"
echo "asset: $asset_url"
echo "checksum: $sha_url"
print_snippet
