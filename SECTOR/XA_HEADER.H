/* Existing Win9x XA mount-header checks, shared with NT cooked reads.
 * Caller provides at least 24 raw bytes. No I/O or integrity tables.
 * Return 0 for invalid XA header, 1 for Form 1, 2 for Form 2. */
#ifndef RCD_SECTOR_XA_HEADER_H
#define RCD_SECTOR_XA_HEADER_H
static int RcdXaHeaderForm(const unsigned char *raw)
{
    if(raw[15]!=2 || raw[16]!=raw[20] || raw[17]!=raw[21] ||
       raw[18]!=raw[22] || raw[19]!=raw[23])return 0;
    return (raw[18]&0x20U)?2:1;
}
#endif
