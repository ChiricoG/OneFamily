#!/usr/bin/env python3
"""Checks the translations of the Companion App (app/assets/lang/*.po) against the texts in the sources.

    python3 tests/lang_check.py              errors in the translations; missing and old texts are only counted
    python3 tests/lang_check.py --release    before a beta or a stable release: every text must have its translation, and no old ones
    python3 tests/lang_check.py --list       the English texts, as an empty .po file

New texts stay in English while the work goes on, and are translated in every language when a release is prepared.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANG = os.path.join(ROOT, "app/assets/lang")
SOURCES = ["app/src/" + f for f in ("ui.cpp", "ui.h", "main.cpp", "config_manager.cpp", "controllers_page.cpp", "connect_page.cpp",
                                    "kbm_page.cpp", "diagnostics_page.cpp", "hid_profile.cpp", "installer.cpp", "pkg_updater.cpp",
                                    "i18n.cpp")] + ["include/onefamily_kbm.h"]

# Literals of the sources that are not for the screen, or are the same in every language: names, files, the report
NAMES = set("""OneFamily|Companion|OneFamily Companion|DualSense|DualSense Edge|DualShock 4|Bluetooth|Nintendo|Xbox One|Xbox Series|Stadia|0123456789abcdefABCDEF| name='| User='|: event 0x|
Start|Select|Create|Options|Share|View|Menu|Guide|Minus|Plus|Home|Capture|Esc|Enter|Tab|English|Italiano|Español|Português (Brasil)|Français|Deutsch|
OK|NOTE|PROBLEM|none|hidden|User |Checks|Crash guards|OneFamily report|exit|There is no log.|address |GoldHEN |Accept|Location:|location:|-pre|
OneFamily Companion is up to date (|New update available: |Downloading | PKG...|
Package downloaded to /data/pkg/onefamily_companion.pkg!|[... | KB left out ...]|===|{}|invert |button%u|Older|0x31, 78 bytes|0x01, 10 bytes|
no input for|USB pairing: the console stopped|USB pairing|Pairing fix: the console stopped|Pairing fix|no reports in Extended mode|does not take 78-byte reports|code for 78-byte reports was not|
stopped right after the first try|EP_IN error|
interrupt transfer returned|15s cooldown|0 buttons and 0 axes|report descriptor|recognized but|detached during|no virtual pad slot|libSceUsbd|
initialize USB|Bluetooth search: OneFamily or|Bluetooth search|DualSense Edge:|allowlist patch failed|DualSense search|is off after a crash|
More Bluetooth: OneFamily or|no full reports|More Bluetooth|DualSense audio""".replace("\n", "").split("|"))
IGNORED = re.compile(r"""^(
    [^A-Za-z]* | [\w.]*\s?=.* | [#\[;].* | \S*[/_]\S* | .*\n.* | [a-z0-9]+ | \S*\.(ini|log|bin|prx|po|txt|download)\S* | .*xE2x80.* | .*\\?".*\\?":.* | ".*" |
    ((L|R|LB|RB|LT|RT|LS|RS|ZL|ZR|SL|SR|A|B|X|Y|PS|USB|F|P|L\d|R\d)(\s?[/+]\s?|\b))+ | (%[^a-zA-Z]*[a-zA-Z]|%%|[\s/.\d])+ | \w*%[\da-zA-Z]+.? | %\d.* | Pad\s\S+ |
    [a-z_]+\.[a-z]+ | %d\.%d\.%d | .*%23.* | /data\S*\.bin\s=\s1 | msg.* | sce\w+ | \s.{1,3} | (?!On$|Up$).{1,2}
)$""", re.X | re.S)


def quoted(text):
    return re.sub(r"\\(.)", lambda m: "\n" if m.group(1) == "n" else m.group(1), text)


def source_texts():
    """Every string literal, adjacent ones joined, in the order of the files."""
    texts, everything = {}, set()
    token = re.compile(r'//[^\n]*|/\*.*?\*/|\'(?:\\.|[^\'\\])\'|"((?:\\.|[^"\\\n])*)"|[^\s"]', re.S)
    for name in SOURCES:
        with open(os.path.join(ROOT, name), encoding="utf-8") as f:
            source = f.read()
        source = re.sub(r"^\s*#\s*(include|define|if|elif).*$", "", source, flags=re.M)
        parts = None
        for m in token.finditer(source + "\n;"):
            t = m.group(0)
            if t.startswith(("//", "/*")):
                continue
            if m.group(1) is not None:
                parts = (parts or "") + m.group(1)
                continue
            if parts is not None:
                everything.add(quoted(parts))
                text = quoted(parts)
                if text not in NAMES and not IGNORED.match(text):
                    texts.setdefault(text, name)
                parts = None
    return texts, everything


def read_po(path):
    entries, state, item = {}, None, None
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            line = line.rstrip("\n")
            m = re.match(r'(msgid |msgstr |)"((?:\\.|[^"\\])*)"$', line)
            if not line or line[0] == "#":
                continue
            if not m:
                sys.exit("%s:%d: not understood: %s" % (path, number, line))
            if m.group(1) == "msgid ":
                item = ["", ""]
                state = 0
            elif m.group(1) == "msgstr ":
                state = 1
                if item[0] in entries:
                    sys.exit("%s:%d: this text is there twice" % (path, number))
            item[state] += quoted(m.group(2))
            if state == 1:
                entries[item[0]] = item[1]
    entries.pop("", None)
    return entries


def values(text):
    """The values of a format string by position: {1: 'd', 2: 's'}."""
    out, n = {}, 0
    for m in re.finditer(r"%(?:(\d+)\$)?([-+ 0]*[\d.]*[a-zA-Z%])", text):
        if m.group(2) == "%":
            continue
        n += 1
        out[int(m.group(1) or n)] = m.group(2)
    return out


def characters(name):
    sys.path.insert(0, os.environ.get("FONTTOOLS", ""))
    try:
        from fontTools.ttLib import TTFont
    except ImportError:
        return None
    return set(TTFont(os.path.join(ROOT, "app/assets/fonts", name)).getBestCmap())


def main():
    release = "--release" in sys.argv
    texts, everything = source_texts()
    if "--list" in sys.argv:
        for text in texts:
            print('msgid "%s"\nmsgstr ""\n' % text.replace("\\", "\\\\").replace('"', '\\"'))
        return 0
    errors = 0
    fonts = [characters(f) for f in ("font.ttf", "font_semibold.ttf", "font_cjk.ttf", "font_cjk_semibold.ttf")]
    if None in fonts:
        print("fontTools is not installed: the characters are not checked")
    files = sorted(glob.glob(os.path.join(LANG, "*.po")))
    for path in files:
        name, po, old = os.path.basename(path), read_po(path), 0
        for text, translation in po.items():
            problem = None
            if text not in everything:
                if release:
                    problem = "not in the sources any more"
                else:
                    old += 1
            elif translation and values(text) != values(translation):
                problem = "other values than in English"
            elif "%" in translation and re.search(r"%\d+\$", translation) and len(re.findall(r"%\d+\$", translation)) != len(values(translation)):
                problem = "%1$s and %s together"
            elif None not in fonts:
                lost = {c for c in translation if c != "\n" and any(ord(c) not in a | b for a, b in (fonts[0::2], fonts[1::2]))}
                if lost:
                    problem = "not in the fonts: " + "".join(sorted(lost))
            if problem:
                print("%s: %s: \"%s\"" % (name, problem, text))
                errors += 1
        if old:
            print("%s: %d texts are not in the sources any more" % (name, old))
        missing = [t for t in texts if not po.get(t)]
        if missing:
            print("%s: %d texts without a translation%s" % (name, len(missing), "" if release else ", they stay in English"))
            for text in missing if release or "-v" in sys.argv else []:
                print('    "%s"' % text)
            errors += len(missing) if release else 0
    print("%d languages, %d texts, %d errors" % (len(files), len(texts), errors))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
