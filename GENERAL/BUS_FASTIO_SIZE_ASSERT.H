/* Unchanged 32-bit DT bridge size assertions. */
#ifndef RCD_GD3_FASTIO_SIZE_ASSERT_H
#define RCD_GD3_FASTIO_SIZE_ASSERT_H
typedef char RCD_STANDARD_FASTIO_MUST_BE_70[
    (sizeof(FAST_IO_DISPATCH) == 0x70) ? 1 : -1
];

typedef char RCD_EXTENDED_FASTIO_MUST_BE_74[
    (sizeof(RCD_FASTIO_BRIDGE) == 0x74) ? 1 : -1
];
#endif
