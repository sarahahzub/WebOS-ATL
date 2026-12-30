#!/usr/bin/env python3
"""Exercise the actual Java methods from an applied ATL source tree, with a stub sink."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

source = (Path(sys.argv[1]) / "src/api-impl/android/media/AudioTrack.java").read_text(encoding="utf-8")
parts = []
for name in ['readHeadPosition', 'getPlaybackHeadPosition', 'getTimestamp']:
    match = re.search(r"(?ms)^\t(?:public|private) [^\n]*? " + name + r"\([^\n]*\) \{.*?^\t\}", source)
    if not match:
        if name == "readHeadPosition":
            continue
        raise SystemExit("Missing method " + name)
    parts.append(match.group())
fixture = Path(__file__).with_name("Probe.java.in").read_text(encoding="utf-8")
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "Probe.java"
    path.write_text(fixture.replace("// METHODS", "\n".join(parts)), encoding="utf-8")
    subprocess.run(["javac", "-d", tmp, str(path)], check=True)
    subprocess.run(["java", "-cp", tmp, "Probe"], check=True)
