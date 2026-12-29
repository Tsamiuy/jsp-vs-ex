#!/usr/bin/env python3
"""Apply the patch series to a scratch copy of the pinned ps3recomp, the way the installer build does, and fail on any hunk that does not apply.

    python3 tools/ci/check_patch_series.py [--scratch DIR]        (needs Git, and the submodule third_party/ps3recomp checked out)

  installer/port/patches on ps3recomp v0.19.0: installer/tools/export_toolkit.py (the tool assemble_payload.py and so firstrun use):
  `git archive` of the pin, then `git apply -p1` of every patch in name order. The legacy series (installer/patches on the v0.15 tree)
  is no longer checked; its last checked state is the git tag legacy-v15 (issue #152).
  Then godot/extension on a copy of that result and installer/port/jsp, with the same steps build_extension.py takes on a built port.
Nothing is written outside the scratch folder. Standard library only.
"""
import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "installer/tools"))


def godot_misfit(toolkit, src):
    """'' when the Godot patch goes into this toolkit and installer/port/jsp, else what git says. src: a new folder."""
    sys.path.insert(0, str(ROOT / "godot/extension"))
    import build_extension
    shutil.copytree(toolkit, src / "ps3recomp")
    shutil.copytree(ROOT / "installer/port/jsp", src / "port")
    subprocess.check_call(["git", "init", "-q"], cwd=src)    # else git would skip the files as another repository's
    try:
        build_extension.make_dll_target(str(src / "port/CMakeLists.txt"))
    except SystemExit as e:
        return str(e)
    said = ""
    for call in build_extension.patch_calls(None, []):
        r = subprocess.run(call, cwd=src, capture_output=True, text=True, errors="replace")
        if r.returncode:
            said += "\n".join(l for l in (r.stderr + r.stdout).splitlines() if l.startswith("error") or "Reject" in l) or f"git ended with {r.returncode}"
    if not said and not (src / "port/feat_load_hold.cpp").is_file():
        said = "git put nothing in"
    return said


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scratch")
    a = ap.parse_args()
    scratch = pathlib.Path(a.scratch or tempfile.mkdtemp(prefix="jsp_series_"))
    ok = True

    # installer/port/patches on the v0.19.0 pin
    import export_toolkit
    n_cur = len(list((ROOT / "installer/port/patches").glob("*.patch")))
    try:
        names = export_toolkit.export(ROOT / "third_party/ps3recomp", scratch / "current" / "ps3recomp", fetch=True)
        print(f"current: ps3recomp {export_toolkit.TAG} ({export_toolkit.PIN[:12]}), {len(names)} of {n_cur} patches applied")
        if len(names) != n_cur:
            ok = False
        said = godot_misfit(scratch / "current" / "ps3recomp", scratch / "godot")
        if said:
            print(f"::error::godot/extension does not fit the port on this branch:\n{said}")
            ok = False
        else:
            print("godot: godot-extension.patch fits")
    except RuntimeError as e:
        print(f"::error::current series (installer/port/patches): {e}")
        ok = False

    if not a.scratch:
        shutil.rmtree(scratch, ignore_errors=True)
    print("RESULT: " + ("ok" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
