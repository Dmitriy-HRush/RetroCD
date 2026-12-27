# NT4 target pool regression tests

The live backend always has four boot-enumerated SCSI targets, with visible
drive letters managed through the shared RetroCD CLI and the NT pool
backend. A hidden target is not a physically unplugged device. New drives
default to AutoRun OFF; GUI can restore explicitly saved letters empty
after reboot. Busy-media/identity checks and bounded close/removal retry
are retained. Do not assign letters through old experimental tools.

## Runtime test (optional)

In a VC5 prompt from `BUSNT\TESTS\DRIVES`:

```bat
BUILD_NT09_MULTI_TEST.BAT
```

Use a test VM with four added empty RetroCD drives and two valid ISO
images; substitute the actual free letters and paths. Example for the
first two targets:

```bat
NT09_MULTI_TEST E: D:\image1.iso F: D:\image2.iso --wait-mount
```

Follow its stage prompts, using a second console for RetroCD mount and
unmount. For targets 2 and 3 use `--upper` and their letters. Check
`DIR` on both drives after independent mounts/unmounts.

`CHECK_NT09_PROBE.BAT` checks the pure probe/inventory/persistence policy.
The portable NT10 host runner also executes the NT09 policy, mocked GUI,
AutoRun, startup and pool close/retry tests.
