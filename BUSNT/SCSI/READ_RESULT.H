/* NT08e.2b: portable completion metadata checks. No OS dependencies. */
#ifndef RCD08_READ_RESULT_H
#define RCD08_READ_RESULT_H
#define RCD08_FAILURE_NONE 0UL
#define RCD08_FAILURE_MEDIUM 1UL
#define RCD08_MEDIA_STATUS 0xC000003FUL /* STATUS_CRC_ERROR */
static int Rcd08ResultMatches(unsigned long id,unsigned long generation,
                              unsigned long resultId,unsigned long resultGeneration,
                              unsigned long workerIrql)
{
    return id==resultId && generation==resultGeneration && workerIrql==0;
}
/* Caller must also check request identity and DATA read operation. */
static int Rcd08MediumResultValid(unsigned long kind,unsigned long status,
                                  unsigned long bytes,unsigned long failedLba,
                                  unsigned long first,unsigned long length,
                                  unsigned long unit)
{
    return kind==RCD08_FAILURE_MEDIUM && status==RCD08_MEDIA_STATUS &&
           bytes==0 && (unit==2048UL || unit==2352UL) &&
           length!=0 && length%unit==0 &&
           failedLba>=first && failedLba-first<length/unit;
}
#endif
