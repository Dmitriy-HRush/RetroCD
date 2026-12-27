/* Standalone test of the ACTUAL driver policy in GENERAL.
 * Not linked into either Win9x driver or the release CLI.
 * cc -std=c89 -Wall -Wextra -pedantic DIAG/DPM_READ_POLICY_TEST.C -o dpm-policy
 */
#include <stdio.h>
typedef unsigned int ULONG;
typedef int BOOLEAN;
#define TRUE 1
#define FALSE 0
/* Only the fields accessed by the shared policy are needed by this test. */
typedef struct _RCD_UNIT_STATE {
    ULONG SectorCount, DpmReadLastEndLba, DpmReadLinearStreak;
    BOOLEAN DpmEnabled, DpmReadSeen;
} RCD_UNIT_STATE, *PRCD_UNIT_STATE;
#include "../GENERAL/DPM_READ_POLICY.H"

int main(void)
{
    RCD_UNIT_STATE u={1000000UL,0,0,TRUE,FALSE};
    int i;
    ULONG seeks[7]={327952UL,327930UL,327908UL,327886UL,
                    327864UL,327842UL,327820UL};
    for(i=0;i<7;i++)
        if(!RcdDpmReadNeedsTiming(&u,seeks[i],1)) return 1;
    if(!RcdDpmReadNeedsTiming(&u,327820UL,1)) return 2;
    for(i=0;i<1024;i++)
        if(RcdDpmReadNeedsTiming(&u,5000UL+(ULONG)i,1)!=(i<4))
            return 3;
    if(!RcdDpmReadNeedsTiming(&u,300000UL,1)) return 4;
    if(RcdDpmReadNeedsTiming(&u,20000UL,16)) return 5;
    if(RcdDpmReadNeedsTiming(&u,20016UL,1)) return 6;
    u.DpmEnabled=FALSE;
    if(RcdDpmReadNeedsTiming(&u,100UL,1)) return 7;
    puts("DPM streaming policy: OK");
    return 0;
}
