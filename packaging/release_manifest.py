#!/usr/bin/env python3
"""Bind two verified installer artifacts and their SPDX inventories to a CI run."""
import argparse
import hashlib
import json
import re
from pathlib import Path

from installer_sbom import INSTALLER_ID, REPOSITORY


def sha256(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def verify_installer(directory, installer, inventory, version, revision):
    document = json.loads((directory / inventory).read_text(encoding="utf-8"))
    packages = document["packages"]
    entries = [entry for entry in packages if entry["SPDXID"] == INSTALLER_ID]
    if document["spdxVersion"] != "SPDX-2.3" or len(entries) != 1 or len(packages) < 2:
        raise ValueError(f"Invalid installer inventory: {inventory}")
    entry = entries[0]
    if (entry["packageFileName"] != installer or entry["versionInfo"] != version
            or entry.get("sourceInfo") != f"Built from {REPOSITORY}/commit/{revision}."):
        raise ValueError(f"Installer identity or revision does not match {inventory}")
    digest = sha256(directory / installer)
    hashes = [checksum["checksumValue"] for checksum in entry["checksums"] if checksum["algorithm"] == "SHA256"]
    if hashes != [digest]:
        raise ValueError(f"SHA-256 for {installer} does not match {inventory}")
    return {
        "installer": {"file": installer, "sha256": digest},
        "sbom": {"file": inventory, "sha256": sha256(directory / inventory)},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("version")
    parser.add_argument("revision")
    parser.add_argument("run_id", type=int)
    args = parser.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+", args.version) or not re.fullmatch(r"[0-9a-f]{40}", args.revision):
        parser.error("Expected a numeric release version and a full Git revision")
    platforms = {
        "ubuntu-x64": (f"liveforge_{args.version}_amd64.deb", "ubuntu-x64.spdx.json"),
        "windows-x64": (f"LiveForge-{args.version}-windows-x64-setup.exe", "windows-x64.spdx.json"),
    }
    manifest = {
        "version": args.version,
        "revision": args.revision,
        "workflow_run": f"{REPOSITORY}/actions/runs/{args.run_id}",
        "platforms": {
            platform: verify_installer(args.directory, installer, inventory, args.version, args.revision)
            for platform, (installer, inventory) in platforms.items()
        },
    }
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "release-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    checksums = "".join(
        f"{file['sha256']}  {file['file']}\n" for platform in manifest["platforms"].values() for file in platform.values()
    )
    (args.output / "SHA256SUMS").write_text(checksums, encoding="utf-8")


if __name__ == "__main__":
    main()
