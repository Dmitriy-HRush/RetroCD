# NT regression tests

`CHECK_HOST.sh` is a driver-free host regression suite. Run it from any directory in a full source checkout:

```sh
sh BUSNT/TESTS/REGRESSION/CHECK_HOST.sh
```

The runner compiles the NT10 CLI/mock tests, NT09 drive-pool and GUI policy tests, selected NT08 SCSI/DPM tests, the NT06 MDX subchannel test, and shared format/audio/SUB96 tests. It requires the production source tree at the repository root.

The previously recorded development baseline was 34/34 executables passed with GCC 14.2.0. This is a historical result, not a claim that the packaging script re-ran the suite.

For the VC5 mock suite, open a Visual C++ 5 command prompt and run `CHECK_VC5.BAT` from this directory. For real-device checks, use an NT4 SP6 or Win9x VM with snapshots and follow the acceptance sequence documented in the development test plan. Host mocks do not replace VC5/DDK compilation or Windows runtime testing.