# RetroCD Windows NT 4.0 backend

The current x86 NT4 backend is organized by function:

- `DRIVER/`: `RCDNT.C` (SCSI Port miniport with four boot-enumerated targets),
  `FILEWORK/RCDFILE.C` (file-backed media worker/export driver) and
  `CONTROL/RCDNTCTL.C` (privileged control device). `CONTROL_ABI.H`,
  `WORKER_MAILBOX.H`, `TIMING.H` and `AUDIO_BRIDGE.H` define the control and
  mailbox ABI, timing and audio support.
- `FORMATS/`: NT-specific adapters to the shared image-format readers.
- `SCSI/`: raw-read mapping, read results and shared NT4 SPT transport.
- `DRIVES/`: target pool, inventory, probing, drive-letter and persistence
  policy.
- `TESTS/`: source-level regression tests and test instructions. These files
  are not driver inputs and are not installed on end-user systems.

Public CLI and GUI code is shared with Win9x; the user-mode NT-specific
client lives in the repository-level `CONTROL/`. Shared image and sector
implementations remain in the repository-level `FORMATS/`, `GENERAL/` and
`SECTOR/` directories.

## Build and installation

Build from the repository root on an NT build host with VC5:

- `BUILD nt` — NT drivers and common applications.
- `BUILD gui` — GUI application.
- `BUILD all` — both targets, when both DDK environments are installed.

The NT4 Free build environment is initialized by the build stage. See
[BUILD.md](../BUILD.md) for toolchain requirements and output layout.
Install and uninstall with the common Setup utilities; restart NT4 after
installation. Replace all three SYS files as a matched set. Do not include
test executables or diagnostic drivers in an end-user installation package.

## Regression tests retained in the source tree

The test sources below are retained for developers and regression work.
They are separate from the production build and do not need to be installed
on a target system.

- [`TESTS/DRIVES/`](TESTS/DRIVES/README.md) — NT09 target-pool and drive
  management: pool policy, inventory/probing, startup, persistence, AutoRun,
  Audio CD defaults, GUI command handling, locale/menu behavior and
  multi-target runtime checks.
- `TESTS/FORMATS/` — image-format regression tests for CUE, multi-track,
  CCD, MDS, NRG, MDX and MDX subchannel handling.
- `TESTS/SCSI/` — SPT transport and SCSI/MMC coverage: raw-read mapping,
  read-result handling, bounds, modes, MSF/subchannel position, TOC,
  integrity checks and explicit-sense behavior.
- `TESTS/DPM/` — DPM timing/core behavior and ASPI mock/probe tests.
- [`TESTS/REGRESSION/`](TESTS/REGRESSION/README.md) — shared CLI contract
  tests and NT10 resource-lifetime/removal regression tests.

The former `TESTS/CORE/` collection contains historical NT05 bring-up and
import-capture tests. It is not part of the retained public regression set.
Development-only diagnostics and historical experiment material are also
not required by the public test package.

## Running the tests

### Portable host tests

From the repository root, the host runner is:

```sh
sh BUSNT/TESTS/REGRESSION/CHECK_HOST.sh
```

This runner is intended for a complete development checkout. In its current
form it also uses selected shared tests under the repository-level `TESTS/`
and `DIAG/` directories; it is therefore not a self-contained runner for a
standalone copy of `BUSNT/TESTS`. Do not interpret its result as validation
of the Windows driver or as proof that all runtime tests have passed.

### VC5 regression tests

With the VC5 environment active, run the CLI mock suite from
`BUSNT\TESTS\REGRESSION`:

```bat
CHECK_VC5.BAT
```

A successful run reports `NT10 VC5 MOCKS PASS` and creates
`NT10_OK.TXT`. This validates the listed user-mode mock tests; it does not
replace a production build with the NT4 DDK or tests on Windows.

Other test `.BAT` files should be run from their containing directory,
unless their header explicitly specifies another working directory.
`CAPTURE_NT05_IMPORTS.BAT`, if used for historical investigation, runs from
the repository root and is not part of the retained public test set.

### Runtime tests

Tests that access actual devices, drive letters, `DeviceIoControl`, ASPI,
or Windows-specific APIs require the corresponding Windows test environment.
Use an idle NT4/Win9x test VM, a snapshot and disposable media. Follow the
individual test's README and command-line instructions; substitute the
actual free drive letters and image paths. Never use a physical drive as a
test target and do not run destructive tests against a production system.

Test logs are written under `BUSNT/NTLOGS/` where the individual test
specifies that location. Runtime tests must be considered unverified until
they have been executed on the relevant Windows version and hardware or VM.

## Scope and limitations

The retained test set covers selected NT4 backend, media-format, SCSI/MMC,
DPM, drive-management and CLI regression paths. It is not a complete
automated compatibility certification for Windows 95/98/ME or NT4.

A passing host or mock suite does not establish that the miniport, worker,
Audio CD playback, drive-letter behavior, installation, or all supported
image formats work on every target system. Release validation still
requires the production build and the relevant real-Windows acceptance
checks.
