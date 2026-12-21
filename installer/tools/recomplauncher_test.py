#!/usr/bin/env python3
"""Host test: installer/recomplauncher.json (RecompLauncher's file, format 1), the data-folder rule of firstrun.py, jsp-launcher.exe
and the settings window, firstrun.py --prepare, and the file at the portable zip's top. Plain Python, no game data, no Windows.

    python3 -I installer/tools/recomplauncher_test.py [SCRATCH_DIR]

1. Schema. RecompLauncher's schema (https://recomplauncher.com/schema/recomplauncher.json, JSON Schema draft 7) is a third party's
   file and is not kept in this repository. When a copy is at hand (the path in RL_SCHEMA, or build/recomplauncher.schema.json,
   both ignored by git) the file is validated against it with the small draft-7 validator below, and the validator is tried on
   documents the schema must refuse. Without a copy this part says so and is skipped (the hub's "Check Your File" stays the authority).
2. The file against this port: the player's two picks (the disc folder, checked by PARAM.SFO and the title ids firstrun.py accepts;
   the decrypted EBOOT.elf as a role "other" file, labelled in the project's one wording), prepare runs jsp-launcher.exe --prepare with arguments
   firstrun.py takes, the wrong-input ids firstrun.py prints are the inputs' ids, done names what a finished run leaves, start runs
   jsp-launcher.exe, every path is under {install} or {data}, saves and the settings file are where the data-folder rule puts them,
   every setting is a display or graphics key of the in-game settings table with its values and the default the port uses when the key is absent, no online
   key, exit codes the launcher returns.
3. The data-folder rule (RECOMPLAUNCHER=1 and an absolute RECOMPLAUNCHER_DATA): unset, other values, empty and relative paths change
   nothing (paths.txt and the place step's inputs as before); with it, hdd0 and play_settings.txt are in the data folder and paths.txt
   has JSP_DATA_DIR=@APP@/recompdata. The launcher (launcher.c) and the settings window (JStarsLauncher.cs) are read as source: rule
   order, the value only from paths.txt, the shared folder, the wait for the game under RecompLauncher; no update check anywhere.
4. firstrun.py --prepare on a synthetic disc folder and ELF stand-ins (up to the checks): progress lines, wrong-input lines for a wrong
   disc folder and a wrong EBOOT.elf, the opt-in for an unknown EBOOT, the data folder made and its prepared.txt removed, the
   heartbeat while a command runs, --prepare refused with --interactive.
5. The zip: assemble_portable.py on a stand-in payload puts recomplauncher.json (byte for byte) at the top, no separate setup program, next
   to jsp-launcher.exe, and refuses a payload with a recompdata folder.
Each rule has a negative control (a changed copy that must fail). Exit 0 = PASS."""
import contextlib
import copy
import io
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import firstrun  # noqa: E402
import make_fixture  # noqa: E402
import rpcs3_wizard  # noqa: E402

MANIFEST = ROOT / "installer" / "recomplauncher.json"
bad = 0


def check(ok, msg, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + msg + ("" if ok else "  " + str(detail)[:400]))


# ------------------------------------------------------------------------------------------------ 1. a draft-7 validator
def _type_ok(v, t):
    if isinstance(t, list):
        return any(_type_ok(v, x) for x in t)
    if t == "integer":
        return isinstance(v, int) and not isinstance(v, bool)
    if t == "number":
        return isinstance(v, (int, float)) and not isinstance(v, bool)
    return {"object": isinstance(v, dict), "array": isinstance(v, list), "string": isinstance(v, str),
            "boolean": isinstance(v, bool), "null": v is None}[t]


def schema_errors(v, sch, root, at="$"):
    """The keywords the schema uses: $ref type enum const required properties additionalProperties propertyNames items
    min/maxItems uniqueItems minLength pattern minimum maximum exclusiveMinimum allOf anyOf oneOf not if/then/else.
    Annotations (description, default, examples, ...) are ignored. -> ["path: reason", ...]"""
    if sch is True or sch == {}:
        return []
    if sch is False:
        return [f"{at}: not allowed"]
    if "$ref" in sch:
        node = root
        for part in sch["$ref"].lstrip("#/").split("/"):
            node = node[part]
        return schema_errors(v, node, root, at)
    e = []
    if "type" in sch and not _type_ok(v, sch["type"]):
        return [f"{at}: not {sch['type']}"]
    if "enum" in sch and v not in sch["enum"]:
        e.append(f"{at}: {v!r} not in {sch['enum']}")
    if "const" in sch and v != sch["const"]:
        e.append(f"{at}: not {sch['const']!r}")
    if isinstance(v, str):
        if len(v) < sch.get("minLength", 0):
            e.append(f"{at}: shorter than {sch['minLength']}")
        if "pattern" in sch and not re.search(sch["pattern"], v):
            e.append(f"{at}: {v!r} does not match {sch['pattern']}")
    if isinstance(v, (int, float)) and not isinstance(v, bool):
        for k, f in (("minimum", lambda a, b: a >= b), ("maximum", lambda a, b: a <= b), ("exclusiveMinimum", lambda a, b: a > b)):
            if k in sch and not f(v, sch[k]):
                e.append(f"{at}: {v} breaks {k} {sch[k]}")
    if isinstance(v, list):
        if len(v) < sch.get("minItems", 0):
            e.append(f"{at}: fewer than {sch['minItems']} items")
        if "maxItems" in sch and len(v) > sch["maxItems"]:
            e.append(f"{at}: more than {sch['maxItems']} items")
        if sch.get("uniqueItems") and len({json.dumps(x, sort_keys=True) for x in v}) != len(v):
            e.append(f"{at}: items not unique")
        if isinstance(sch.get("items"), dict):
            for i, x in enumerate(v):
                e += schema_errors(x, sch["items"], root, f"{at}[{i}]")
    if isinstance(v, dict):
        e += [f"{at}: missing {k}" for k in sch.get("required", []) if k not in v]
        props = sch.get("properties", {})
        for k, x in v.items():
            if "propertyNames" in sch:
                e += schema_errors(k, sch["propertyNames"], root, f"{at}.{k}(name)")
            if k in props:
                e += schema_errors(x, props[k], root, f"{at}.{k}")
            elif sch.get("additionalProperties") is False:
                e.append(f"{at}: unknown key {k}")
            elif isinstance(sch.get("additionalProperties"), dict):
                e += schema_errors(x, sch["additionalProperties"], root, f"{at}.{k}")
    for sub in sch.get("allOf", []):
        e += schema_errors(v, sub, root, at)
    if "anyOf" in sch and not any(not schema_errors(v, sub, root, at) for sub in sch["anyOf"]):
        e.append(f"{at}: matches none of anyOf")
    if "oneOf" in sch and sum(not schema_errors(v, sub, root, at) for sub in sch["oneOf"]) != 1:
        e.append(f"{at}: does not match exactly one of oneOf")
    if "not" in sch and not schema_errors(v, sch["not"], root, at):
        e.append(f"{at}: matches a shape that is not allowed")
    if "if" in sch:
        branch = "then" if not schema_errors(v, sch["if"], root, at) else "else"
        if branch in sch:
            e += schema_errors(v, sch[branch], root, at)
    return e


