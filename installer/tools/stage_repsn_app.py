#!/usr/bin/env python3
"""Stage the optional re-psn desktop app for the installer (ENHANCEMENT: the unticked task "repsnapp" in installer/jsp.iss).
Standard library only, Python 3.8+. Runs on the machine that builds the installer, after fetch_toolchain.py; it uses no network.

    stage_repsn_app.py [--manifest FILE] [--cache DIR] [--out DIR] [--payload DIR]

  --cache    fetch_toolchain.py's cache (default build/installer/toolchain-cache): the entry "open-net-app" must be in
             fetched.json with the manifest's SHA-256, i.e. downloaded and checked by fetch_toolchain.py
  --out      default build/installer/open-net-app; ISCC gets it as /DRepsnApp=<full path>
  --payload  default build/installer/payload; --out may not be inside it, so the payload, the portable zip and the
             setup's recursive payload copy never carry the app

The release zip unpacks (no strip_top) to exactly one folder, open-net-app-v<version>-windows-amd64, holding exactly the nine
files of ARCHIVE_FILES. Anything else is refused: a missing, extra or renamed file, a sub-folder, a link, another folder name.
Only the seven files of FILES are copied unchanged to <out>/<folder>/ (via <out>.partial, so a refused run leaves no half copy);
THIRD-PARTY-GO.txt, the release's own licence texts of the Go modules in its two Go programs, is one of them.
open-net-window.exe (the Rust window program) and THIRD-PARTY-WINDOW.txt (the licence texts of its crates) are verified in the
archive but deliberately NOT staged: this port has not hand-checked Play inside the app's window, so the app opens the
player's browser (the launcher starts it with "ui --browser").
Exit 0 = staged, 1 = a check failed, 2 = usage.
"""
import argparse
import fnmatch
import hashlib
import os
import shutil
import stat
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import fetch_toolchain as ft  # noqa: E402

NAME = "open-net-app"
WINDOW = "open-net-window.exe"  # in the archive, deliberately not staged
WINDOW_LICENCES = "THIRD-PARTY-WINDOW.txt"  # in the archive, deliberately not staged (the window program is not)
FILES = ("open-net-app.exe", "open-net-host.exe", "NOTICE.md", "LICENSE", "LICENSE-MIT", "README.md", "THIRD-PARTY-GO.txt")  # staged
ARCHIVE_FILES = FILES + (WINDOW, WINDOW_LICENCES)  # exactly what the pinned zip must hold
OUT = os.path.join(REPO, "build", "installer", "open-net-app")
PAYLOAD = os.path.join(REPO, "build", "installer", "payload")


def folder_name(version):
    """The one top folder of the release zip, as the launcher's RepsnApp.Folder names it."""
    return "open-net-app-v%s-windows-amd64" % version


def entry(manifest):
    for raw in manifest.get("components", []):
        if raw.get("name") == NAME:
            return ft.expand(raw)
    return None


def inside(path, parent):
    """True when path is parent or below it (both made absolute and real)."""
    p, q = os.path.realpath(path), os.path.realpath(parent)
    return p == q or p.startswith(q.rstrip(os.sep) + os.sep)


def check_tree(tree, folder):
    """-> list of problems with the unpacked tree (empty = exactly <folder>/ with the nine ARCHIVE_FILES, plain files only)."""
    if not os.path.isdir(tree) or os.path.islink(tree):
        return ["%s: not unpacked (run fetch_toolchain.py --only %s)" % (tree, NAME)]
    bad = []
    top = sorted(os.listdir(tree))
    if top != [folder]:
        bad.append("expected exactly the folder %s in %s, found %s" % (folder, tree, top))
        return bad
    d = os.path.join(tree, folder)
    if os.path.islink(d) or not os.path.isdir(d):
        return ["%s is not a plain folder" % d]
    have = sorted(os.listdir(d))
    missing = sorted(set(ARCHIVE_FILES) - set(have))
    extra = sorted(set(have) - set(ARCHIVE_FILES))
    if missing:
        bad.append("missing in %s: %s" % (folder, ", ".join(missing)))
    if extra:
        bad.append("not expected in %s: %s" % (folder, ", ".join(extra)))
    for n in sorted(set(ARCHIVE_FILES) & set(have)):
        st = os.lstat(os.path.join(d, n))
        if not stat.S_ISREG(st.st_mode):
            bad.append("%s/%s is not a plain file" % (folder, n))
    return bad


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


MARKER = ".jsp-stage-output"


