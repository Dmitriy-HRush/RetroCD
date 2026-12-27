"""Model the public BAT's limited command subset; no DDK/Windows execution.

The stage calls are mocked at the boundary. This checks actual dispatcher
branching, selected outputs, success marker handling and failure cleanup.
"""
from pathlib import Path
import re

script = Path(__file__).resolve().parents[1] / "BUILD.BAT"
lines = script.read_text("ascii").splitlines()
labels = {line[1:].lower(): i for i, line in enumerate(lines) if line.startswith(":")}
stages = ("WIN9X", "NT4", "APPS", "GUI")
driver_files = ("RcdBus.sys", "RcdPrt.pdr", "RcdBus.inf", "RcdPrt.inf")
products = {
    "WIN9X": [path + "\\" + name for path in ("Win95", "Win98") for name in driver_files],
    "NT4": ["WinNT\\rcdfile.sys", "WinNT\\rcdnt.sys", "WinNT\\rcdntctl.sys"],
    "APPS": ["RetroCD.exe", "Install.exe", "Uninstall.exe"],
    "GUI": ["RetroCDGui.exe"],
}

def run(arg="", nt=True, ddk98=True, ddknt=True, headers=True,
        fail=None, stale_locked=False, second="", previous=None, version_locked=False):
    env = {"OS": "Windows_NT" if nt else "", "COMSPEC": "CMD.EXE",
           "RCD_BUILD_OK": "stale"}
    files = {"BLD\\" + stage + ".BAT" for stage in stages}
    files.add("GENERAL\\RCD_VERSION.H")
    files.update(("BLD\\VCENV.BAT", "C:\\RETROCD\\BLD\\WIN9X.BAT",
                  "OUT\\NUL", "OUT\\DIAG\\NUL"))
    if ddk98:
        files.add("C:\\98DDK\\BIN\\SETENV.BAT")
    if ddknt:
        files.add("C:\\NT4DDK\\BIN\\SETENV.BAT")
    if headers:
        files.add("C:\\98DDK\\INC\\WIN98\\NUL")
    files.update("BLD\\" + stage + ".OK" for stage in stages)
    for output in ("OUT", "OUT\\DIAG"):
        for fileset in products.values():
            files.update(output + "\\" + product.upper() for product in fileset)
        files.add(output + "\\RETROCD_DIAG.EXE")
    if previous is not None:
        files = {f for f in files if not f.startswith("OUT\\")} | previous
    initial = files.copy()
    events = []
    output_messages = []
    position = 0

    def execute(command):
        nonlocal position
        command = command.strip()
        if not command or command.startswith((":", "@", "rem ")):
            return
        if command in ("C:", "cd \\RETROCD"):
            return
        if command.startswith("if errorlevel "):
            # Modeled FIND checks: the emitted header exists and is writable.
            if "GENERAL\\RCD_VERSION.H" not in files:
                execute(command.split(" ", 3)[3])
            return
        if command.startswith("if "):
            match = re.match(r'^if (not )?exist (\S+) (.+)$', command)
            if match:
                condition = match.group(2).upper() in files
                if condition != bool(match.group(1)):
                    execute(match.group(3))
                return
            match = re.match(r'^if (not )?"([^"]*)"=="([^"]*)" (.+)$', command)
            assert match, command
            condition = match.group(2) == match.group(3)
            if condition != bool(match.group(1)):
                execute(match.group(4))
            return
        if command.startswith("for "):
            match = re.match(r"^for (%%\w) in \(([^)]+)\) do (.+)$", command)
            assert match, command
            for value in match.group(2).split():
                execute(match.group(3).replace(match.group(1), value))
            return
        if command.startswith("goto "):
            position = labels[command[5:].lower()]
            return
        if command.startswith("set "):
            key, value = command[4:].split("=", 1)
            env[key.upper()] = value
            return
        if command.startswith("echo "):
            if ">" in command:
                files.add(command.rsplit(">", 1)[1].upper())
            else:
                output_messages.append(command[5:])
            return
        if command.startswith("find "):
            return
        if command.startswith("md "):
            files.add(command[3:].upper() + "\\NUL")
            return
        if command.startswith("del "):
            path = command[4:].upper()
            if not (stale_locked and path == "BLD\\WIN9X.OK") and not (version_locked and path == "GENERAL\\RCD_VERSION.H"):
                files.discard(path)
            return
        match = re.match(r'^(call|"CMD.EXE" /c) BLD\\(\w+)\.BAT$', command)
        assert match, command
        stage = match.group(2)
        assert "GENERAL\\RCD_VERSION.H" in files and env["RCD_VERSION"]
        assert (match.group(1) != "call") == nt
        output = env["RCD_OUTPUT"].upper()
        diagnostic = env["RCD_DIAG_BUILD"] == "1"
        events.append((stage, output, diagnostic))
        if stage != fail:
            files.add("BLD\\" + stage + ".OK")
        # A failed stage may have published some output before failure.
        files.update(output + "\\" + p.upper() for p in products[stage])
        if stage == "APPS":
            files.discard(output + "\\RETROCD_DIAG.EXE")
            if diagnostic:
                files.add(output + "\\RETROCD_DIAG.EXE")

    for _ in range(1000):
        if position >= len(lines):
            break
        line = lines[position]
        position += 1
        line = re.sub(r"(?<!%)%([A-Z_][A-Z0-9_]*)%", lambda m: env.get(m.group(1), ""), line)
        line = line.replace("%1", arg).replace("%2", second)
        execute(line)
    else:
        raise AssertionError("dispatcher loop")
    return env.get("RCD_BUILD_OK") == "1", events, files, initial, output_messages

