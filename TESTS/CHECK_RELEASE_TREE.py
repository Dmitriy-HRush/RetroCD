"""Static checkout checks for the legacy release build (no Windows/DDK needed)."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
def read(path):
    return (root / path).read_text(encoding="ascii")

def check_batch(path):
    raw = (root / path).read_bytes()
    assert raw.count(b"\n") == raw.count(b"\r\n"), path + ": DOS CRLF required"
    code = raw.decode("ascii")
    labels = re.findall(r"^:([a-z0-9_]+)\b", code, re.I | re.M)
    assert len(labels) == len(set(x.lower() for x in labels)), path
    targets = re.findall(r"\bgoto ([a-z0-9_]+)\b", code, re.I)
    assert set(x.lower() for x in targets) <= set(x.lower() for x in labels), path
    return code

for name in ("NT04", "NT04B", "FILEWORK", "NT05", "NT06", "NT08", "NT09", "NT10"):
    assert not (root / "BUSNT" / name).exists(), name
for name in ("RCDNT.C", "CONTROL_ABI.H", "WORKER_MAILBOX.H", "TIMING.H",
             "SOURCES", "MAKEFILE", "FILEWORK/RCDFILE.C", "FILEWORK/SOURCES",
             "CONTROL/RCDNTCTL.C", "CONTROL/SOURCES"):
    assert (root / "BUSNT/DRIVER" / name).is_file(), name

# The three DDK projects still build the exact matched driver names.
for directory, target in (("", "rcdnt"), ("FILEWORK/", "rcdfile"),
                          ("CONTROL/", "rcdntctl")):
    assert "TARGETNAME=" + target in read("BUSNT/DRIVER/" + directory + "SOURCES")

# Functional modules are release inputs; standalone tests are not.
for directory, names in (
        ("DRIVER", "AUDIO_BRIDGE.H"),
        ("FORMATS", "CCD_MAP.H CUE_CONTROL.H CUE_GEOMETRY.H MDS_MAP.H MDX_CONTROL.H MDX_RUNTIME.H MULTI_CUE.H NRG_MAP.H"),
        ("SCSI", "RAW_MAP.H RAW_READ.H READ_RESULT.H SPT_TRANSPORT.H"),
        ("DRIVES", "SCSI_INVENTORY.H LETTER_POLICY.H LETTER_PERSIST.H TARGET_PROBE.H TARGET_STATE.H ADAPTER_CONTROL.H"),
        ("TESTS/REGRESSION", "CHECK_HOST.sh CHECK_VC5.BAT")):
    for name in names.split():
        assert (root / "BUSNT" / directory / name).is_file(), (directory, name)
for name in ("FORMATS", "SCSI", "DPM", "DRIVES", "REGRESSION"):
    assert (root / "BUSNT/TESTS" / name).is_dir(), name
for directory in ("DRIVER", "FORMATS", "SCSI", "DRIVES"):
    assert not list((root / "BUSNT" / directory).rglob("*TEST.C")), directory

# Resolve all quoted local source includes with both path separators.
count = 0
for f in root.rglob("*"):
    if f.suffix.lower() not in (".c", ".h") or not f.is_file():
        continue
    for inc in re.findall(rb'^\s*#\s*include\s*"([^"]+)"', f.read_bytes(), re.M):
        path = f.parent / inc.decode("ascii").replace("\\", "/")
        assert path.is_file(), (f.relative_to(root), inc)
        source_parts = f.relative_to(root).parts
        target_parts = path.resolve().relative_to(root).parts
        if "TESTS" not in source_parts and "DIAG" not in source_parts:
            assert "TESTS" not in target_parts, (f.relative_to(root), inc)
        count += 1

# Standalone VC5 BAT files are still DOS-compatible after relocation.
for batch in (root / "BUSNT/TESTS").rglob("*.BAT"):
    check_batch(batch.relative_to(root).as_posix())

build = check_batch("BUILD.BAT")
apps = check_batch("BLD/APPS.BAT")
nt = check_batch("BLD/NT4.BAT")
win9x = check_batch("BLD/WIN9X.BAT")
gui = check_batch("BLD/GUI.BAT")
vcenv = check_batch("BLD/VCENV.BAT")
pdr = check_batch("PDR/PDR.BAT")
assert list(root.glob("*.BAT")) == [root / "BUILD.BAT"]
assert "BUILD_NT04B" not in build and "PACK_NT04C" not in build
assert 'set RCD_OUTPUT=OUT' in build and 'set RCD_OUTPUT=OUT\\Diag' in build
assert "SETENV.BAT" not in apps and "SETENV.BAT" not in gui
assert "C:\\NT4DDK\\BIN\\SETENV.BAT C:\\NT4DDK FREE" in nt
assert "C:\\98DDK\\BIN\\SETENV.BAT C:\\98DDK FREE" in win9x
assert "call BLD\\VCENV.BAT" in nt and "call BLD\\VCENV.BAT" in win9x
assert "set PATH=C:\\PROGRA~1\\DEVSTU~1\\VC\\BIN;" in vcenv
assert nt.count("build.exe -ceZ") == 3
assert "BUSNT\\DRIVER\\CONTROL_ABI.H" in nt
for script in (build, apps, nt, win9x, gui, vcenv):
    assert not re.search(r"BUSNT[\\/](?:NT0[45689]|NT10)[\\/]", script, re.I)
    assert "BUSNT\\TESTS" not in script.upper()
assert nt.index("cd FILEWORK") < nt.index("cd CONTROL")
assert nt.index("Building rcdfile.sys") < nt.index("Building rcdnt.sys") < nt.index("Building rcdntctl.sys")
assert win9x.count("build.exe -c") == 2
for driver in ("rcdfile.sys", "rcdnt.sys", "rcdntctl.sys"):
    assert "%RCD_OUTPUT%\\WinNT\\" + driver in nt
for source in ("RETROCD.C", "AUDIO\\CDDA_PLAYER.C", "SETUP\\INSTALL.C", "SETUP\\UNINSTALL.C"):
    assert source in apps
assert apps.count("/DRCD_RELEASE_BUILD=0") == 1
assert apps.count("/DRCD_RELEASE_BUILD=1") == 1
assert "if exist PATCH95.EXE goto CLEANFAIL" in pdr
assert "for %%F in (Readme.txt Readme_en.txt Readme_ru.txt LICENSE THIRD_PARTY_NOTICES.md) do if exist %RCD_OUTPUT%\\%%F goto READMEFAIL" in apps
# Both DDKs request clean compiles on each selected driver build.
for script in (nt, win9x):
    assert all(" -c" in line for line in script.splitlines() if line.startswith("build.exe "))
assert apps.count("%RCD_USER_DEFINES% /IC:") == 2
for stage, script in (("WIN9X", win9x), ("NT4", nt), ("APPS", apps), ("GUI", gui)):
    assert ">BLD\\" + stage + ".OK" in script
    assert "if not exist BLD\\" + stage + ".OK goto FAIL" in build
assert "call BLD\\WIN9X.BAT" in build
assert '"%COMSPEC%" /c BLD\\NT4.BAT' in build
assert '"%COMSPEC%" /c BLD\\WIN9X.BAT' in build
print("RELEASE TREE PASS (%d quoted includes; build layout and CRLF)" % count)