def is_stage_output(path):
    """True when path is a folder this stager made (the marker file), is empty, or holds exactly the one open-net-app-v*-windows-amd64
    folder; anything else (a link, a file, other content) is not ours and is never deleted."""
    if os.path.islink(path) or not os.path.isdir(path):
        return False
    names = os.listdir(path)
    if not names or MARKER in names:
        return True
    return len(names) == 1 and fnmatch.fnmatch(names[0], "open-net-app-v*-windows-amd64") and os.path.isdir(os.path.join(path, names[0])) \
        and not os.path.islink(os.path.join(path, names[0]))


def stage(manifest_path, cache, out, payload, stream=sys.stdout):
    """-> exit code (0 staged, 1 refused). A refused run removes an older --out and a stale .partial, so an old folder is not taken
    for this run's result, but only one this stager made (is_stage_output); any other existing path is refused and left untouched,
    as is anything overlapping the payload or the cache."""
    out = os.path.abspath(out)   # a trailing slash on a symlinked --out would hide the link from os.path.islink
    part = out + ".partial"
    for d in (out, part):
        if os.path.lexists(d) and not is_stage_output(d):
            print("FAIL %s exists and is not the output of this stager: refused, left untouched" % d, file=stream)
            return 1
    if any(inside(x, y) or inside(y, x) for x in (out, part) for y in (payload, cache)):
        print("FAIL --out %s (or its .partial) overlaps the payload %s or the cache %s" % (out, payload, cache), file=stream)
        return 1
    rc = _stage(manifest_path, cache, out, payload, stream)
    if rc != 0:
        for d in (out, part):
            if os.path.lexists(d) and is_stage_output(d):
                shutil.rmtree(d)
    return rc


def _stage(manifest_path, cache, out, payload, stream):
    def fail(msg):
        print("FAIL " + msg, file=stream)
        return 1
    try:
        m = ft.load(manifest_path)
    except (OSError, ValueError) as ex:
        return fail("manifest %s: %s" % (manifest_path, ex))
    problems = ft.validate(m, ("https",), strict=True)
    if problems:
        return fail("manifest: " + "; ".join(problems))
    e = entry(m)
    if e is None:
        return fail("no %s entry in %s" % (NAME, manifest_path))
    if not e.get("stage_only") or e.get("archive") != "zip" or e.get("strip_top"):
        return fail("%s: expected a stage_only zip entry without strip_top" % NAME)
    if inside(out, payload) or inside(payload, out):
        return fail("--out %s overlaps the payload %s: the app must stay outside the payload" % (out, payload))
    if inside(out, cache) or inside(cache, out):
        return fail("--out %s overlaps the cache %s" % (out, cache))
    got = ft.read_fetched(cache).get(NAME, {})
    if got.get("sha256") != e["sha256"] or got.get("version") != e["version"]:
        return fail("%s: not in the cache with the manifest's hash and version (run fetch_toolchain.py --only %s)" % (NAME, NAME))
    folder = folder_name(e["version"])
    tree = os.path.join(cache, "trees", NAME)
    bad = check_tree(tree, folder)
    if bad:
        for b in bad:
            print("FAIL " + b, file=stream)
        return 1
    part = out.rstrip("/\\") + ".partial"
    if os.path.lexists(part):
        shutil.rmtree(part)
    os.makedirs(os.path.join(part, folder))
    open(os.path.join(part, MARKER), "w").close()
    for n in FILES:
        src, dst = os.path.join(tree, folder, n), os.path.join(part, folder, n)
        shutil.copyfile(src, dst)
        if sha256(src) != sha256(dst):
            shutil.rmtree(part)
            return fail("%s: copy differs from the cache" % n)
        print("ok   %s/%s (%d bytes)" % (folder, n, os.path.getsize(dst)), file=stream)
    if os.path.lexists(out):
        shutil.rmtree(out)
    os.replace(part, out)
    print("staged %s %s (%d files) in %s: pass /DRepsnApp=%s to ISCC" % (NAME, e["version"], len(FILES), out, os.path.abspath(out)), file=stream)
    return 0


def main(argv=None, stream=sys.stdout):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--manifest", default=ft.MANIFEST)
    ap.add_argument("--cache", default=ft.CACHE)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--payload", default=PAYLOAD)
    try:
        a = ap.parse_args(argv)
    except SystemExit as ex:
        return 2 if ex.code else 0
    return stage(a.manifest, os.path.abspath(a.cache), os.path.abspath(a.out), os.path.abspath(a.payload), stream)


if __name__ == "__main__":
    sys.exit(main())
