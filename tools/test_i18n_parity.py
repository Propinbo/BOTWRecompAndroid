#!/usr/bin/env python3
"""Verify 12-locale i18n parity for S15/S16 UI strings and reject #NNN issue refs in new keys."""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UI_DIR = os.path.join(ROOT, "runtime", "ui")

EXPECTED_LOCALES = [
    "de", "es", "fr", "id", "it", "ja", "ko", "nl", "pt", "ru", "zh_hans", "zh_hant"
]

REQUIRED_KEYS = [
    # Stage S15 wide-gamut & HDR keys
    "Color gamut",
    "Original (Rec.709)",
    "Natural Wide (Display P3)",
    "Vivid (Switch OLED)",
    "Auto HDR paper white",
    "Silhouette edge AA",
    # Stage S16 Start-Screen AOT Precompiler keys
    "Precompile Shaders",
    "Ready · %u pipelines · %.1f MB",
    "Update needed · Driver changed",
    "Update needed · Display changed",
    "Precompile recommended before play",
    "Driver updated — rebuilding pipeline cache",
    "Display profile changed — updating pipelines",
    "Scanning shader archives...",
    "Compiling core shaders...",
    "Compiling effect shaders...",
    "Compiling graphics pipelines...",
    "Shaders:",
    "Compiled:",
    "Failed:",
    "Cache:",
    "ETA:",
    "Run in Background",
]

PAIR_RE = re.compile(r'\{\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\}', re.S)
ISSUE_RE = re.compile(r"#\d{2,}")


def main() -> int:
    files = sorted(glob.glob(os.path.join(UI_DIR, "i18n_*.inc")))
    found = [os.path.basename(f)[5:-4] for f in files]
    if found != EXPECTED_LOCALES:
        print(f"FAIL: expected 12 locales {EXPECTED_LOCALES}, got {found}")
        return 1

    errors = []
    for loc in EXPECTED_LOCALES:
        path = os.path.join(UI_DIR, f"i18n_{loc}.inc")
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        pairs = PAIR_RE.findall(text)
        kv = {}
        seen_req = set()
        for k, v in pairs:
            if k in REQUIRED_KEYS:
                if k in seen_req:
                    errors.append(f"{loc}: duplicate required key {k!r}")
                seen_req.add(k)
            kv[k] = v
        for req in REQUIRED_KEYS:
            if req not in kv:
                errors.append(f"{loc}: missing required key {req!r}")
                continue
            val = kv[req]
            if not val.strip():
                errors.append(f"{loc}: empty translation for {req!r}")
            if ISSUE_RE.search(val):
                errors.append(f"{loc}: issue ref in translation for {req!r}: {val!r}")
            # Verify printf format specifiers match English key
            en_fmt = re.findall(r"%[0-9.]*[dfsux]", req)
            tr_fmt = re.findall(r"%[0-9.]*[dfsux]", val)
            if en_fmt != tr_fmt:
                errors.append(f"{loc}: printf specifier mismatch for {req!r}: {en_fmt} vs {tr_fmt}")

    if errors:
        for e in errors:
            print("FAIL:", e)
        return 1

    print(f"test_i18n_parity: ALL PASSED ({len(EXPECTED_LOCALES)} locales, {len(REQUIRED_KEYS)} checked keys)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
