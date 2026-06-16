#!/bin/bash
# release.sh - Package a build and post it to Discord
#
# Usage:
#   ./release.sh --armhf
#   ./release.sh --arm64
#   ./release.sh --armhf --message "Fixed black screen on Mali GPUs"
#
# Requires DISCORD_WEBHOOK_URL to be set in your environment or in
# a file called .discord_webhook (one line, just the URL).
#
# Prerequisites: zip curl

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

# --- Parse arguments ---
ARCH=""
EXTRA_MESSAGE=""
i=1
while [ $i -le $# ]; do
    arg="${!i}"
    case "$arg" in
        --armhf) ARCH="armhf" ;;
        --arm64) ARCH="arm64" ;;
        --message|-m)
            i=$((i+1))
            EXTRA_MESSAGE="${!i}"
            ;;
        *)
            echo "Unknown argument: $arg"
            echo "Usage: $0 --armhf|--arm64 [--message \"text\"]"
            exit 1
            ;;
    esac
    i=$((i+1))
done

if [ -z "$ARCH" ]; then
    echo "Error: specify --armhf or --arm64"
    echo "Usage: $0 --armhf|--arm64 [--message \"text\"]"
    exit 1
fi

# --- Load webhook URL ---
if [ -z "$DISCORD_WEBHOOK_URL" ]; then
    WEBHOOK_FILE="$SCRIPT_DIR/.discord_webhook"
    if [ -f "$WEBHOOK_FILE" ]; then
        DISCORD_WEBHOOK_URL="$(cat "$WEBHOOK_FILE" | tr -d '[:space:]')"
    fi
fi

if [ -z "$DISCORD_WEBHOOK_URL" ]; then
    echo "Error: DISCORD_WEBHOOK_URL not set."
    echo "  Option 1: export DISCORD_WEBHOOK_URL=https://discord.com/api/webhooks/..."
    echo "  Option 2: echo 'https://discord.com/api/webhooks/...' > .discord_webhook"
    exit 1
fi

# --- Resolve build directory and binary destination name ---
BUILD_BIN="$SCRIPT_DIR/pc/build32/bin"
if [ "$ARCH" = "armhf" ]; then
    DEVICE_LABEL="32-bit ARM (armhf) ALL beside trimui "
    # armhf binary goes in as "AnimalCrossing" (the .sh runs this for armhf devices)
    DEST_BINARY_NAME="AnimalCrossing"
elif [ "$ARCH" = "arm64" ]; then
    DEVICE_LABEL="64-bit ARM (arm64) TRIMUI"
    # arm64 binary goes in as "AnimalCrossing.arm64" (the .sh runs this for TrimUI)
    DEST_BINARY_NAME="AnimalCrossing.arm64"
fi

if [ ! -f "$BUILD_BIN/AnimalCrossing" ]; then
    echo "Error: binary not found at $BUILD_BIN/AnimalCrossing"
    echo "Run the build first:  ./build_make.sh --$ARCH"
    exit 1
fi

# --- Determine version from git ---
GIT_BRANCH="$(git -C "$SCRIPT_DIR" rev-parse --abbrev-ref HEAD 2>/dev/null || echo "unknown")"
GIT_HASH="$(git -C "$SCRIPT_DIR" rev-parse --short HEAD 2>/dev/null || echo "unknown")"
DATE_TAG="$(date +%Y-%m-%d)"
ZIP_NAME="AnimalCrossing-${ARCH}-${DATE_TAG}-${GIT_HASH}.zip"

# --- Assemble staging copy of port_files ---
# Structure:
#   port_files/
#     Animal Crossing.sh    <- PortMaster launcher (from repo)
#     ac-gc/
#       AnimalCrossing        (armhf) or AnimalCrossing.arm64 (arm64)
#       shaders/
#       rom/  save/  texture_pack/
STAGING_DIR="$(mktemp -d)"
STAGING_PORT="$STAGING_DIR/port_files"
STAGING_AC="$STAGING_PORT/ac-gc"

echo "=== Assembling port_files ==="

# Copy the entire repo port_files/ (launcher .sh, any other assets)
cp -r "$SCRIPT_DIR/port_files/." "$STAGING_PORT/"

# Create ac-gc subdirectory structure
mkdir -p "$STAGING_AC/shaders"
mkdir -p "$STAGING_AC/rom"
mkdir -p "$STAGING_AC/save"
mkdir -p "$STAGING_AC/texture_pack"

# Copy binary with the correct destination name
cp "$BUILD_BIN/AnimalCrossing" "$STAGING_AC/$DEST_BINARY_NAME"
chmod +x "$STAGING_AC/$DEST_BINARY_NAME"

# Copy shaders
if [ -d "$BUILD_BIN/shaders" ]; then
    cp -r "$BUILD_BIN/shaders/." "$STAGING_AC/shaders/"
fi

# --- Zip the whole port_files folder ---
ZIP_PATH="$STAGING_DIR/$ZIP_NAME"
echo "=== Zipping to $ZIP_NAME ==="
(cd "$STAGING_DIR" && zip -r "$ZIP_PATH" port_files)

ZIP_SIZE_KB=$(du -k "$ZIP_PATH" | cut -f1)
echo "    Size: ${ZIP_SIZE_KB} KB"

# --- Build Discord message ---
COMMIT_MSG="$(git -C "$SCRIPT_DIR" log -1 --pretty=format:'%s' 2>/dev/null || echo "")"

DISCORD_CONTENT="**Animal Crossing PC Port — New Build**
\`\`\`
Device : $DEVICE_LABEL
Branch : $GIT_BRANCH
Commit : $GIT_HASH — $COMMIT_MSG
Date   : $DATE_TAG
\`\`\`"

if [ -n "$EXTRA_MESSAGE" ]; then
    DISCORD_CONTENT="$DISCORD_CONTENT
$EXTRA_MESSAGE"
fi

DISCORD_CONTENT="$DISCORD_CONTENT
Extract to your ports folder. Place your disc image in \`ac-gc/rom/\`."

# --- Post to Discord ---
echo "=== Posting to Discord ==="
HTTP_STATUS=$(curl -s -o /dev/null -w "%{http_code}" \
    -F "payload_json={\"content\": $(printf '%s' "$DISCORD_CONTENT" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')}" \
    -F "file=@${ZIP_PATH};filename=${ZIP_NAME}" \
    "$DISCORD_WEBHOOK_URL")

if [ "$HTTP_STATUS" = "200" ] || [ "$HTTP_STATUS" = "204" ]; then
    echo "=== Done! Posted $ZIP_NAME to Discord ==="
else
    echo "Error: Discord returned HTTP $HTTP_STATUS"
    echo "The zip is still at: $ZIP_PATH"
    exit 1
fi

# --- Cleanup ---
rm -rf "$STAGING_DIR"
