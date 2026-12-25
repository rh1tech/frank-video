#!/bin/bash
#
# frank-video — an MPEG-1 video player for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-video
#
# Licensed under the GNU General Public License v3.0 or later.
# See LICENSE for the full license text.
#
# The release images, one a board.
#
# Usage: ./release.sh [A.BB] [--publish]   (asks when the version is not given)
# Output: release/<board>_frank-video_<output>_A_BB.uf2


set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
CYAN='\033[0;36m'
NC='\033[0m' # No Color

# --publish: also tag vVERSION, push the tag and make a GitHub release (gh)
PUBLISH=0
ARGS=()
for a in "$@"; do
    case "$a" in
        --publish) PUBLISH=1 ;;
        *) ARGS+=("$a") ;;
    esac
done
set -- ${ARGS[@]+"${ARGS[@]}"}

# Version file
VERSION_FILE="version.txt"

# Read last version or initialize
if [[ -f "$VERSION_FILE" ]]; then
    read -r LAST_MAJOR LAST_MINOR < "$VERSION_FILE"
else
    LAST_MAJOR=1
    LAST_MINOR=0
fi

# Calculate next version (for default suggestion)
NEXT_MINOR=$((LAST_MINOR + 1))
NEXT_MAJOR=$LAST_MAJOR
if [[ $NEXT_MINOR -ge 100 ]]; then
    NEXT_MAJOR=$((NEXT_MAJOR + 1))
    NEXT_MINOR=0
fi

# Version input: from command line arg or interactive prompt
echo ""
echo -e "${CYAN}┌─────────────────────────────────────────────────────────────────┐${NC}"
echo -e "${CYAN}│                    frank-video Release Builder                  │${NC}"
echo -e "${CYAN}└─────────────────────────────────────────────────────────────────┘${NC}"
echo ""
echo -e "Last version: ${YELLOW}${LAST_MAJOR}.$(printf '%02d' $LAST_MINOR)${NC}"
echo ""

DEFAULT_VERSION="${NEXT_MAJOR}.$(printf '%02d' $NEXT_MINOR)"
if [[ -n "$1" ]]; then
    INPUT_VERSION="$1"
    echo -e "Version from command line: ${GREEN}${INPUT_VERSION}${NC}"
else
    read -p "Enter version [default: $DEFAULT_VERSION]: " INPUT_VERSION
    INPUT_VERSION=${INPUT_VERSION:-$DEFAULT_VERSION}
fi

# Parse version (handle both "1.00" and "1 00" formats)
if [[ "$INPUT_VERSION" == *"."* ]]; then
    MAJOR="${INPUT_VERSION%%.*}"
    MINOR="${INPUT_VERSION##*.}"
else
    read -r MAJOR MINOR <<< "$INPUT_VERSION"
fi

