# Building RetroCD

RetroCD targets **Windows 95 / 98 / ME and NT 4.0 (x86)**. Build from the repository root with the legacy Microsoft DDK tools and VC5 (not MSBuild or CMake). The kernel toolchains are separate; the applications are shared.

## Commands

From `C:\RETROCD` (the repository root), run one of these commands:

| Command | Output |
| --- | --- |
| `BUILD all` | All three platform driver packages, common EXEs, GUI and docs |
| `BUILD 98` | Windows 95/98/ME drivers, common EXEs and docs |
| `BUILD nt` | Windows NT4 drivers, common EXEs and docs |
| `BUILD gui` | Tray GUI only |
| `BUILD diag` | Diagnostic CLI, setup EXEs and diagnostic drivers in `OUT\Diag` |

`BUILD` without arguments shows this list; uppercase arguments are also
accepted. `BUILD.BAT` is the only public build script. If the DDK's own
`BUILD.EXE` is selected instead, explicitly use `BUILD.BAT all` (or the
desired argument). The helpers in `BLD\` are internal implementation stages,
not additional commands. Wait for `BUILD OK` before using the output.

## Requirements

- **VC5 / Developer Studio:** `C:\PROGRA~1\DEVSTU~1\VC` with its standard
  include, lib and bin directories.
- **Win98 DDK:** `C:\98DDK`, required for `BUILD 98` and `BUILD all`.
  Its `INC\WIN98` Win32 headers are also required for common EXEs in
  `BUILD nt` and `BUILD diag`, even when not building Win9x drivers.
- **NT4 DDK:** `C:\NT4DDK` including `BIN\SETENV.BAT` and the original
  `SRC\STORAGE\INC` storage headers. Required by `BUILD nt` and
  `BUILD all`. The script initializes the x86 Free environment itself.
- **MASM:** Required for Win9x PDR drivers. `PDR\PDR.BAT` looks in known
  tool directories. Optionally set `ML_EXE` to an absolute short path.

On Windows 95/98/ME, start `COMMAND.COM /E:4096` with VC5 on PATH
and run `BUILD 98`, `BUILD gui` or `BUILD diag`. On an NT build host,
each toolchain stage runs in a separate CMD process, with VC5 paths reset
before the appropriate DDK setup. The previous toolchain environment is
not carried between the stages.

`BUILD all` requires a Windows NT build host with both DDKs installed.
Alternatively use `BUILD 98` and `BUILD nt` in the respective VMs with
the same checkout, then `BUILD gui`; combine the matching platform
directories. Each partial build preserves the other platform's output.
Do not use a partial or mixed-version package after a failed build.

`BUILD diag` builds Win9x diagnostic drivers on a Win9x host, or NT4
diagnostic drivers on an NT host (and Win9x diagnostics if the full 98DDK
is also installed there). Only `OUT\Diag` is modified. Its diagnostic
`RetroCD.exe` also has the familiar `RetroCD_diag.exe` alias; the
standard filename lets the accompanying Install.exe use it. It is not
a retail distribution. For release builds, use `all`, `98` or `nt`.

Both driver DDK configurations and the two CLI/player compilation units
select `RCD_RELEASE_BUILD` explicitly (1 for release, 0 for diag).
The DDK stages request clean builds (`-c` / `-ceZ`) each time; they do not
reuse an incremental build when switching modes. PDR, Setup and GUI are
shared implementations, not separate tracing builds. The GUI is not rebuilt
by `BUILD diag`. Offline image inspections and Q/CPU/SCSI diagnostics are
available only in the appropriate diagnostic CLI/backend. The GUI temporary
command-result file and retained failure reports are intentional, not tracing.

To validate a completed package copied to a modern host, use (substitute
`--platform nt` or `--platform 98` for a single-family output; omit `--gui`
if not built):

```sh
python TESTS/CHECK_PACKAGE.py OUT --platform all --gui
python TESTS/CHECK_PACKAGE.py OUT/Diag --platform all --diag
```

This checks the exact file list and diagnostic CLI alias; it rejects extras
without deleting anything. Copy/package only the selected directory; do not
include `OUT/Diag` in a retail archive. For a `BUILD diag` run on NT without
98DDK kernel tools, use `--platform nt`. Retained older platform files will
be reported as extras in a single-family check. Native PE imports still
require DUMPBIN on the VC5 host; see [R04 audit](TESTS/BUILD_MODE_AUDIT.md).


## Build output

```text
OUT\
  RetroCD.exe
  Install.exe
  Uninstall.exe
  RetroCDGui.exe
  Readme_en.txt
  Readme_ru.txt
  LICENSE
  THIRD_PARTY_NOTICES.md
  Win95\   RcdBus.sys, RcdPrt.pdr, INF files
  Win98\   RcdBus.sys, RcdPrt.pdr, INF files (Windows 98/ME)
  WinNT\   rcdfile.sys, rcdnt.sys, rcdntctl.sys (Windows NT 4.0)
  Diag\    Optional separate diagnostic package
