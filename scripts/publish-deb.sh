#!/bin/bash
#
# publish-deb.sh - put a release's packages into the CDN's pool and publish them.
#
# This project's side of publishing is only ever "copy the .debs into the pool
# and ask the package repository to publish". Metadata, signing and the R2
# sync belong to that repository, so they live there and are called, not
# reimplemented here.
#
# Packages on the CDN are what terminals install by apt, so this refuses to run
# anywhere but the release branch. Test builds go onto a device by hand — see
# WORKFLOW.md, "Manual install".
#
# A release is several packages, one per target, each built against its own
# distro's Qt and carrying that suite in its version (3.7.1-1~noble). They are
# copied together and published once: the repository checks the product
# catalogue against the pool before it publishes anything, and a catalogue
# that offers a noble download while only the arm64 file is in the pool is
# refused - so publishing one target at a time cannot work. The catalogue
# entry (scripts/publish-product.sh) is written here too, between the copy
# and the publish: the only point at which it and the pool agree.
#
# Usage:
#   ./scripts/publish-deb.sh                  # every release target
#   ./scripts/publish-deb.sh arm64 bookworm   # only these
#   ./scripts/publish-deb.sh --dry-run
#
# Targets are build-deb.sh's:
#   arm64          T4xx terminals            robot-browser_<v>-1~bookworm_arm64.deb
#   bookworm       Debian 12 amd64, ITPC-200 robot-browser_<v>-1~bookworm_amd64.deb
#   ubuntu-24.04   Ubuntu 24.04 amd64        robot-browser_<v>-1~noble_amd64.deb
#   ubuntu-26.04   Ubuntu 26.04 amd64        robot-browser_<v>-1~resolute_amd64.deb
#   trixie         Debian 13 amd64           not released yet; only when named
# "amd64" still means bookworm amd64, as it did before Ubuntu was published.
#
# A target whose package is not built yet is built first, from this tree.
#
# Environment:
#   PACKAGE_REPO   path to the package repository checkout
#                  (default: /home/janz/data/package-repository)
#
# (C) 2017-2026, Radical Electronic Systems - www.radicalsystems.co.za

set -e

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PACKAGE_REPO="${PACKAGE_REPO:-/home/janz/data/package-repository}"
PACKAGE="robot-browser"

# What a release ships, and what scripts/publish-product.sh offers for download.
RELEASE_TARGETS="arm64 bookworm ubuntu-24.04 ubuntu-26.04"

TARGETS=""
DRY_RUN=false
for arg in "$@"; do
    case "$arg" in
        arm64|bookworm|trixie|ubuntu-24.04|ubuntu-26.04) TARGETS="$TARGETS $arg" ;;
        amd64)       TARGETS="$TARGETS bookworm" ;;
        --dry-run)   DRY_RUN=true ;;
        -h|--help)   sed -n '3,39p' "${BASH_SOURCE[0]}" | sed 's/^# \?//'; exit 0 ;;
        *)           echo "ERROR: unknown option '$arg'"; exit 1 ;;
    esac
done
TARGETS="${TARGETS:-$RELEASE_TARGETS}"

# The suite and architecture a target's package is built for. The suite is the
# codename the build container reports, so it is the same list build-deb.sh
# produces; a mismatch shows up as "not built" rather than a wrong file.
suite_of() {
    case "$1" in
        arm64|bookworm) echo "bookworm" ;;
        trixie)         echo "trixie" ;;
        ubuntu-24.04)   echo "noble" ;;
        ubuntu-26.04)   echo "resolute" ;;
    esac
}
arch_of() {
    case "$1" in
        arm64) echo "arm64" ;;
        *)     echo "amd64" ;;
    esac
}
deb_of() {
    echo "${PROJECT_DIR}/build-deb/${PACKAGE}_${VERSION}-1~$(suite_of "$1")_$(arch_of "$1").deb"
}

VERSION=$(tr -d '[:space:]' < "${PROJECT_DIR}/VERSION")
BRANCH=$(git -C "$PROJECT_DIR" rev-parse --abbrev-ref HEAD)

echo "Package:  ${PACKAGE} ${VERSION}-1"
echo "Targets: ${TARGETS}"
echo "Branch:   ${BRANCH}"
echo ""

# --- Checks -----------------------------------------------------------------

if [ "$BRANCH" != "main" ] && [ "$BRANCH" != "master" ]; then
    echo "ERROR: publishing is only allowed from the release branch."
    echo "You are on '${BRANCH}'. Promote first:"
    echo "  git checkout beta && git merge dev && git push origin beta"
    echo "  git checkout main && git merge beta && git push origin main"
    exit 1
fi

if [ -n "$(git -C "$PROJECT_DIR" status --porcelain)" ]; then
    echo "ERROR: working tree is not clean — commit or stash first."
    exit 1
fi

if ! git -C "$PROJECT_DIR" tag -l | grep -qx "v${VERSION}"; then
    echo "ERROR: version ${VERSION} is not tagged. Release it first:"
    echo "  ./release.sh && ./push-release.sh"
    exit 1
fi

for target in $TARGETS; do
    pool="${PACKAGE_REPO}/debian/pool/main/$(arch_of "$target")"
    if [ ! -d "$pool" ]; then
        echo "ERROR: pool directory not found: ${pool}"
        echo "Set PACKAGE_REPO to the package repository checkout."
        exit 1
    fi
done

for target in $TARGETS; do
    deb="$(deb_of "$target")"
    if [ ! -f "$deb" ]; then
        if [ "$DRY_RUN" = true ]; then
            echo "[DRY RUN] Would build:  $(basename "$deb")"
            continue
        fi
        echo "Package for ${target} not built yet — building."
        "${PROJECT_DIR}/scripts/build-deb.sh" "$target"
        if [ ! -f "$deb" ]; then
            echo "ERROR: building ${target} did not produce $(basename "$deb")"
            exit 1
        fi
    fi
done

# --- Publish ----------------------------------------------------------------

# Older versions of this package in the pool are KEPT, not removed. The
# download portal offers several versions of a product deliberately - a site
# running last season's terminals needs the build that matches them - and a
# product manifest listing a version whose file has been deleted is a broken
# download on a customer-facing page. apt still offers each suite its newest.
for target in $TARGETS; do
    deb="$(deb_of "$target")"
    pool="${PACKAGE_REPO}/debian/pool/main/$(arch_of "$target")"
    if [ "$DRY_RUN" = true ]; then
        [ -f "$deb" ] && echo "[DRY RUN] Would copy:   $(basename "$deb") -> ${pool}/"
    else
        cp "$deb" "${pool}/"
        echo "Copied:  $(basename "$deb")"
    fi
done

# The catalogue entry for this release, written once the files it offers are
# in the pool. Not before: its own check would find the downloads missing.
# And not after: the repository refuses to publish a pool whose catalogue
# still names the previous version. Here, between the two, both hold.
echo ""
if [ "$DRY_RUN" = true ]; then
    "${PROJECT_DIR}/scripts/publish-product.sh" --repo "$PACKAGE_REPO" --dry-run
else
    # Its closing "Staged. Publish it with sync-to-r2.sh" is for running it on
    # its own; here publish.sh below does that.
    "${PROJECT_DIR}/scripts/publish-product.sh" --repo "$PACKAGE_REPO"
fi

echo ""
cd "$PACKAGE_REPO"
if [ "$DRY_RUN" = true ]; then
    exec ./scripts/publish.sh --dry-run
fi
exec ./scripts/publish.sh