# Remove leading zeros for arithmetic, then re-pad
MINOR=$((10#$MINOR))
MAJOR=$((10#$MAJOR))

# Validate
if [[ $MAJOR -lt 1 ]]; then
    echo -e "${RED}Error: Major version must be >= 1${NC}"
    exit 1
fi
if [[ $MINOR -lt 0 || $MINOR -ge 100 ]]; then
    echo -e "${RED}Error: Minor version must be 0-99${NC}"
    exit 1
fi

# Format version string
VERSION="${MAJOR}_$(printf '%02d' $MINOR)"
echo ""
echo -e "${GREEN}Building release version: ${MAJOR}.$(printf '%02d' $MINOR)${NC}"

# Save new version
echo "$MAJOR $MINOR" > "$VERSION_FILE"

# Create release directory
RELEASE_DIR="$SCRIPT_DIR/release"
mkdir -p "$RELEASE_DIR"

# An image a board, HDMI: it starts at the safe clocks and runs at the
# settings'. No DVI images: the HDMI image is DVI while the sound is not on
# HDMI. The UKTailwind (TW) is left out: frank-sdk marks it unstable.
CONFIGS=()
for b in ${BOARDS:-M1 M2 NA NB FZ FN Z0 OP AF OL PB}; do CONFIGS+=("$b hdmi"); done
# and composite's, for the two boards that have it (FRANK PGA rev A and rev B)
[[ -n "${BOARDS:-}" ]] || CONFIGS+=("M2 composite" "PB cvbs")

BUILD=build/release
BUILD_COUNT=0
SUCCEEDED=()
FAILED=0
TOTAL_BUILDS=${#CONFIGS[@]}

echo ""
echo -e "${YELLOW}Building $TOTAL_BUILDS firmware variants...${NC}"
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"

# JOBS of them at a time, each in a folder of its own
JOBS=${JOBS:-3}
build_one() {   # board, output
    local dir="$BUILD/$1-$2"
    rm -rf "$dir"
    mkdir -p "$dir"
    cmake -S . -B "$dir" -G Ninja -DFRANK_BOARD="$1" -DFRANK_VIDEO_OUT="$2" -DCMAKE_BUILD_TYPE=Release > "$dir.log" 2>&1 \
        && cmake --build "$dir" -j4 >> "$dir.log" 2>&1 && touch "$dir/built"
}
for ((i = 0; i < TOTAL_BUILDS; i += JOBS)); do
    for config in "${CONFIGS[@]:i:JOBS}"; do
        read -r BOARD OUT <<< "$config"
        build_one "$BOARD" "$OUT" &
    done
    wait
    for config in "${CONFIGS[@]:i:JOBS}"; do
        read -r BOARD OUT <<< "$config"
        BUILD_COUNT=$((BUILD_COUNT + 1))
        echo -e "${CYAN}[$BUILD_COUNT/$TOTAL_BUILDS] $BOARD $OUT${NC}"
        if [[ -f "$BUILD/$BOARD-$OUT/built" ]]; then
            UF2=$(ls "$BUILD/$BOARD-$OUT"/*_frank-video_*.uf2 | head -1)
            OUTPUT_NAME="$(basename "$UF2" .uf2)_${VERSION}.uf2"
            cp "$UF2" "$RELEASE_DIR/$OUTPUT_NAME"
            SUCCEEDED+=("$OUTPUT_NAME")
            echo -e "  ${GREEN}✓ Success${NC} → release/$OUTPUT_NAME"
        else
            echo -e "  ${RED}✗ Build failed${NC}: $BUILD/$BOARD-$OUT.log"
            FAILED=$((FAILED + 1))
        fi
    done
done

# Clean up (the logs of a failed one stay)
[[ $FAILED -gt 0 ]] || rm -rf "$BUILD"

echo ""
echo "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━"
if [[ $FAILED -gt 0 ]]; then echo -e "${RED}$FAILED variant(s) failed${NC}"; exit 1; fi
echo -e "${GREEN}Release build complete!${NC}"
echo ""
echo "Release files in: $RELEASE_DIR/"
echo ""
ls -la "$RELEASE_DIR"/*_frank-video*_${VERSION}.uf2 2>/dev/null | awk '{print "  " $9 " (" $5 " bytes)"}'
echo ""
echo -e "Version: ${CYAN}${MAJOR}.$(printf '%02d' $MINOR)${NC}"

if [[ $PUBLISH -eq 1 ]]; then
    VDOT="${MAJOR}.$(printf '%02d' $MINOR)"
    TAG="v${VDOT}"
    NOTES="$RELEASE_DIR/notes_${VERSION}.md"
    cat > "$NOTES" <<NOTES_EOF
An MPEG-1 video player for the FRANK boards and their relatives (RP2350, 8 MB PSRAM, HDMI or composite, USB or PS/2 keyboard, gamepads).

**Install**

1. Pick the firmware of your board (the first letters of its name; the README lists them).
   Hold BOOTSEL, plug the board in, and copy it to the RP2350 drive (or
   \`picotool load -f FILE.uf2\`).
2. Convert your films with \`tools/convert_video.sh\` and copy them to \`/video\` on the SD
   card (FAT32 or exFAT).
3. Start the board. F12: the settings.
NOTES_EOF
    git add "$VERSION_FILE"
    git commit -m "Release ${VDOT}" -- "$VERSION_FILE" || true
    git tag -a "$TAG" -m "frank-video ${VDOT}"
    git push origin HEAD "$TAG"
    gh release create "$TAG" "${SUCCEEDED[@]/#/$RELEASE_DIR/}" --title "frank-video ${VDOT}" --notes-file "$NOTES"
    echo -e "${GREEN}Published ${TAG}${NC}"
fi
