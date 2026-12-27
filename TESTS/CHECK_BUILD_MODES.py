"""Verify release/diag conditional compilation with GCC preprocessing only.

Legacy SDK/DDK headers are empty stand-ins: this checks local preprocessing,
not C type checking, native imports, linker behavior or driver binaries.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
checks = {
    'RETROCD.C': ('CmdMdxMeta(', 'CmdMdxMarks(', 'CmdSubMeta(', 'CmdSubScan(',
                  'CmdMdxCompare(', 'CmdQStatus(', 'CmdCcdPerf(', 'CmdCpuPerf(',
                  'CmdSciTrace(', 'CmdAudioLog(', 'CmdSubLog(', 'RCDWORK.LOG',
                  'SUB_SCAN.LOG', 'MDX_COMPARE.LOG', 'RcdWorkLogEnabled('),
    'AUDIO/CDDA_PLAYER.C': ('gWaveTracePath', 'RCD_NT_AUDIO_TRACE', 'static RCD_PLAYER_DIAG gpd;'),
    'BUS95/RCDBUS.C': ('gRcdAudioLogLock', 'gRcdSubTraceLock', 'RcdAudioLogCdb(',
                       'gRcdPdrTraceSnapshot', 'PRCD_PDR_TRACE_SNAPSHOT'),
    'BUS98/RCDBUS.C': ('gRcdAudioLogLock', 'gRcdSubTraceLock', 'gRcdReadTraceLock',
                       'gRcdPdrTraceSnapshot', 'PRCD_PDR_TRACE_SNAPSHOT',
                       'RcdReadTraceReset(', 'RcdReadTraceBegin(', 'RcdReadTraceComplete(',
                       'RcdCpuReadTsc(', 'RcdCpuHasTsc(', 'RcdCpuIsProfiledMap(',
                       'RcdCpuAddWords(', '->CpuProfileActive', '.CpuProfileActive'),
    'BUSNT/DRIVER/RCDNT.C': ('RcdFileQRecordAt(',),
    'BUSNT/DRIVER/FILEWORK/RCDFILE.C': ('QStats', 'QGeneration', 'QSync('),
    'BUSNT/DRIVER/CONTROL/RCDNTCTL.C': ('RcdFileQControlAt(',),
    'GUI/TRAY_APP.C': (), 'SETUP/INSTALL.C': (), 'SETUP/UNINSTALL.C': (),
}
with tempfile.TemporaryDirectory() as td:
    tree = Path(td)
    stubs = tree / 'stubs'
    stubs.mkdir()
    for path in root.rglob('*'):
        if path.suffix.lower() not in ('.c', '.h') or not path.is_file():
            continue
        data = path.read_bytes()
        # GCC on Unix does not interpret backslashes in include filenames.
        data = re.sub(rb'(?m)^([ \t]*#[ \t]*include[ \t]*")([^"\r\n]+)(")',
                      lambda m: m[1]+m[2].replace(b'\\', b'/')+m[3], data)
        for name in re.findall(rb'(?m)^[ \t]*#[ \t]*include[ \t]*<([^>\r\n]+)>', data):
            stub = stubs / name.decode('ascii')
            stub.parent.mkdir(parents=True, exist_ok=True)
            stub.touch()
        target = tree / path.relative_to(root)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)

    def preprocess(unit, *definitions):
        cmd = [os.environ.get('CC', 'gcc'), '-E', '-P', '-x', 'c', '-nostdinc',
               '-I', str(stubs), '-D_MSC_VER=1100', '-D_WIN32', '-D_M_IX86=400']
        cmd += ['-D'+d for d in definitions]
        return subprocess.check_output(cmd+[str(tree/unit)]).decode('latin1')

    for unit, names in checks.items():
        release = preprocess(unit, 'RCD_RELEASE_BUILD=1')
        diag = preprocess(unit, 'RCD_RELEASE_BUILD=0')
        assert release == preprocess(unit), (unit, 'default not release')
        for name in names:
            assert name not in release and name in diag, (unit, name)
        if unit in ('BUS95/RCDBUS.C', 'BUS98/RCDBUS.C'):
            # The matched PDR publishes zero at +34, but its reserved
            # slot, public IOCTL numbers and the historical diag ABI stay.
            for code in (release, diag):
                abi = re.search(r'typedef struct _RCD_DT_INTERFACE \{(.*?)\}', code, re.S)
                assert abi, unit
                fields = re.findall(r'\b(?:ULONG|PVOID)\s+(\w+)\s*;', abi[1])
                assert fields == [
                    'InFlags', 'UnitCount', 'PdrCallback08', 'PdrCallback0C',
                    'PdrCallback10', 'PdrCallback14' if unit.startswith('BUS95') else 'Reserved14',
                    'PdrCallback18' if unit.startswith('BUS95') else 'Reserved18',
                    'ScsiDispatch', 'Callback20', 'Callback24', 'Reserved28',
                    'Reserved2C', 'Reserved30', 'Callback34', 'Callback38',
                    'Callback3C', 'Callback40', 'BackendGlobal44'], unit
            assert 'RCD_PDR_TRACE_LOG' in diag and 'RCD_PDR_TRACE_LOG' not in release
        if not names:
            assert release == diag, (unit, 'shared application differs')
        if unit.endswith('RCDFILE.C'):
            # Keep exported entry points/ordinals; release stubs remain callable.
            for name in ('RcdFileQRecordAt(', 'RcdFileQControlAt('):
                assert name in release and name in diag
        if unit == 'RETROCD.C':
            opt = preprocess(unit, 'RCD_RELEASE_BUILD=0', 'RCD_WORKLOG_DEFAULT=1')
            for name in ('static int RcdWorkLogEnabled(', 'static void RcdWorkEvent(',
                         'static void RcdWorkEventIo('):
                assert name in diag and name in opt, name
            assert 'enabled=1 ? 1 : 0' in opt
            assert release == preprocess(unit, 'RCD_RELEASE_BUILD=1', 'RCD_WORKLOG_DEFAULT=1')
        print('MODE PASS', unit)

# Verify actual DDK configuration declarations, not just RCD_RELEASE.H.
for directory in ('BUS95', 'BUS98', 'BUSNT/DRIVER', 'BUSNT/DRIVER/FILEWORK', 'BUSNT/DRIVER/CONTROL'):
    text = (root/directory/'SOURCES').read_text('ascii')
    assert '!IF "$(RCD_DIAG_BUILD)" == "1"\nC_DEFINES=-DRCD_RELEASE_BUILD=0\n!ELSE\nC_DEFINES=-DRCD_RELEASE_BUILD=1\n!ENDIF' in text
apps = (root/'BLD/APPS.BAT').read_text('ascii')
assert 'set RCD_USER_DEFINES=/DRCD_RELEASE_BUILD=1' in apps
assert apps.count(' %RCD_USER_DEFINES% /IC:') == 2
assert 'copy /b %RCD_OUTPUT%\\RetroCD.exe %RCD_OUTPUT%\\RetroCD_diag.exe' in apps
for name in ('RCDPRT.ASM', 'RCDPRT95.ASM'):
    text = (root/'PDR'/name).read_text('latin1')
    assert 'RCD_PDR_TRACE_HOTPATH' not in text and 'call RCD_Trace' not in text
    assert not re.search(r'\bRCD_PdrCb(?:08|0C|10)\b', text, re.I)
    for slot, callback in (
            ('08', 'RCD_MediaNotify'), ('0C', 'RCD_GetTargetLetter'),
            ('10', 'RCD_FileOpen'), ('14', 'RCD_FileRead'),
            ('18', 'RCD_FileClose'), ('28', 'RCD_AsyncReset'),
            ('2C', 'RCD_AsyncNotify')):
        assert f'[RCD_Interface+{slot}H], OFFSET32 {callback}' in text
    table = text.split('RCD_Interface:', 1)[1].split('RCD_EmptyUnicode:', 1)[0]
    slots = re.findall(r'^\s*DD\s+([^;\r\n]+)', table, re.M)
    assert len(slots) == 18 and slots[13].strip() == '0', name
    assert '[RCD_Interface+34H], 0' in text
    for slot, callback in (('38', 'RCD_RemoveTarget'), ('3C', 'RCD_AddTarget')):
        value = '0' if name == 'RCDPRT95.ASM' else 'OFFSET32 ' + callback
        assert f'[RCD_Interface+{slot}H], {value}' in text
print('BUILD MODES PASS (10 translation units; three configurations; worklog override; five DDK declarations)')
