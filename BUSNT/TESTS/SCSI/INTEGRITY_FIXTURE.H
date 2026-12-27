/* Ordinary synthetic test disc. Unallocated sectors contain test patterns.
 * All addresses shared by generator and read-only SCSI regression. */
#ifndef RCD08_INTEGRITY_FIXTURE_H
#define RCD08_INTEGRITY_FIXTURE_H
#define RCD08_FIXTURE_SECTORS 128UL
#define RCD08_FIXTURE_GOOD 40UL
#define RCD08_FIXTURE_DATA 41UL
#define RCD08_FIXTURE_P 43UL
#define RCD08_FIXTURE_Q 45UL
#define RCD08_FIXTURE_EDC 47UL
#define RCD08_FIXTURE_LATE 56UL
#define RCD08_FIXTURE_STRIDE 2352UL
#endif