def find_schema():
    for c in (os.environ.get("RL_SCHEMA", ""), str(ROOT / "build" / "recomplauncher.schema.json")):
        if c and os.path.isfile(c):
            return c
    return ""


# ------------------------------------------------------------------------------------------------ 2. the file against the port
SETTINGS_H = (ROOT / "installer/port/jsp/jsp_settings.h").read_text(encoding="utf-8")
SAFEMODE_H = (ROOT / "installer/port/jsp/jsp_safemode.h").read_text(encoding="utf-8")
MAIN_CPP = (ROOT / "installer/port/jsp/main.cpp").read_text(encoding="utf-8")
LAUNCHER_C = (ROOT / "installer/launcher/launcher.c").read_text(encoding="utf-8")
WINDOW_CS = (ROOT / "launcher/JStarsLauncher.cs").read_text(encoding="utf-8").replace("\r\n", "\n")
FIRSTRUN_PY = (HERE / "firstrun.py").read_text(encoding="utf-8")
EBOOT_WORDS = "from your own copy (see RPCS3 and its documentation)"
ROOT_KEYS = {"$schema", "format", "name", "repo", "inputs", "prepare", "start", "saves", "folders", "actions", "exit_codes", "config",
             "settings", "looks", "system"}
ONLINE_KEY = re.compile(r"^(PS3_NET_|PSNR_|PS3_NP_|JSP_ROLLBACK|JSP_NET|NET_|REPSN|PS3RECOMP_SHARED)")


def settings_table():
    """{key: (group, [values], reader default value)} from k_items of jsp_settings.h."""
    arrays = {m.group(1): re.findall(r'"([^"]*)"', m.group(2))
              for m in re.finditer(r"static const char\* const (k_\w+_v)\[\] = \{(.*?)\};", SETTINGS_H, re.S)}
    out = {}
    for m in re.finditer(r'\{\s*"([A-Z_0-9]+)",\s*(G_\w+),\s*"[^"]*",\s*(k_\w+_v),\s*k_\w+_n,\s*[^,]+,\s*(\d+),\s*(\d+),', SETTINGS_H):
        vals = arrays[m.group(3)]
        out[m.group(1)] = (m.group(2), vals, vals[int(m.group(5))])
    return out


def placeholder_paths(j):
    ps = list(j.get("saves", [])) + list(j.get("prepare", {}).get("done", []))
    ps += [e["path"] for c in j.get("config", []) for e in c.get("file", [])]
    ps += [e["path"] for v in j.get("folders", {}).values() for e in v]
    return ps


