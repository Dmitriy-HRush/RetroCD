#ifndef RCD_MDXCMP_MATCH_H
#define RCD_MDXCMP_MATCH_H
#include <string.h>
#define RCD_MDXCMP_AUDIO_BYTES 2352U
#define RCD_MDXCMP_RADIUS 150
#define RCD_MDXCMP_BINS 301
#define RCD_MDXCMP_NONE 0
#define RCD_MDXCMP_UNIQUE 1
#define RCD_MDXCMP_AMBIGUOUS 2
#define RCD_MDXCMP_ZERO 3

/* Reference is a contiguous array of IMG frames, starting at refFirst.
 * Compare full PCM bytes, never SUB. Only exact unique matches vote.
 * Delta = reference IMG sector number minus descriptor MDX LBA.
 * Caller bounds positions to the nonnegative signed file-size range. */
static int RcdMdxCmpMatch(const unsigned char *audio,
                         const unsigned char *ref,unsigned refFirst,
                         unsigned refCount,unsigned lba,int *delta)
{
    unsigned i,j,found=0;
    int d;
    for(j=0;j<RCD_MDXCMP_AUDIO_BYTES && !audio[j];++j){}
    if(j==RCD_MDXCMP_AUDIO_BYTES)return RCD_MDXCMP_ZERO;
    for(i=0;i<refCount;++i){
        d=(int)(refFirst+i)-(int)lba;
        if(d < -RCD_MDXCMP_RADIUS || d > RCD_MDXCMP_RADIUS)continue;
        if(!memcmp(audio,ref+i*RCD_MDXCMP_AUDIO_BYTES,RCD_MDXCMP_AUDIO_BYTES)){
            if(found)return RCD_MDXCMP_AMBIGUOUS;
            found=1;*delta=d;
        }
    }
    return found?RCD_MDXCMP_UNIQUE:RCD_MDXCMP_NONE;
}
#endif
