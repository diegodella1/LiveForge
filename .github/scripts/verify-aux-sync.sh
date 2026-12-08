#!/usr/bin/env bash
set -euo pipefail

binary=$1
python=$2
failed=0
fixture=()
for latency in 0 "$AUX_MIXER_LATENCY"; do
    directory="build/aux-sync-$latency"
    LIVEFORGE_TEST_AUX_AUDIO_MIX_MS="$latency" "$python" -u tools/verify_sync.py "$binary" "$directory" \
        --seconds 17 --period 5 --video-rate "$VIDEO_RATE" --bank-route direct --bank-aux --compare-iso \
        "${fixture[@]}" 2>&1 | tee "$directory.log" || failed=1
    LIVEFORGE_TEST_AUX_AUDIO_MIX_MS="$latency" "$python" -u tools/verify_srt_routes.py "$binary" \
        "$directory-srt" --video-sources 2>&1 | tee "$directory-srt.log" || failed=1
    fixture=(--fixture "$directory/flash-beep.mp4")
done
exit "$failed"