def our_rules(j):
    """-> list of problems of the file against this port (empty = fits)."""
    p = []
    if not isinstance(j, dict):
        return ["not an object"]
    p += [f"root key {k} not one we ship" for k in j if k not in ROOT_KEYS]
    if j.get("format") != 1 or j.get("$schema") != "https://recomplauncher.com/schema/recomplauncher.json":
        p.append("format 1 and $schema")
    if j.get("repo") != "Tsamiuy/jsp-vs-ex":
        p.append("repo")
    ins = {i.get("id"): i for i in j.get("inputs", [])}
    if set(ins) != {"game", "eboot"}:
        return p + [f"inputs {sorted(ins)}, want game and eboot"]
    g, e = ins["game"], ins["eboot"]
    if g.get("role", "game") != "game" or g.get("formats") != [{"type": "folder"}]:
        p.append("game: role game, a folder only (the port reads a disc folder, no .iso)")
    gc = g.get("check", {})
    if set(gc) != {"file", "ids"} or gc["file"] != "PS3_GAME/PARAM.SFO" or sorted(gc["ids"]) != sorted(firstrun.TITLE_IDS):
        p.append(f"game check {g.get('check')} is not PARAM.SFO + the title ids firstrun.py accepts {sorted(firstrun.TITLE_IDS)}")
    if any(k in g for k in ("dumps", "into", "destination", "extract", "sha256", "optional")):
        p.append("game: nothing placed, no dumps (nothing verified to take), not optional")
    if e.get("role") != "other" or e.get("formats") != [{"type": "file", "extensions": ["elf"]}] or "check" in e or e.get("optional"):
        p.append("eboot: role other, one .elf file, required, unchecked by the launcher (firstrun.py checks it)")
    if EBOOT_WORDS not in e.get("label", ""):
        p.append("eboot label lacks the one wording")
    text = json.dumps(j)
    if re.search(r"(?i)firmware|PS3UPDAT|\.PUP\b|--decrypt|Utilities|Tools\s*>", text):
        p.append("EBOOT wording beyond 'from your own copy, see RPCS3 and its documentation'")
    if set(firstrun.PREPARE_INPUT.values()) != set(ins):
        p.append(f"firstrun.py wrong-input ids {sorted(set(firstrun.PREPARE_INPUT.values()))} are not the input ids")
    pr = j.get("prepare", {})
    if pr.get("program") != j.get("start", {}).get("program") or pr.get("program") != ["jsp-launcher.exe"]:
        p.append("prepare.program is jsp-launcher.exe, the start program (no separate setup program: the guide sends those back)")
    if pr.get("args", [])[:1] != ["--prepare"] or sorted(pr.get("args", [])[1:]) != ["--disc={input:game}", "--eboot={input:eboot}"]:
        p.append(f"prepare.args {pr.get('args')}: --prepare, then each pick as one --flag={{input:id}} argument")
    if re.search(r"(?i)update installed|game update|\.cmd", json.dumps(j)):
        p.append("the file names the game update or a .cmd setup program")
    flags = {s for act in firstrun_parser()._actions for s in act.option_strings}
    for a in pr.get("args", []) + [x for o in pr.get("options", []) for x in o.get("args", [])]:
        if a.split("=", 1)[0] not in flags:
            p.append(f"firstrun.py has no option {a}")
    if sorted(pr.get("done", [])) != sorted([f"{{install}}/game/{firstrun.TREE_EXE['v18']}", f"{{data}}/{firstrun.RL_STAMP}"]):
        p.append(f"prepare.done {pr.get('done')}")
    if any(k in pr for k in ("timeout", "version", "keeps_copy")):
        p.append("prepare: timeout and version are not in the schema; keeps_copy: the game reads the disc while it runs")
    st = j.get("start", {})
    if st.get("program") != ["jsp-launcher.exe"] or "{input:" in json.dumps(st):
        p.append("start runs jsp-launcher.exe (paths.txt has the disc folder; the launcher takes no pick)")
    for path in placeholder_paths(j):
        if not re.match(r"^\{(install|data)\}/", path) or ".." in path.split("/"):
            p.append(f"path outside {{install}} and {{data}}: {path}")
    sv = j.get("saves", [])
    # hdd0 = <data>/hdd0 (main), the game's save root is "<hdd0>_gamedata" (main.cpp), user 00000001 (rpcs3_wizard.SAVE_USER)
    want = f"{{data}}/hdd0_gamedata/dev_hdd0/home/{rpcs3_wizard.SAVE_USER}/savedata"
    if not sv or sv[0] != want or "{data}/play_settings.txt" not in sv or any("*" in s.rsplit("/", 1)[0] for s in sv):
        p.append(f"saves {sv}, want {want} first and the settings file")
    cfg = j.get("config", [])
    if len(cfg) != 1 or cfg[0].get("format") != "ini" or cfg[0].get("file") != [{"path": "{data}/play_settings.txt"}] or \
            any(k in cfg[0] for k in ("always", "ensure", "new", "game_path")):
        p.append("config: one ini file, {data}/play_settings.txt, nothing written behind the player's back")
    table = settings_table()
    for s in j.get("settings", []):
        if s.get("in", "main") != "main" or "choices" not in s:
            p.append(f"setting {s.get('id')}: choices in the main file")
            continue
        keys = {k for c in s["choices"] for k in c.get("set", {})} | set(s.get("defaults", {}))
        for k in keys:
            if ONLINE_KEY.match(k):
                p.append(f"setting {s['id']}: online key {k} (online settings stay in the port's own window)")
            elif k == "RES_SCALE_AUTO":
                if 'kKeyAuto = "RES_SCALE_AUTO"' not in SAFEMODE_H or s.get("defaults", {}).get(k) != "0":
                    p.append("RES_SCALE_AUTO: the safe mode's key, default 0 (no line = the player chose)")
            elif k not in table or table[k][0] not in ("G_DISPLAY", "G_GRAPHICS"):
                p.append(f"setting {s['id']}: {k} is not a display or graphics key of jsp_settings.h")
            else:
                vals = {c["set"][k] for c in s["choices"] if k in c.get("set", {})}
                if not vals <= set(table[k][1]):
                    p.append(f"setting {s['id']}: {sorted(vals - set(table[k][1]))} not values of {k}")
                if s.get("defaults", {}).get(k) != table[k][2]:
                    p.append(f"setting {s['id']}: default of {k} {s.get('defaults', {}).get(k)!r}, the port's default is {table[k][2]!r}")
    for code in j.get("exit_codes", {}):
        if not re.search(rf"\breturn {re.escape(code)};", LAUNCHER_C):
            p.append(f"exit code {code}: jsp-launcher.exe never returns it")
    if j.get("looks", {}).get("allowed") is not False:
        p.append("looks: off until tried with the port")
    return p


