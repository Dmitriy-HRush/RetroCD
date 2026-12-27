/* Portable C89 matching regression, no Windows or MDX file required. */
#include <stdio.h>
#include "../DIAG/MDXCMP_MATCH.H"
static unsigned char ref[320U*RCD_MDXCMP_AUDIO_BYTES],audio[RCD_MDXCMP_AUDIO_BYTES];
static unsigned checks,failures;
static void check(int ok,const char *s)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",s);}
}
int main(void)
{
    int d,k;
    memset(audio,0x55,sizeof(audio));
    memcpy(ref+140U*RCD_MDXCMP_AUDIO_BYTES,audio,sizeof(audio));
    k=RcdMdxCmpMatch(audio,ref,1000,320,1150,&d);
    check(k==RCD_MDXCMP_UNIQUE && d==-10,"negative delta");
    k=RcdMdxCmpMatch(audio,ref,1000,320,1140,&d);
    check(k==RCD_MDXCMP_UNIQUE && d==0,"zero delta");
    k=RcdMdxCmpMatch(audio,ref,1000,320,1130,&d);
    check(k==RCD_MDXCMP_UNIQUE && d==10,"positive delta");
    k=RcdMdxCmpMatch(audio,ref,1000,320,1291,&d);
    check(k==RCD_MDXCMP_NONE,"outside search");
    memcpy(ref+141U*RCD_MDXCMP_AUDIO_BYTES,audio,sizeof(audio));
    check(RcdMdxCmpMatch(audio,ref,1000,320,1150,&d)==RCD_MDXCMP_AMBIGUOUS,"duplicate");
    memset(audio,0,sizeof(audio));
    check(RcdMdxCmpMatch(audio,ref,1000,320,1150,&d)==RCD_MDXCMP_ZERO,"silence");
    printf("MDX compare matching checks=%u failures=%u\n",checks,failures);
    return failures?1:0;
}
