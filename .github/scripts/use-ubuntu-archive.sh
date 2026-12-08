#!/usr/bin/env bash
set -euo pipefail

apt_dir="${1:-/etc/apt}"
# Hosted runners can keep the Ubuntu URI in a source file or in a mirror list.
ubuntu_mirror='https?://(azure|([a-z0-9-]+\.)?ec2)\.archive\.ubuntu\.com/ubuntu([[:space:]/]|$)'
for source_file in "$apt_dir/sources.list" "$apt_dir/sources.list.d/ubuntu.list" \
    "$apt_dir/sources.list.d/ubuntu.sources" "$apt_dir/apt-mirrors.txt"; do
    if [[ -f "$source_file" ]] && grep -Eq "$ubuntu_mirror" "$source_file"; then
        sed -Ei "s@${ubuntu_mirror}@https://archive.ubuntu.com/ubuntu\\3@g" "$source_file"
    fi
done