def firstrun_parser():
    """firstrun.py's own parser, taken from main() by stopping at parse_args."""
    import argparse
    got = {}

    class Stop(Exception):
        pass

    def grab(self, *a, **k):
        got["p"] = self
        raise Stop
    old = argparse.ArgumentParser.parse_args
    argparse.ArgumentParser.parse_args = grab
    try:
        firstrun.main([])
    except Stop:
        pass
    finally:
        argparse.ArgumentParser.parse_args = old
    return got["p"]


# ------------------------------------------------------------------------------------------------ helpers for firstrun runs
def run_main(argv, env):
    out = io.StringIO()
    old_env = dict(os.environ)
    os.environ.clear()
    os.environ.update(env)
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            try:
                rc = firstrun.main(argv)
            except SystemExit as e:
                rc = e.code
    finally:
        os.environ.clear()
        os.environ.update(old_env)
        if firstrun._log:
            firstrun._log.close()
            firstrun._log = None
        firstrun._prepare = False
    return rc, out.getvalue()


def big_elf(path):
    """A PowerPC64 ELF header padded to the smallest size check E2 accepts: E1 and E2 pass, E3 does not know it."""
    with open(path, "wb") as f:
        f.write(b"\x7fELF\x02\x02\x01\0" + b"\0" * 8 + b"\0\x02\0\x15" + b"\0" * 44)
        f.truncate(firstrun.ELF_MIN_BYTES)


