"""Builds the offline packages Settings' "Import from file" reads (docs/offline-packages.md).

  python scripts/make_offline_packages.py --input <folder of release files> --output dist

<folder> holds a release's files downloaded one by one: the signed manifest
(translator.json / voice.json / glossary.json) with its .sig and every file the
manifest lists, flat. For each manifest found, one stored (uncompressed) zip is
written next to the others:

  zhiyu-offline-translator-v<N>.zip
  zhiyu-offline-voice-v<N>.zip
  zhiyu-offline-glossary.zip

The manifest and its signature are copied in as they are: importing checks them
with the key built into the program, so a package never needs a signature of its
own.
"""
import argparse
import json
import os
import sys
import zipfile

MANIFESTS = {
    "translator.json": "translator",
    "voice.json": "voice",
    "glossary.json": "glossary",
}


def manifest_files(kind, data):
    """Every file name a manifest lists (flat asset names)."""
    names = []
    if kind == "translator":
        for key in ("model", "runtime"):
            entry = data.get(key)
            if isinstance(entry, dict) and entry.get("file"):
                names.append(entry["file"])
    elif kind == "voice":
        for entry in data.get("files", []):
            if isinstance(entry, dict) and entry.get("file"):
                names.append(entry["file"])
        for model in data.get("models", []):
            for entry in model.get("files", []):
                if isinstance(entry, dict) and entry.get("asset"):
                    names.append(entry["asset"])
    elif kind == "glossary":
        for pack in data.get("packs", []):
            if isinstance(pack, dict) and pack.get("file"):
                names.append(pack["file"])
    return names


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True, help="folder holding a release's files")
    parser.add_argument("--output", required=True, help="where the zips are written")
    args = parser.parse_args()

    os.makedirs(args.output, exist_ok=True)
    written = 0
    for manifest_name, kind in MANIFESTS.items():
        path = os.path.join(args.input, manifest_name)
        if not os.path.isfile(path):
            continue
        signature = path + ".sig"
        if not os.path.isfile(signature):
            print(f"{manifest_name}: no .sig beside it, skipped", file=sys.stderr)
            continue
        with open(path, "r", encoding="utf-8") as f:
            data = json.load(f)
        version = data.get("version") or 0
        name = (f"zhiyu-offline-{kind}-v{version}.zip" if kind != "glossary"
                else "zhiyu-offline-glossary.zip")
        target = os.path.join(args.output, name)
        missing = []
        with zipfile.ZipFile(target, "w", zipfile.ZIP_STORED) as z:
            z.write(path, manifest_name)
            z.write(signature, manifest_name + ".sig")
            for file_name in manifest_files(kind, data):
                source = os.path.join(args.input, file_name)
                if not os.path.isfile(source):
                    missing.append(file_name)
                    continue
                z.write(source, file_name)
        if missing:
            os.remove(target)
            print(f"{name}: {len(missing)} listed files are missing (e.g. {missing[0]}), not written",
                  file=sys.stderr)
            continue
        print(f"{target}")
        written += 1
    if written == 0:
        print("no manifest found; nothing written", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
