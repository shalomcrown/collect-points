#!/bin/bash
set -euo pipefail
# Build Linux (.deb), Windows (-win64.exe), and Android (.apk) packages and
# publish them as a GitHub Release with SHA-256 checksums.
#
# Usage: ./release.sh [options]
#
# Options:
#   --skip-build           Use existing packages in dist/ without rebuilding
#   --tag <tag>            Git tag for the release (default: v<CMake version>)
#   --repo <owner/repo>    Target GitHub repository (default: current git remote)
#   --notes <text>         Release notes (default: GitHub auto-generated notes)
#   --notes-file <path>    Release notes from a file
#   --draft                Create the release as a draft
#   --prerelease           Mark the release as a pre-release
#   --dry-run              Check artifacts and print the gh command without publishing
#   -h, --help             Show this help
#
# Requires the GitHub CLI (`gh`). Sign in once with: gh auth login

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

SKIP_BUILD=0
DRY_RUN=0
DRAFT=0
PRERELEASE=0
TAG=""
REPO=""
NOTES=""
NOTES_FILE=""

#================================================================================
usage() {
    grep '^#' "$0" | grep -v '^#!' | sed 's/^# \{0,1\}//'
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --skip-build) SKIP_BUILD=1; shift ;;
        --dry-run) DRY_RUN=1; shift ;;
        --draft) DRAFT=1; shift ;;
        --prerelease) PRERELEASE=1; shift ;;
        --tag) TAG="${2:-}"; shift 2 ;;
        --repo) REPO="${2:-}"; shift 2 ;;
        --notes) NOTES="${2:-}"; shift 2 ;;
        --notes-file) NOTES_FILE="${2:-}"; shift 2 ;;
        *) echo "Unknown argument: $1" >&2; usage >&2; exit 1 ;;
    esac
done

VERSION="$(sed -n 's/^project(point-collector VERSION \([0-9][0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
if [ -z "$VERSION" ]; then
    echo "Could not read project version from CMakeLists.txt." >&2
    exit 1
fi
if [ -z "$TAG" ]; then
    TAG="v${VERSION}"
fi

if [ -n "$NOTES_FILE" ] && [ ! -f "$NOTES_FILE" ]; then
    echo "Release notes file not found: $NOTES_FILE" >&2
    exit 1
fi

if [ "$SKIP_BUILD" -eq 0 ]; then
    echo "==> Running unit tests"
    "$ROOT/scripts/run-tests.sh"
    echo "==> Building Linux package"
    "$ROOT/build-linux.sh"
    echo "==> Building Windows installer"
    "$ROOT/build-windows.sh"
    echo "==> Building Android APK/AAB"
    "$ROOT/build-android.sh"
fi

DEB="$ROOT/dist/point-collector-${VERSION}-Linux.deb"
WIN="$ROOT/dist/point-collector-${VERSION}-win64.exe"
APK="$ROOT/dist/point-collector-${VERSION}-arm64-v8a.apk"
CHECKSUMS="$ROOT/dist/SHA256SUMS.txt"

for artifact in "$DEB" "$WIN" "$APK"; do
    if [ ! -f "$artifact" ]; then
        echo "Missing release artifact: $artifact" >&2
        echo "Run without --skip-build, or build the missing platform first." >&2
        exit 1
    fi
done

(
    cd "$ROOT/dist"
    sha256sum "${DEB##*/}" "${WIN##*/}" "${APK##*/}" > "${CHECKSUMS##*/}"
)

GH="$(command -v gh || true)"
if [ -z "$GH" ]; then
    echo "GitHub CLI (gh) not found. Install it from https://cli.github.com/" >&2
    exit 1
fi

args=(release create "$TAG" "$DEB" "$WIN" "$APK" "$CHECKSUMS" --title "Point Collector ${TAG}")
if [ -n "$REPO" ]; then
    args+=(--repo "$REPO")
fi
if [ -n "$NOTES_FILE" ]; then
    args+=(--notes-file "$NOTES_FILE")
elif [ -n "$NOTES" ]; then
    args+=(--notes "$NOTES")
else
    args+=(--generate-notes)
fi
if [ "$DRAFT" -eq 1 ]; then
    args+=(--draft)
fi
if [ "$PRERELEASE" -eq 1 ]; then
    args+=(--prerelease)
fi

if [ "$DRY_RUN" -eq 1 ]; then
    echo "Dry run — checksums written to ${CHECKSUMS}:"
    cat "$CHECKSUMS"
    echo
    echo "Would run:"
    printf '  %q' "$GH" "${args[@]}"
    echo
    exit 0
fi

if ! "$GH" auth status >/dev/null 2>&1; then
    echo "Not signed in to GitHub CLI. Run: gh auth login" >&2
    exit 1
fi

echo "==> Publishing GitHub Release ${TAG}"
"$GH" "${args[@]}"
