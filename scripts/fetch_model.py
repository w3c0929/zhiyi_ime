"""Downloads the Laya model used by 知语输入法 into models/laya/, and the word n-gram next to it
into models/ngram/.

  python scripts/fetch_model.py            # download the release assets and verify them
  python scripts/fetch_model.py --pack     # maintainers: zip models/laya/ and models/ngram/

The model (laya.feather.onnx, ~38 MB, with next_rows.json and its tokenizer) and the n-gram
(zh.ngram ~79 MB) are too large for git; each is published as a GitHub release asset of this
repository (model-zhen-feather-1127, the same files 知意输入法 ships from 1.7.3; ngram-zh-1017).
The training code and data are not published.
"""
import argparse
import hashlib
import io
import os
import sys
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEST = os.path.join(ROOT, "models", "laya")
# laya.feather.onnx: word choice, composition and next words in one file (the context mode with
# its KV cache, the key mode, and the next-word step behind is_step), run on the CPU
# (engine/src/laya/reranker.h, next_words.h); next_rows.json: the decoder's rows (zh / en modes);
# tokenizer.json: its 32k Unigram tokenizer. No rl_agent_config.json (only the old Laya prompt
# format read it). The one graph of ML-Flash-1103 (laya.one.fused.int8g.onnx) is still read when it
# is the only graph there.
FILES = ["laya.feather.onnx", "next_rows.json", "tokenizer.json", "unified_vocab.json"]
# The decoder graphs of the 1.5.4-1.5.8 model: removed from models/laya (the packager ships them
# when present).
OLD_FILES = ["laya_decoder.int8.onnx", "laya_decoder_memory.int8.onnx",
             "laya_decoder_step.int8.onnx"]
ASSET = "laya-zhen-feather-1127.zip"
URL = f"https://github.com/w3c0929/zhiyi_ime/releases/download/model-zhen-feather-1127/{ASSET}"
# SHA-256 of each file: 知意 zhen-feather-1127 (upstream 1.7.3). Feather (8 encoder layers, width
# 256) retrained in full on new and old rows with Mini's 32k Unigram vocabulary and one n-gram
# table shared by its word choice, composition and next words; the word choice / composition /
# context branch 8-bit, the next-word step and the token table 4-bit.
FEATHER_SHA256 = {
    "laya.feather.onnx": "f11b51692ecf9133920f79ec6a76cc4ec78c6ee406425ac5d95456c038c40232",
    "next_rows.json": "40eba16abd5ac187db8b744ec8c35ef7ba64760c950444de49f5cfd18e95cfac",
    "tokenizer.json": "c15b29233af2d53707b61d999037bef16433b48a652651521f038220eb4cf814",
    "unified_vocab.json": "815f236a184359a1170cc962d186c4775d803f1390124916db8811de3e949af2",
}

# The word n-gram scored next to the word choice (laya.ngram, engine/src/laya/ngram.h), ng1017:
# Youmo IME's pinyin language model (LGPL-2.1-or-later, on libime's) with science text mixed in
# (CSL abstracts and science pages of SkyPile, C4, FineWeb-2), pruned by relative entropy to 4M
# bigrams and 4M trigrams. We re-publish the same file as the release ngram-zh-1017.
NGRAM_DEST = os.path.join(ROOT, "models", "ngram")
NGRAM_FILE = "zh.ngram"
NGRAM_ASSET = "zhiyi-ngram-zh-1017.zip"
NGRAM_URL = f"https://github.com/w3c0929/zhiyi_ime/releases/download/ngram-zh-1017/{NGRAM_ASSET}"
NGRAM_SHA256 = "0a9e5c151d7dc90665358b3f6ab10436520457a26e9cfe1fa2054d6c046f72cd"


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def pack():
    out = os.path.join(ROOT, "build", ASSET)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for f in FILES:
            z.write(os.path.join(DEST, f), f)
    print(f"{out}")
    for f in FILES:
        print(f"  {f} sha256 {sha256(os.path.join(DEST, f))}")
    out = os.path.join(ROOT, "build", NGRAM_ASSET)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(NGRAM_DEST, NGRAM_FILE), NGRAM_FILE)
    print(f"{out}\n{NGRAM_FILE} sha256 {sha256(os.path.join(NGRAM_DEST, NGRAM_FILE))}")


def matches():
    if not all(os.path.exists(os.path.join(DEST, f)) for f in FILES):
        return False
    return all(sha256(os.path.join(DEST, f)) == want for f, want in FEATHER_SHA256.items())


def fetch_ngram():
    path = os.path.join(NGRAM_DEST, NGRAM_FILE)
    if os.path.exists(path) and sha256(path) == NGRAM_SHA256:
        print(f"n-gram already in {NGRAM_DEST}")
        return 0
    print(f"downloading {NGRAM_URL}")
    with urllib.request.urlopen(NGRAM_URL, timeout=600) as r:
        data = r.read()
    os.makedirs(NGRAM_DEST, exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        with open(path, "wb") as dst:
            dst.write(z.read(NGRAM_FILE))
    if sha256(path) != NGRAM_SHA256:
        print("checksum mismatch for the n-gram", file=sys.stderr)
        return 1
    print(f"n-gram -> {NGRAM_DEST}")
    return 0


def fetch():
    for f in OLD_FILES:
        if os.path.exists(os.path.join(DEST, f)):
            os.remove(os.path.join(DEST, f))
    if fetch_ngram() != 0:
        return 1
    if matches():
        print(f"model already in {DEST}")
        return 0
    print(f"downloading {URL}")
    with urllib.request.urlopen(URL, timeout=600) as r:
        data = r.read()
    os.makedirs(DEST, exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        for f in FILES:
            with open(os.path.join(DEST, f), "wb") as dst:
                dst.write(z.read(f))
    if not matches():
        print("checksum mismatch for the model files", file=sys.stderr)
        return 1
    print(f"model -> {DEST}")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pack", action="store_true")
    a = ap.parse_args()
    if a.pack:
        pack()
        return 0
    return fetch()


if __name__ == "__main__":
    sys.exit(main())
