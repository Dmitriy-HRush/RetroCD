#!/bin/sh
# Driver-free regression suite. Run from any directory in a full checkout.
set -eu
cd "$(dirname "$0")/../../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cc=${CC:-gcc}
count=0
run() {
    flags=$1
    src=$2
    shift 2
    name=$(basename "$src")
    # flags are intentionally split into compiler arguments.
    "$cc" $flags -x c "$src" "$@" -lm -o "$work/test"
    "$work/test"
    count=$((count+1))
    printf 'PASS %s\n' "$name"
}
for test in BUSNT/TESTS/REGRESSION/*TEST.C; do
    run "-std=c89 -pedantic-errors -Wall -Wextra -Werror" "$test"
done
run "-std=c89 -pedantic-errors -Wall -Wextra -Werror" TESTS/SHARED_HELPERS_TEST.C
for test in NT09_AUTORUN_MOCK_TEST NT09_CDA_DEFAULT_MOCK_TEST NT09_GUI_COMMAND_TEST \
    NT09_GUI_MOCK_TEST NT09_LOCALE_TEST NT09_MENU_MOCK_TEST NT09_MULTI_MOCK_TEST \
    NT09_PERSIST_TEST NT09_POOL_MOCK_TEST NT09_POOL_POLICY_TEST NT09_PROBE_TEST \
    NT09_STARTUP_TEST; do
    run "-std=c89" "BUSNT/TESTS/DRIVES/$test.C"
done
for test in EXPLICIT_SENSE_MOCK_TEST NT08F_CORE_TEST NT08G2_BOUNDS_TEST \
    NT08G3_MMC_TEST NT08_INTEGRITY_TEST NT08_MODE_TEST NT08_READ_RESULT_TEST \
    NT08_SUB_POSITION_TEST NT08_TOC_TEST; do
    case "$test" in NT08F_*) group=DPM ;; *) group=SCSI ;; esac
    run "-std=c89" "BUSNT/TESTS/$group/$test.C"
done
run "-std=c89" BUSNT/TESTS/FORMATS/NT06_MDX_SUB_TEST.C
run "-std=c99" DIAG/DPM_PHASE_SELFTEST.C
run "-std=c99" DIAG/DPM_READ_POLICY_TEST.C
run "-std=c99" TESTS/MDS_V1_EXTRAS_088.C
run "-std=c99" TESTS/MDX_2144_BATCH_086.c FORMATS/MDX/IMAGE.C
run "-std=c99" TESTS/MDX_AUDIO_DIAG_TEST.C
run "-std=c99" TESTS/MDX_AUDIO_MAP_TEST.C
run "-std=c99" TESTS/MDX_COMPARE_MATCH_TEST.C
run "-std=c99" TESTS/MDX_FLAT_BATCH_086.C FORMATS/MDX/IMAGE.C
run "-std=c99" TESTS/SUB96_TEST.C
printf 'NT10 HOST SUITE PASS (%s executables)\n' "$count"
