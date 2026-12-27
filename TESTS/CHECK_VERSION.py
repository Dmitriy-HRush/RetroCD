"""Host static/model test: one BUILD version reaches all display surfaces.
Does not run COMMAND.COM, VC5, MASM or the DDK.
"""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
def read(path):
    return (root / path).read_text("latin1")
build = read("BUILD.BAT")
version, = re.findall(r"^set RCD_VERSION=(\d+\.\d{2})$", build, re.M)
header = read("GENERAL/RCD_VERSION.H")
generated = "\n".join(
    line[5:].split(">", 1)[0].replace("%RCD_VERSION%", version)
    for line in build.splitlines()
    if line.startswith("echo ") and ">GENERAL\\RCD_VERSION.H" in line
) + "\n"
assert generated == header
assert build.index("echo #endif") < build.index("call BLD\\WIN9X.BAT")
assert build.index("echo #endif") < build.index("call BLD\\GUI.BAT")
for path in ("RETROCD.C", "CONTROL/NT_CLIENT.H", "GUI/TRAY_APP.C",
             "SETUP/INSTALL.C", "SETUP/UNINSTALL.C", "SETUP/NT_INSTALL.H"):
    assert "RCD_VERSION_STRING" in read(path), path
for path in ("BUS95/RCDBUS.C", "BUS98/RCDBUS.C"):
    assert 'L"RetroCD IOS Bridge " RCD_VERSION_WSTRING' in read(path)
gui = read("GUI/TRAY_APP.C")
assert "TR(PRODUCT_VERSION), RCD_VERSION_STRING" in gui
assert "StartCommand(window, IDM_ABOUT" not in gui
for lang in ("EN", "RU", "PL", "DE", "FR"):
    locale = read("GUI/TRAY_TEXT_" + lang + ".H")
    assert locale.count("RCD_TEXT(PRODUCT_VERSION,") == 1
    assert not re.search(r"RCD_TEXT\((GUI_VERSION|CLI_VERSION|VERSION_UNKNOWN),", locale)
titles = read("SETUP/SETUP_DIALOG_TEXT.H")
for arr in re.findall(r"\[RCD_DLG_COUNT\] = \{(.*?)\n    \};", titles, re.S):
    entries = [line for line in arr.splitlines() if line.strip().startswith('"')]
    assert len(entries) == 41
    assert [i for i, line in enumerate(entries) if "RCD_VERSION_STRING" in line] == [0,1,2,20,38]
assert titles.count("RCD_VERSION_STRING") == 25
win9x = read("BLD/WIN9X.BAT")
for src, dst, label in (
        ("RCDBUS98", "Win98\\RcdBus", "WDM Backend"),
        ("RCDBUS95", "Win95\\RcdBus", "WDM Backend"),
        ("RCDPRT", "Win98\\RcdPrt", "IOS Bridge"),
        ("RCDPRT95", "Win95\\RcdPrt", "IOS Bridge")):
    original = read("INF/" + src + ".INF")
    assert original.count("DeviceDesc=") == 1
    assert f'find /v "DeviceDesc=" <INF\\{src}.INF >%RCD_OUTPUT%\\{dst}.inf' in win9x
    assert f'echo DeviceDesc="RetroCD {label} %RCD_VERSION%">>%RCD_OUTPUT%\\{dst}.inf' in win9x
    result = "\n".join(line for line in original.splitlines() if "DeviceDesc=" not in line)
    result += f'\nDeviceDesc="RetroCD {label} {version}"\n'
    assert result.count("DeviceDesc=") == 1 and "%DeviceDesc%=" in result
    assert result.split("[Strings]")[1].endswith(f'{version}"\n')
pdr = read("PDR/PDR.BAT")
assert "echo DESCRIPTION 'RetroCD IOS Bridge %RCD_VERSION%'>>RCDVER.DEF" in pdr
assert 'find /v "VXD RCDPRT DYNAMIC" <RCDPRT.DEF >>RCDVER.DEF' in pdr
assert "RCDPRT_DDB @1" in read("PDR/RCDPRT.DEF")
for name in ("RCPRT.LNK", "RCPRT95.LNK"):
    assert "/DEF:RCDVER.DEF" in read("PDR/" + name)
for field in ("DeviceDesc", "DriverDesc"):
    for driver in ("WDM Backend", "IOS Bridge"):
        assert f'"{field}", "RetroCD {driver} 0.92"' in read("SETUP/UNINSTALL.C")
print("VERSION PASS: " + version + " (header, CLI, GUI, 25 localized captions, 4 INF outputs, PDR, legacy removal)")