```

The generated `OUT/` directory is excluded from Git. Win9x compiles the
two bus drivers separately and patches the PDR variants; NT4 builds the
file-worker export driver first, the miniport next, and the control
driver last. The common application stage runs once per command.
Build flags and the driver ABI are unchanged.

## Source layout

- `BUSNT\DRIVER\` — NT4 miniport, file worker and control driver; `BUSNT\FORMATS\`, `BUSNT\SCSI\` and `BUSNT\DRIVES\` hold NT-specific runtime helpers; `BUSNT\TESTS\` holds standalone tests (see [BUSNT/README.md](BUSNT/README.md)).
- `GUI\` — tray interface sources and linker response file.
- `AUDIO\` — user-mode CD-DA player (`CDDA_PLAYER.C/.H`), MCI default drive policy and audio-worker polling priority.
- `AUDIO\CDDA_PLAYER.C` still builds to the original `RCDPLAYER.OBJ`; DirectSound behavior and linker inputs are unchanged.
- `SECTOR\` — shared CD sector integrity, EDC/ECC, SUB and READ CD MSF helpers; Win95/98 bus drivers include these headers directly.
- `CONTROL\` — Win9x Configuration Manager bridge and AutoRun registry/drive-selection policies.
- `DIAG\` — existing optional bus/PDR trace and Q-status headers; release diagnostic policy is unchanged.
- `SETUP\` — installer/uninstaller sources and their private Win95 headers.
- `FORMATS\CCD\`, `NRG\`, `MDS\` and `MDX\` — disc-image readers and related format-specific headers; `GENERAL\` keeps shared driver code.
- Format `.C` files are still included by the existing translation units; no extra objects or libraries are added to `BUILD.BAT`.
- `BUILD.BAT` is the only public build entry point; `BLD\` holds private stages.
- Compiled applications stay together in `OUT\`; `Win95`, `Win98` and `WinNT` contain the platform drivers.

## Optional GUI

Run `BUILD gui` from the same source directory with the VC5.0 tools available. This builds `OUT\RetroCDGui.exe` separately from the drivers. It uses the same `CL.EXE` and `LINK.EXE` as the other utilities. `GUI/TRAYRES.OBJ` supplies the executable icon and About animation as prebuilt Win32 resources.

Run `RetroCDGui.exe` from `OUT` alongside `RetroCD.exe`, `Install.exe` and `Uninstall.exe`. Click the RetroCD icon in the notification area to add a drive by letter. Each drive's submenu lets you mount or unmount an image, open the disc, change AutoRun for that drive letter, or remove the drive.

Install the driver with `Install.exe` before starting the tray. **About RetroCD** shows the GUI version and the version of the companion `RetroCD.exe`.

The drive menu shows the image extension after the volume label. The tray icon spins during disc reads or CD Audio playback.

The tray follows the Windows language by default. Use the **Language** menu to override it for your Windows user account. Available translations depend on the Windows ANSI code page. To add a language, use the keys in `GUI\TRAY_TEXT_EN.H` and register the new catalog in `GUI\TRAY_LOCALE.H`. Missing translations use the English text.

**Use for CD Audio** selects the single Windows CD Audio drive. Set **Remove on Startup** to **Off** to restore that drive letter when Windows starts. RetroCD starts automatically while at least one drive is saved, and restores the drive with no image mounted. Keep the RetroCD folder on a hard drive.

Windows 95 installation and live drive changes use the native CONFIGMG interface; no private SetupAPI or ConfigMgr DLLs are required.

---

## Кратко по-русски

Из корня `C:\RETROCD`:

- `BUILD all` — все драйверы, общие EXE и GUI (NT с обоими DDK).
- `BUILD 98` — Windows 95/98/ME и общие EXE.
- `BUILD nt` — Windows NT4 и общие EXE.
- `BUILD gui` — только RetroCDGui.exe.
- `BUILD diag` — диагностический комплект в `OUT\Diag`.

Без аргументов выводится справка. На Windows 95/98/ME используйте
`COMMAND.COM /E:4096` и настройте PATH к VC5. Для полного комплекта
на NT установите NT4 DDK в `C:\NT4DDK`, 98DDK в `C:\98DDK`; каждая
среда сборки на NT настраивается в отдельном процессе. Для общего
RetroCD.exe и установщиков нужны Win32-заголовки 98DDK. GUI не требует DDK.

`BUILD diag` на Win9x собирает диагностические драйверы 95/98/ME,
на NT — диагностические NT4 и драйверы 95/98/ME, если установлен 98DDK.
Обычный комплект в `OUT` при этом не меняется. Результат сборки
используйте только после строки **BUILD OK**.

При необходимости настройки MASM задайте `SET ML_EXE=C:\путь\ML.EXE`
(короткий путь без пробелов). Используйте общие Install.exe и Uninstall.exe,
все три SYS для NT4 заменяйте комплектом.

## Product version

Change only `set RCD_VERSION=1.00` in BUILD.BAT for a new release.
Every public build mode regenerates GENERAL/RCD_VERSION.H (the checked-in
copy supports source browsing and host tests). BUILD 98 also generates the
packaged INF descriptions and PDR linker definition from their source
templates. The source INF files are not installation packages. The version
is display text; driver ABI, service keys, hardware IDs and VxD version
fields remain unchanged. After a version change, rebuild all outputs and
commit the regenerated header. No version-generator executable is needed.
