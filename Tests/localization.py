"""Check the strings packaged in the app against the Swift and C++ sources."""
import json
import re
import subprocess
from pathlib import Path

resources = Path("DNx Live.app/Contents/Resources")


def read_table(path):
    return json.loads(subprocess.check_output(["plutil", "-convert", "json", "-o", "-", str(path)]))


for lang in ("en", "ja"):
    privacy = read_table(resources / f"{lang}.lproj/InfoPlist.strings")
    assert privacy["NSCameraUsageDescription"] and privacy["NSMicrophoneUsageDescription"]
ja = read_table(resources / "ja.lproj/Localizable.strings")
swift = Path("Sources/App.swift").read_text(encoding="utf-8")
states = Path("Sources/Localization.swift").read_text(encoding="utf-8")
labels = {json.loads(q) for q in re.findall(r'\bLF?\(("(?:\\.|[^"\\])*")', swift)}
labels.update(re.findall(r'case \w+ = "(.+?)"', states))
for name in ("Capture.hpp", "Engine.cpp", "Media.hpp", "SendBuffer.hpp"):
    text = Path("Sources", name).read_text(encoding="utf-8")
    # User-facing C++ errors are sentences. Connector labels cross the same bridge.
    labels.update(re.findall(r'"([A-Z][^"\n]+\.)"', text))
labels.update(["Embedded", "Analog", "Microphone", "Other", "External"])
assert labels == set(ja), f"Missing: {labels - set(ja)}, stale: {set(ja) - labels}"
for key, value in ja.items():
    assert value
    tokens = r"%(?:%|@|lld|d|\.\d+f)"
    assert re.findall(tokens, key) == re.findall(tokens, value), (key, value)
print(f"PASS: {len(ja)} Japanese translations, matching format arguments and privacy prompts")