def ok(arg, expected, **kw):
    success, events, files, initial, _ = run(arg, **kw)
    assert success and [event[0] for event in events] == expected, (arg, events)
    expected_root = "OUT\\DIAG" if arg.lower() == "diag" else "OUT"
    assert all(e[1] == expected_root and e[2] == (expected_root != "OUT") for e in events)
    assert not any("BLD\\" + stage + ".OK" in files for stage in stages)

def refused(arg, **kw):
    success, events, files, initial, _ = run(arg, **kw)
    assert not success and not events, arg
    assert {f for f in files if f.startswith("OUT")} == {f for f in initial if f.startswith("OUT")}

ok("all", list(stages))
ok("ALL", list(stages))
ok("98", ["WIN9X", "APPS"], nt=False, ddknt=False)
ok("98", ["WIN9X", "APPS"], ddknt=False)
ok("nt", ["NT4", "APPS"], ddk98=False)
ok("NT", ["NT4", "APPS"])
ok("gui", ["GUI"], nt=False, ddk98=False, ddknt=False, headers=False)
ok("GUI", ["GUI"], ddk98=False, ddknt=False, headers=False)
ok("diag", ["WIN9X", "APPS"], nt=False, ddknt=False)
ok("diag", ["WIN9X", "NT4", "APPS"])
ok("DIAG", ["NT4", "APPS"], ddk98=False)
refused("")
refused("garbage")
refused("all", second="extra")
refused("all", nt=False)
refused("nt", nt=False)
refused("all", ddk98=False)
refused("all", ddknt=False)
refused("nt", headers=False)
refused("98", stale_locked=True)
success, events, files, initial, _ = run("all", version_locked=True)
assert not success and not events
assert not any("OUT\\" + p.upper() in files for fs in products.values() for p in fs)
for stage in stages:
    success, events, files, initial, _ = run("all", fail=stage)
    assert not success and [event[0] for event in events] == list(stages)[:stages.index(stage)+1]
    assert not any("OUT\\" + p.upper() in files for fs in products.values() for p in fs)
    assert {f for f in files if f.startswith("OUT\\DIAG")} == {f for f in initial if f.startswith("OUT\\DIAG")}
success, events, files, initial, _ = run("diag", fail="NT4")
assert not success and [e[0] for e in events] == ["WIN9X", "NT4"]
assert {f for f in files if f.startswith("OUT\\") and not f.startswith("OUT\\DIAG")} == {f for f in initial if f.startswith("OUT\\") and not f.startswith("OUT\\DIAG")}
success, events, files, initial, _ = run("gui", fail="GUI")
assert not success and "OUT\\RETROCDGUI.EXE" not in files
assert {f for f in files if f.startswith("OUT") and f != "OUT\\RETROCDGUI.EXE"} == {f for f in initial if f.startswith("OUT") and f != "OUT\\RETROCDGUI.EXE"}
# Follow the same output state through real dispatcher command sequences.
# Only stage effects are mocked; this does not model DDK object timestamps.
def outputs(files):
    return {f for f in files if f.startswith("OUT\\")}

success, events, files, _, _ = run("all", previous={"OUT\\NUL", "OUT\\DIAG\\NUL"})
assert success and "OUT\\RETROCD_DIAG.EXE" not in files
retail = {f for f in outputs(files) if not f.startswith("OUT\\DIAG\\")}
success, events, files, _, _ = run("diag", previous=outputs(files))
assert success and "OUT\\DIAG\\RETROCD_DIAG.EXE" in files
assert {f for f in outputs(files) if not f.startswith("OUT\\DIAG\\")} == retail
diag = {f for f in outputs(files) if f.startswith("OUT\\DIAG\\")}
success, events, files, _, _ = run("all", previous=outputs(files) | {"OUT\\RETROCD_DIAG.EXE"})
assert success and "OUT\\RETROCD_DIAG.EXE" not in files
assert {f for f in outputs(files) if f.startswith("OUT\\DIAG\\")} == diag
success, events, files, _, _ = run("nt", fail="APPS", previous=outputs(files))
assert not success and "OUT\\WINNT\\RCDNT.SYS" not in files
assert "OUT\\WIN95\\RCDBUS.SYS" in files and "OUT\\WIN98\\RCDBUS.SYS" in files
assert {f for f in outputs(files) if f.startswith("OUT\\DIAG\\")} == diag
print("BUILD DISPATCH PASS (30 modeled scenarios; stage calls mocked)")
