#!/usr/bin/env python3
"""Generate an SPDX document for a specific installer and its package inventory."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import subprocess
from urllib.parse import quote


REPOSITORY = "https://github.com/diegodella1/LiveForge"
NOASSERTION = "NOASSERTION"
INSTALLER_ID = "SPDXRef-Installer"


def command(*args):
    return subprocess.check_output(args, text=True, env={**os.environ, "LC_ALL": "C"})


def ubuntu_packages(installer):
    package = command("dpkg-deb", "-f", installer, "Package").strip()
    version = command("dpkg-deb", "-f", installer, "Version").strip()
    architecture = command("dpkg-deb", "-f", installer, "Architecture").strip()
    status_format = "${db:Status-Status}\t${Package}\t${Architecture}\t${Version}\n"
    installed = {}
    for row in command("dpkg-query", "-W", "-f=" + status_format).splitlines():
        status, name, arch, installed_version = row.split("\t")
        if status == "installed":
            installed[name, arch] = installed_version
    if installed.get((package, architecture)) != version:
        raise ValueError(f"Install {installer.name} before collecting its runtime dependencies")
    closure = command(
        "apt-cache", "depends", "--recurse", "--installed", "--no-recommends", "--no-suggests",
        "--no-conflicts", "--no-breaks", "--no-replaces", "--no-enhances", package,
    )
    names = set()
    for line in closure.splitlines():
        if (line and not line[0].isspace()) or line.startswith("    "):
            names.add(line.strip())
    components = []
    for (name, arch), installed_version in sorted(installed.items()):
        if name == package:
            continue
        if f"{name}:{arch}" in names or (name in names and arch in (architecture, "all")):
            notice = Path("/usr/share/doc") / name / "copyright"
            provenance = f"Ubuntu package, architecture {arch}."
            if notice.is_file():
                provenance += f" Notices at {notice} after installation."
            components.append((f"{name}:{arch}", installed_version, provenance))
    if not components:
        raise ValueError("The installed runtime dependency inventory is empty")
    return version, components


def windows_packages(inventory):
    components = {}
    for line in inventory.read_text(encoding="utf-8").splitlines():
        name, version = line.split()
        if name in components:
            raise ValueError(f"Duplicate runtime package {name}")
        components[name] = (name, version, "MSYS2 package recorded by the Windows staging process.")
    if not components:
        raise ValueError("The Windows runtime package inventory is empty")
    return [components[name] for name in sorted(components)]


def entry(identity, name, version, **fields):
    return {
        "SPDXID": identity,
        "name": name,
        "versionInfo": version,
        "downloadLocation": NOASSERTION,
        "filesAnalyzed": False,
        "licenseConcluded": NOASSERTION,
        "licenseDeclared": NOASSERTION,
        "copyrightText": NOASSERTION,
        **fields,
    }


def document(installer, version, components, relationship, scope):
    with installer.open("rb") as source:
        checksum = hashlib.file_digest(source, "sha256").hexdigest()
    date = datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")
    package = entry(INSTALLER_ID, "LiveForge", version, packageFileName=installer.name,
                    checksums=[{"algorithm": "SHA256", "checksumValue": checksum}])
    if revision := os.environ.get("GITHUB_SHA"):
        package["sourceInfo"] = f"Built from {REPOSITORY}/commit/{revision}."
    packages = [package]
    relationships = [{"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES",
                      "relatedSpdxElement": INSTALLER_ID}]
    for index, (name, component_version, provenance) in enumerate(components, 1):
        identity = f"SPDXRef-Component-{index}"
        packages.append(entry(identity, name, component_version, comment=provenance))
        relationships.append({"spdxElementId": INSTALLER_ID, "relationshipType": relationship,
                              "relatedSpdxElement": identity})
    return {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": installer.name,
        "documentNamespace": f"{REPOSITORY}/spdx/{quote(installer.name)}/{checksum}/{date}",
        "creationInfo": {"created": date, "creators": ["Tool: LiveForge installer inventory"]},
        "comment": scope,
        "packages": packages,
        "relationships": relationships,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("installer", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--windows-packages", type=Path)
    parser.add_argument("--version", help="LiveForge version for the Windows setup")
    args = parser.parse_args()
    if args.windows_packages:
        if not args.version:
            parser.error("--windows-packages requires --version")
        components = windows_packages(args.windows_packages)
        data = document(args.installer, args.version, components, "CONTAINS",
                        "Package owners recorded for files deployed from MSYS2. Only the staged portions "
                        "of each runtime package are included. Windows system components are external. "
                        "The package inventory does not determine the licenses of individual files.")
    else:
        if args.version:
            parser.error("--version applies only to the Windows setup")
        version, components = ubuntu_packages(args.installer)
        data = document(args.installer, version, components, "DEPENDS_ON",
                        "Installed closure of required dependencies on the verification system. "
                        "Ubuntu delivers these packages separately. Optional capabilities and other "
                        "Ubuntu versions can use a different runtime.")
    args.output.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
