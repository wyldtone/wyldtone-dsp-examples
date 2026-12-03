#!/usr/bin/env python3
"""Check the exact eight Cloud Beta release candidates and optional built ZIP.

This has no dependencies outside Python stdlib; CI can run it without Docker.
Use --archive artifacts/Wyldtone-Extra-Effects.zip after the Windows build.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
RELEASE = ROOT / "catalog" / "cloud-effects.json"
LEGACY_DIRS = {"PolyOctaver", "PolyOctaverLive", "PolyOctaverStudio", "0xFXAmpCollection"}


def require(condition, explanation):
    if not condition:
        raise SystemExit(explanation)


def validate_inventory():
    data = json.loads(RELEASE.read_text(encoding="utf-8"))
    entries = data.get("plugins")
    require(data.get("format_version") == 1 and isinstance(entries, list) and len(entries) == 8,
            "Expected exactly eight curated Cloud candidates")
    ids = set()
    directories = set()
    root_license = (ROOT / "LICENSE").read_text(encoding="utf-8")
    for entry in entries:
        name, plugin_id, directory = (entry[key] for key in ("name", "id", "directory"))
        require(directory not in LEGACY_DIRS, f"{directory}: legacy/third-party effect excluded")
        require(plugin_id not in ids and directory not in directories, f"{directory}: duplicate")
        ids.add(plugin_id)
        directories.add(directory)
        config = json.loads(
            (ROOT / "plugins" / directory / "plugin.config.json").read_text(encoding="utf-8")
        )
        require(config.get("id") == plugin_id and config.get("name") == name,
                f"{directory}: source name/ID differs from release inventory")
        require(isinstance(config.get("version"), str) and config["version"],
                f"{directory}: missing version")
        desc = config.get("description")
        require(isinstance(desc, str) and len(desc.strip()) >= 40 and len(desc) < 2000,
                f"{directory}: missing/invalid English catalog description")
        license_info = config.get("license") or {}
        notices = license_info.get("notices") or []
        require(license_info.get("expression") == "Apache-2.0" and len(notices) == 1,
                f"{directory}: missing Apache-2.0 WAP notice")
        notice = notices[0]
        require(notice == {
            "component": "Wyldtone DSP Examples",
            "spdx": "Apache-2.0",
            "path": "licenses/Apache-2.0.txt",
        }, f"{directory}: unexpected license metadata")
        notice_data = (
            ROOT / "plugins" / directory / notice["path"]
        ).read_text(encoding="utf-8")
        require(
            notice_data.endswith(root_license)
            and "Copyright 2026 Wyldtone contributors" in notice_data,
            f"{directory}: full bundled Apache-2.0 license/attribution missing",
        )
        print(f"PASS {directory}: {name} v{config['version']} with English description and license")
    return entries


def check_archive(archive_path, entries):
    expected = {"index.json"} | {entry["id"] + ".wap" for entry in entries}
    require(archive_path.is_file(), f"Cloud archive not found: {archive_path}")
    require(archive_path.stat().st_size <= 128 * 1024 * 1024, "Cloud archive >128 MiB")
    with ZipFile(archive_path) as bundle:
        names = bundle.namelist()
        require(set(names) == expected and len(names) == len(expected),
                "Cloud ZIP must contain a flat index.json and exactly eight allowlisted WAPs")
        index = json.loads(bundle.read("index.json"))
        records = index.get("plugins")
        require(index.get("format_version") == 1 and isinstance(records, list)
                and len(records) == 8, "Unexpected Cloud index")
        indexed = {record["id"]: record for record in records}
        require(len(indexed) == 8 and set(indexed) == {e["id"] for e in entries},
                "Cloud index is incomplete/has duplicate plugin IDs")
        for entry in entries:
            record = indexed[entry["id"]]
            filename = entry["id"] + ".wap"
            require(record["file"] == filename and record["name"] == entry["name"],
                    f"{entry['id']}: index metadata mismatch")
            require(bundle.getinfo(filename).file_size <= 16 * 1024 * 1024,
                    f"{entry['id']}: WAP exceeds 16 MiB")
            payload = bundle.read(filename)
            digest = hashlib.sha256(payload).hexdigest()
            require(record["sha256"] == digest, f"{entry['id']}: SHA-256 mismatch")
            with ZipFile(io.BytesIO(payload)) as wap:
                manifest = json.loads(wap.read("manifest.json"))
                wasm = wap.read("plugin.wasm", pwd=None)
                require(wasm[:8] == bytes((0, 97, 115, 109, 1, 0, 0, 0)),
                        f"{entry['id']}: invalid WASM signature")
                plugin = manifest.get("plugin") or {}
                require(
                    manifest.get("format_version") == 1
                    and plugin.get("id") == entry["id"]
                    and plugin.get("name") == entry["name"]
                    and plugin.get("version") == record["version"]
                    and plugin.get("description")
                    and plugin.get("license", {}).get("expression") == "Apache-2.0",
                    f"{entry['id']}: WAP metadata mismatch",
                )
                for notice in plugin["license"]["notices"]:
                    require(wap.read(notice["path"]).decode("utf-8"),
                            f"{entry['id']}: missing license notice")
            print(f"PASS WAP {entry['name']}: {record['version']} {digest}")
    print("Cloud archive validated: exactly eight WAPs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Optional Windows Cloud ZIP to verify")
    options = parser.parse_args()
    inventory = validate_inventory()
    if options.archive:
        check_archive(options.archive, inventory)
    print("Cloud release inventory OK")