def main(scratch=None):
    tmp = pathlib.Path(scratch) if scratch else pathlib.Path(tempfile.mkdtemp(prefix="rl-test-"))
    tmp.mkdir(parents=True, exist_ok=True)
    j = json.loads(MANIFEST.read_text(encoding="utf-8"))

    # ---- 1. the real schema, when a copy is at hand
    sp = find_schema()
    if sp:
        sch = json.loads(pathlib.Path(sp).read_text(encoding="utf-8"))
        errs = schema_errors(j, sch, sch)
        check(not errs, f"recomplauncher.json validates against the schema copy ({os.path.basename(sp)})", errs)
        refused = {
            "unknown root key": lambda d: d.update(nope=1),
            "format 2": lambda d: d.update(format=2),
            "prepare.timeout (not in the schema)": lambda d: d["prepare"].update(timeout=3600),
            "prepare.version (not in the schema)": lambda d: d["prepare"].update(version="2"),
            "a check on a role other input": lambda d: d["inputs"][1].update(check={"file": "x"}),
            "an input without formats": lambda d: d["inputs"][0].pop("formats"),
            "a bad input id": lambda d: d["inputs"][0].update(id="has space"),
            "an unknown role": lambda d: d["inputs"][1].update(role="firmware"),
            "start without program": lambda d: d["start"].pop("program"),
            "a setting with one choice": lambda d: d["settings"][0].update(choices=d["settings"][0]["choices"][:1]),
            "an unknown setting key": lambda d: d["settings"][0].update(colour="red"),
            "a bad option id": lambda d: d["prepare"]["options"][0].update(id="Unknown-EBOOT"),
            "config format txt": lambda d: d["config"][0].update(format="txt"),
        }
        for name, f in refused.items():
            d = copy.deepcopy(j)
            f(d)
            check(bool(schema_errors(d, sch, sch)), f"schema refuses {name} (negative control)")
        check(not schema_errors({"format": 1}, sch, sch), "schema accepts the smallest file (validator control)")
    else:
        print("note: no RecompLauncher schema copy (RL_SCHEMA or build/recomplauncher.schema.json): schema part skipped")
    # validator controls that need no schema
    toy = {"type": "object", "required": ["a"], "additionalProperties": False,
           "properties": {"a": {"enum": [1]}, "b": {"if": {"const": 1}, "then": {"not": {"const": 1}}}}}
    check(schema_errors({"a": 2}, toy, toy) and schema_errors({"a": 1, "c": 0}, toy, toy) and schema_errors({"a": 1, "b": 1}, toy, toy)
          and not schema_errors({"a": 1, "b": 2}, toy, toy), "the validator refuses enum, unknown keys and if/then/not (controls)")

    # ---- 2. the file against the port
    probs = our_rules(j)
    check(not probs, "recomplauncher.json fits the port (inputs, prepare, start, paths, saves, settings, exit codes)", probs)
    table = settings_table()
    check({"RES_SCALE", "FULLSCREEN", "AA_MODE", "SHADOW_SCALE", "FPS_COUNTER"} <= set(table), "the settings table parses", sorted(table))
    neg = {
        "the deprecated top-level game field": lambda d: d.update(game={"kind": "folder"}),
        "an .iso format": lambda d: d["inputs"][0]["formats"].append({"type": "file", "extensions": ["iso"]}),
        "an invented title id": lambda d: d["inputs"][0]["check"]["ids"].append("BLJS10258"),
        "another EBOOT wording": lambda d: d["inputs"][1].update(label="Your EBOOT.elf, decrypted with the firmware"),
        "an input id firstrun.py does not print": lambda d: d["inputs"][1].update(id="elf"),
        "the pick as two arguments": lambda d: d["prepare"].update(args=["--disc", "{input:game}", "--eboot={input:eboot}"]),
        "an option firstrun.py lacks": lambda d: d["prepare"]["options"][0].update(args=["--yolo"]),
        "a done file nothing writes": lambda d: d["prepare"].update(done=["{install}/game/JStarsRecomp.exe", "{data}/prepared.txt"]),
        "start with the pick": lambda d: d["start"].update(args=["--disc={input:game}"]),
        "a save path in AppData": lambda d: d["saves"].append("{appdata}/JSP Fan Revival/hdd0"),
        "a path that climbs out": lambda d: d["folders"].update(logs=[{"path": "{data}/../logs"}]),
        "saves in the old hdd0 layout": lambda d: d["saves"].__setitem__(0, "{data}/hdd0/home/00000001/savedata"),
        "the settings file in the install folder": lambda d: d["config"][0].update(file=[{"path": "{install}/play_settings.txt"}]),
        "an online key": lambda d: d["settings"].append({"id": "net", "label": "Online", "choices": [
            {"label": "Off", "set": {"PS3_NET_ONLINE": "0"}}, {"label": "On", "set": {"PS3_NET_ONLINE": "1"}}]}),
        "a controls key": lambda d: d["settings"].append({"id": "m", "label": "Input", "choices": [
            {"label": "a", "set": {"INPUT_MODE": "keyboard"}}, {"label": "b", "set": {"INPUT_MODE": "controller"}}]}),
        "a value the game lacks": lambda d: d["settings"][0]["choices"].append({"label": "8K", "set": {"RES_SCALE": "6", "RES_SCALE_AUTO": "0"}}),
        "a wrong game default": lambda d: d["settings"][3].update(defaults={"SHADOW_SCALE": "1"}),
        "an exit code the launcher never returns": lambda d: d["exit_codes"].update({"7": "x"}),
        "looks on": lambda d: d.update(looks={}),
        "prepare.timeout": lambda d: d["prepare"].update(timeout=300),
    }
    for name, f in neg.items():
        d = copy.deepcopy(j)
        f(d)
        check(bool(our_rules(d)), f"refused: {name} (negative control)")

    # ---- 3. the data-folder rule
    ab = str(tmp / "inst" / "recompdata")
    rd = firstrun.rl_data_dir
    check(rd({}) is None and rd({"RECOMPLAUNCHER_DATA": ab}) is None and rd({"RECOMPLAUNCHER": "0", "RECOMPLAUNCHER_DATA": ab}) is None
          and rd({"RECOMPLAUNCHER": "1"}) is None and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "  "}) is None
          and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "recompdata"}) is None
          and rd({"RECOMPLAUNCHER": "true", "RECOMPLAUNCHER_DATA": ab}) is None,
          "no data folder: RECOMPLAUNCHER unset, 0 or true, no, empty or relative RECOMPLAUNCHER_DATA")
    check(rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "/g/JSP/recompdata"}, win=False) == pathlib.Path("/g/JSP/recompdata")
          and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "Z:\\g\\JSP\\recompdata"}, win=True) is not None
          and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "\\g\\recompdata"}, win=True) is None
          and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": "C:recompdata"}, win=True) is None
          and rd({"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": ab}) == pathlib.Path(ab),
          "data folder: RECOMPLAUNCHER=1 and an absolute path (POSIX and Windows rules; rooted or drive-relative refused)")
    inst = tmp / "inst"
    inst.mkdir(parents=True, exist_ok=True)
    rl_env = {"RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": ab, "APPDATA": str(tmp / "appdata")}
    old_env = {"APPDATA": str(tmp / "appdata")}
    check(firstrun.data_dir(inst, False, old_env) == tmp / "appdata" / firstrun.APPDIR and firstrun.data_dir(inst, True, old_env) == inst
          and firstrun.settings_file(inst, True, old_env) == inst / "play_settings.txt"
          and firstrun.settings_file(inst, False, old_env) == tmp / "appdata" / firstrun.APPDIR / "play_settings.txt",
          "RECOMPLAUNCHER unset: data and settings folders as before (portable: the folder, else AppData)")
    check(firstrun.data_dir(inst, True, rl_env) == pathlib.Path(ab) and firstrun.data_dir(inst, False, rl_env) == pathlib.Path(ab)
          and firstrun.settings_file(inst, True, rl_env) == pathlib.Path(ab) / "play_settings.txt",
          "RECOMPLAUNCHER=1 with an absolute data folder: hdd0 and play_settings.txt there, portable or not")
    rel_env = {**rl_env, "RECOMPLAUNCHER_DATA": "recompdata"}
    check(firstrun.data_dir(inst, True, rel_env) == inst and firstrun.settings_file(inst, False, rel_env) == firstrun.settings_file(inst, False, old_env),
          "RECOMPLAUNCHER=1 with a relative data folder: as before")
    (tmp / "inst" / "tree.txt").write_text("v18\n")
    base = dict(root=str(inst), disc=str(tmp / "disc"), eboot=str(tmp / "EBOOT.elf"), hdd0=str(inst / "hdd0"), devflash=str(inst / "dev_flash"),
                rpcs3="", toolchain=str(inst / "toolchain"), force=[], jobs=1, jobs_build=1, python=None)
    class Ctx(firstrun.Ctx):   # the place step's own inputs; the earlier steps' digests need a real lift, so they are stood in for
        def inputs(self, step):
            return super().inputs(step) if step == "place" else {"stand-in": step}
    c_old = Ctx(firstrun.argparse.Namespace(**base), "US", "BLUS31519")
    lines = firstrun.paths_lines(c_old)
    check(lines == ["PS3_VFS_ROOT=" + firstrun.pack_path(firstrun.vfs_root(tmp / "disc"), inst), "PS3_HDD0_ROOT=@APP@/hdd0",
                    "PS3_DEV_FLASH=@APP@/dev_flash", "PS3_TITLE=J-Stars Victory VS+", "PS3_VERBOSE=0", "EXE=jsp.exe", "ELF=EBOOT.elf"],
          "paths.txt without a data folder: the same seven lines as before, no JSP_DATA_DIR", lines)
    c_rl = Ctx(firstrun.argparse.Namespace(**{**base, "hdd0": ab + "/hdd0", "data": pathlib.Path(ab)}), "US", "BLUS31519")
    lines_rl = firstrun.paths_lines(c_rl)
    check("JSP_DATA_DIR=@APP@/recompdata" in lines_rl and "PS3_HDD0_ROOT=@APP@/recompdata/hdd0" in lines_rl,
          "paths.txt with the data folder: JSP_DATA_DIR=@APP@/recompdata, hdd0 inside it (the folder can still move)", lines_rl)
    for c in (c_old, c_rl):
        c._cache.update(eboot="stand-in", tools="stand-in")   # the digests every step's inputs start with
    inp_old, inp_rl = c_old.inputs("place"), c_rl.inputs("place")
    check("data_dir" not in inp_old and inp_rl.get("data_dir") == ab and set(inp_rl) - set(inp_old) == {"data_dir"},
          "place inputs: no new key without a data folder (old markers stay current), the folder with one")
    # the launcher's own reading of the line (load_env: @APP@ -> its folder) and the settings window's DataDir give the same folder
    expanded = next(v for v in lines_rl if v.startswith("JSP_DATA_DIR=")).split("=", 1)[1].replace("@APP@", str(inst))
    check(pathlib.Path(expanded) == pathlib.Path(ab), "JSP_DATA_DIR expands (@APP@ = the install folder) to the data folder", expanded)

    ls = LAUNCHER_C[LAUNCHER_C.index("static void load_settings("):]
    ls = ls[:ls.index("\n}\n")]
    order = [ls.find(x) for x in ("flag_settings(cmd", 'GetEnvironmentVariableA("JSP_DATA_DIR"', 'settings_here.txt", here);\n    if (file_exists',
                                  '"APPDATA"')]
    check(all(o >= 0 for o in order) and order == sorted(order), "launcher.c rule order: --settings, data folder, marker, install, AppData",
          order)
    check('JSP_SETTINGS_FILE", f);' in ls[ls.find("JSP_DATA_DIR"):ls.find("settings_here.txt\", here);\n    if (file_exists")],
          "launcher.c: with the data folder the game saves there even before the file exists (JSP_SETTINGS_FILE)")
    wm = LAUNCHER_C[LAUNCHER_C.index("int WINAPI WinMain"):]
    check(wm.find('SetEnvironmentVariableA("JSP_DATA_DIR", NULL)') >= 0 and
          wm.find('SetEnvironmentVariableA("JSP_DATA_DIR", NULL)') < wm.find("load_env(path, exe"),
          "launcher.c: JSP_DATA_DIR comes from paths.txt alone (cleared before it is read)")
    check(re.search(r'dn < sizeof data && !GetEnvironmentVariableA\("PS3RECOMP_SHARED_DIR"', wm) is not None and '"%s\\\\shared", data' in wm,
          "launcher.c: the online files go to <data>\\shared only when PS3RECOMP_SHARED_DIR is unset")
    check(re.search(r'under_rl = GetEnvironmentVariableA\("RECOMPLAUNCHER", rl, sizeof rl\) == 1 && rl\[0\] == \'1\';', wm) is not None
          and "if (boosted || under_rl)" in wm and "return under_rl ? (int)code : 0;" in wm,
          "launcher.c: under RECOMPLAUNCHER=1 it waits for the game and returns its exit code; otherwise 0 as before")
    check(re.search(r'strncmp\(cmd, "--prepare", 9\)[^\n]*return run_prepare\(here, ', wm) is not None
          and wm.find("run_prepare(here") < wm.find("paths.txt"),
          "launcher.c: --prepare is handled before paths.txt is looked for (it does not exist before the first build)")
    rp = LAUNCHER_C[LAUNCHER_C.index("static int run_prepare("):LAUNCHER_C.index("int WINAPI WinMain")]
    check("firstrun.py\\\" --prepare --root" in rp and "toolchain\\\\python\\\\python.exe" in rp and "WaitForSingleObject(pi.hProcess, INFINITE)" in rp
          and "return (int)code;" in rp and "STARTF_USESTDHANDLES" in rp and "CREATE_NO_WINDOW" in rp and "return 2;" in rp,
          "launcher.c: --prepare runs the bundled Python on firstrun.py --prepare, passes output on, waits, returns its exit code (2 without Python)")
    sd = WINDOW_CS[WINDOW_CS.index("public static string SharedDir("):]
    sd = sd[:sd.index("\n        }\n")]
    check(sd.find("PS3RECOMP_SHARED_DIR") < sd.find("DataDir(installRoot)") < sd.find("portable=1"),
          "settings window: shared folder order env, data folder, portable, AppData")
    isf = WINDOW_CS[WINDOW_CS.index("static string InstalledSettingsFile("):]
    isf = isf[:isf.index("\n        }\n")]
    check(isf.find("OnlineIni.DataDir(dir)") >= 0 and isf.find("OnlineIni.DataDir(dir)") < isf.find("settings_here.txt"),
          "settings window: the data folder's play_settings.txt first, as jsp-launcher.exe")
    dd = WINDOW_CS[WINDOW_CS.index("public static string DataDir("):]
    dd = dd[:dd.index("\n        }\n")]
    check('"paths.txt"' in dd and 'StartsWith("JSP_DATA_DIR=")' in dd and 'StartsWith("@APP@")' in dd and "return \"\";" in dd,
          "settings window: DataDir reads JSP_DATA_DIR from paths.txt only, expands @APP@, '' without it")
    net = re.compile(r"WebClient|HttpWebRequest|HttpClient|urlopen|urllib|InternetOpen|WinHttp|releases/latest|api\.github\.com")
    check(not net.search(LAUNCHER_C) and not net.search(WINDOW_CS) and not net.search(FIRSTRUN_PY),
          "no update check or download in jsp-launcher.exe, the settings window or firstrun.py (none under RecompLauncher either)")

    # ---- 4. firstrun.py --prepare
    eu = tmp / "fx_eu"
    argv0 = sys.argv
    for args in ([str(tmp / "fx")], [str(eu), "BLJS10258"]):   # make_fixture.py reads its command line
        sys.argv = ["make_fixture.py", *args]
        make_fixture.main()
    sys.argv = argv0
    pr = tmp / "prep"
    pr.mkdir(exist_ok=True)
    (pr / "tree.txt").write_text("v18\n")
    shutil.copy2(HERE / "eboot_ids.json", pr / "eboot_ids.json")
    big = tmp / "big.elf"
    big_elf(big)
    data = pr / "recompdata"
    env = {k: v for k, v in os.environ.items() if not k.startswith("RECOMPLAUNCHER")}
    rlenv = {**env, "RECOMPLAUNCHER": "1", "RECOMPLAUNCHER_DATA": str(data)}
    rc, out = run_main(["--prepare", "--root", str(pr), f"--disc={eu / 'disc'}", f"--eboot={tmp / 'fx' / 'EBOOT.elf'}", "--until", "checks"], rlenv)
    last = out.strip().splitlines()
    check(rc == 1 and "progress 0.01" in out and any(x.startswith("wrong-input game TITLE_ID BLJS10258") for x in last[-2:])
          and any(x.startswith("wrong-input eboot ") for x in last[-2:]),
          "--prepare: another disc and a stand-in ELF end in wrong-input game and wrong-input eboot, last", last[-4:])
    check(data.is_dir() and (pr / "logs").is_dir() and any((pr / "logs").glob("firstrun-*.log")),
          "--prepare: the data folder is made and the log goes to <root>/logs")
    (data / firstrun.RL_STAMP).write_text("old\n")
    rc, out = run_main(["--prepare", "--root", str(pr), f"--disc={tmp / 'fx' / 'disc'}", f"--eboot={big}", "--until", "checks"], rlenv)
    last = out.strip().splitlines()
    check(rc == 1 and last[-1].startswith("wrong-input eboot ") and "not a build this port knows" in last[-1]
          and not (data / firstrun.RL_STAMP).exists() and not any(x.startswith("wrong-input game") for x in last),
          "--prepare: an unknown EBOOT.elf is refused as wrong-input eboot; the old prepared.txt is gone", last[-2:])
    rc, out = run_main(["--prepare", "--root", str(pr), f"--disc={tmp / 'fx' / 'disc'}", f"--eboot={big}", "--until", "checks",
                        "--allow-unknown-eboot"], rlenv)
    check(rc == 0 and "WARN E3 UNSUPPORTED" in out and "RESULT: ok, inputs accepted" in out and "wrong-input" not in out
          and firstrun.scrub(f"RecompLauncher data folder: {data}") in out,   # say() scrubs the home folder (CI's scratch is under it)
          "--prepare with the opt-in (the manifest's option): checks pass, unsupported said", out.strip().splitlines()[-2:])
    rc, out = run_main(["--prepare", "--root", str(pr), f"--disc={tmp / 'fx' / 'disc'}", f"--eboot={big}", "--until", "checks",
                        "--allow-unknown-eboot"], env)
    check(rc == 0 and "RecompLauncher data folder" not in out, "--prepare without RECOMPLAUNCHER: no data folder (today's rules)")
    rc, out = run_main(["--prepare", "--interactive", "--root", str(pr)], env)
    check(rc == 2 and "--prepare asks nothing" in out, "--prepare with --interactive is refused (exit 2)", out.strip()[-200:])
    rc, out = run_main(["--root", str(pr), f"--disc={eu / 'disc'}", f"--eboot={tmp / 'fx' / 'EBOOT.elf'}", "--until", "checks"], env)
    check(rc == 1 and "progress " not in out and "wrong-input" not in out, "without --prepare: no progress or wrong-input lines (as before)")
    # the whole setup on stand-in steps: the done stamp, a rerun on a finished build, a missing stamp, a failed step
    saved = {n: getattr(firstrun, n) for n in ("check_toolchain", "check_movie", "check_space", "step_lift", "step_spu", "step_build", "step_place", "lod_hook_plan", "verify_lod_hooks")}
    fail_build = []

    def stub(files, ok=lambda: True):
        def f(c):
            if not ok():
                return False
            for rel in files:
                (c.root / rel).parent.mkdir(parents=True, exist_ok=True)
                (c.root / rel).write_text("stand-in\n")
            return True
        return f
    exe = firstrun.TREE_EXE["v18"]
    firstrun.check_toolchain = firstrun.check_movie = firstrun.check_space = lambda *a: []
    firstrun.lod_hook_plan, firstrun.verify_lod_hooks = (lambda c: "stand-in"), (lambda c: None)   # the LOD tool is the payload's, not run here
    firstrun.step_lift = stub(["build/recompiled/ppu_recomp.h", "build/recompiled/ppu_recomp_0.cpp"])
    firstrun.step_spu = stub(["build/spu/spu_workloads.c", "build/spu/a/spu_recomp.c"])
    firstrun.step_build = stub([f"build/port/{exe}"], lambda: not fail_build)
    firstrun.step_place = stub([f"game/{exe}", "game/EBOOT.elf", "paths.txt"])
    full = ["--prepare", "--root", str(pr), f"--disc={tmp / 'fx' / 'disc'}", f"--eboot={big}", "--allow-unknown-eboot"]
    stamp = data / firstrun.RL_STAMP
    try:
        shutil.rmtree(pr / "build", ignore_errors=True)
        rc, out = run_main(full, rlenv)
        check(rc == 0 and out.count("running:") == 4 and "progress 1.00 Ready to play" in out and stamp.is_file() and (pr / "game" / exe).is_file(),
              "--prepare, whole setup on stand-in steps: four steps run, Ready to play, the done stamp is written last", out.strip().splitlines()[-3:])
        stamp.unlink()
        rc, out = run_main(full, rlenv)
        check(rc == 0 and "running:" not in out and out.count("already done") == 4 and "progress 1.00 Already built" in out and stamp.is_file(),
              "--prepare, the done stamp missing on a finished build: nothing is built again, Already built, the stamp is written again", out.strip().splitlines()[-3:])
        stamp.write_text("stale\n")
        rc, out = run_main(full, rlenv)
        check(rc == 0 and "progress 1.00 Already built" in out and stamp.read_text() != "stale\n",
              "--prepare, a rerun on a finished build: Already built, the stamp is rewritten, not trusted from the last run")
        rc, out = run_main(full, env)
        check(rc == 0 and "[build] already done" in out and "[place] running: input changed: data_dir" in out,
              "--prepare, the same build without a data folder: the build is kept, only the place step runs again (its data folder input changed)")
        (pr / "build" / "markers" / "build.done").unlink()
        fail_build.append(1)
        rc, out = run_main(full, rlenv)
        last = out.strip().splitlines()
        check(rc == 1 and not stamp.exists() and "progress 1.00" not in out and last[-1].startswith("The build step stopped. Press Set Up again"),
              "--prepare, a step that fails: exit 1, no done stamp, the last line says what to do", last[-2:])
        fail_build.clear()
        rc, out = run_main(full, rlenv)
        check(rc == 0 and "[lift] already done" in out and "[build] running" in out and stamp.is_file(),
              "--prepare, set up again after the failure: the stopped step runs, finished ones are skipped, the stamp comes back")
    finally:
        for n, f in saved.items():
            setattr(firstrun, n, f)
        firstrun._prepare = False
    # the heartbeat while one command works
    old = firstrun.HEARTBEAT_S
    firstrun.HEARTBEAT_S, firstrun._prepare, firstrun._progress = 0.2, True, 0.3
    buf = io.StringIO()
    try:
        with contextlib.redirect_stdout(buf):
            ok, _ = firstrun.run("build: ninja", [sys.executable, "-c", "import time; time.sleep(0.9)"], tmp / "hb.log")
    finally:
        firstrun.HEARTBEAT_S, firstrun._prepare = old, False
    check(ok and "progress 0.30 build: ninja: still working" in buf.getvalue(), "--prepare: a progress line repeats while a command works")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        ok, _ = firstrun.run("build: ninja", [sys.executable, "-c", "raise SystemExit(3)"], tmp / "hb2.log")
    check(not ok and "progress" not in buf.getvalue() and "FAILED rc=3" in buf.getvalue(), "run(): exit code kept, no progress lines outside --prepare")

    # ---- 5. the zip
    pay = tmp / "payload"
    import assemble_portable as ap_mod
    for r in (*ap_mod.REQUIRED, "tools/lift_jobs.py"):
        (pay / r).parent.mkdir(parents=True, exist_ok=True)
        (pay / r).write_text("stand-in\n")
    (pay / "tree.txt").write_text("v18\n")
    (pay / "VERSION.txt").write_text("9.9.9\n")
    zout = tmp / "zip"
    r = subprocess.run([sys.executable, "-I", str(HERE / "assemble_portable.py"), "--payload", str(pay), "--out", str(zout)],
                       capture_output=True, text=True)
    check(r.returncode == 0, "assemble_portable.py packs the stand-in payload", r.stderr[-300:])
    zp = zout / "jsp-9.9.9-portable.zip"
    if zp.is_file():
        z = zipfile.ZipFile(zp)
        names = z.namelist()
        top = names[0].split("/")[0]
        check(f"{top}/recomplauncher.json" in names and z.read(f"{top}/recomplauncher.json") == MANIFEST.read_bytes(),
              "zip: recomplauncher.json at the top (inside the one top folder), byte for byte the repository's")
        check(all(f"{top}/{p}" in names for p in j["start"]["program"] + j["prepare"]["program"]),
              "zip: start.program and prepare.program are next to it")
        check(not any(n.lower().endswith("jsp-prepare.cmd") or n.endswith(".cmd") and "prepare" in n.lower() for n in names),
              "zip: no separate setup program (jsp-launcher.exe --prepare does it)")
        check(not any("/recompdata" in n for n in names), "zip: no recompdata folder (the guide: never ship one)")
    (pay / "recompdata").mkdir()
    r = subprocess.run([sys.executable, "-I", str(HERE / "assemble_portable.py"), "--payload", str(pay), "--out", str(tmp / "zip2")],
                       capture_output=True, text=True)
    check(r.returncode == 1 and "recompdata" in r.stderr, "a payload with a recompdata folder is refused (negative control)")

    if not scratch:
        shutil.rmtree(tmp, ignore_errors=True)
    print("RESULT:", "PASS" if not bad else f"FAIL ({bad})")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:2]))
