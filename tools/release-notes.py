#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Release notes in the rusEFI style: the commits since the previous release (short hash link, first line, author),
# the full diff link, then the files in manifest.json. Used by .github/workflows/release.yml.
#   python3 tools/release-notes.py <repo owner/name> <this tag> <previous tag or ""> <manifest.json>
import json, subprocess, sys

repo, tag, prev, manifest = sys.argv[1:5]
url = f"https://github.com/{repo}"
rng = [f"{prev}..HEAD"] if prev else ["-30", "HEAD"]
log = subprocess.run(["git", "log", "--no-merges", "--format=%H%x1f%h%x1f%s%x1f%an", *rng],
                     capture_output=True, text=True, check=True).stdout
out = []
if prev:
    out.append(f"## Changes since [{prev}]({url}/releases/tag/{prev})")
else:
    out.append("## Changes (first release: the latest 30)")
out.append("")
lines = [l.split("\x1f") for l in log.splitlines() if l.strip()]
if not lines:
    out.append("- no code changes (built again)")
for full, short, subject, author in lines:
    subject = subject.replace("<", "&lt;").replace(">", "&gt;")
    out.append(f"- [{short}]({url}/commit/{full}) {subject} ({author})")
out.append("")
if prev:
    out.append(f"Full diff: [{prev}...{tag}]({url}/compare/{prev}...{tag})")
    out.append("")
out.append("## Files")
out.append("")
out.append("| File | Board | Firmware | Build |")
out.append("|---|---|---|---|")
for f in json.load(open(manifest))["files"]:
    out.append(f"| {f['file']} | {f['board']} | {f['firmware']} | {f['build']} |")
out.append("")
out.append("`*.bin`: update over WiFi (the hub's Firmware page, or Install when a board offers it). "
           "`*-full.bin`: first install over USB, flashed at address 0x0 (README, Releases). "
           "No WiFi network or update password is set in these builds.")
print("\n".join(out))
