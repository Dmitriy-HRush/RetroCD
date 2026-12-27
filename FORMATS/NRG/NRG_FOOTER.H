#ifndef RCD_NRG_FOOTER_CORE_H
#define RCD_NRG_FOOTER_CORE_H
#define RCD_NRG_MAX_DIRECTORY (8UL*1024UL*1024UL)
/* tail points at the last 12 bytes. Returns 1=valid, 0=invalid,
 * -1=unsupported wide offset. No file I/O or runtime library calls. */
static int RcdNrgFooter(const unsigned char *tail,unsigned long imageBytes,
                         unsigned long *format,unsigned long *payload,
                         unsigned long *footerBytes)
{
    unsigned long dir,footerOffset;
    if(!tail || imageBytes<12UL || imageBytes>0x7FFFFFFFUL)return 0;
    if(tail[0]=='N' && tail[1]=='E' && tail[2]=='R' && tail[3]=='5'){
        *format=2;*footerBytes=12;
        if(tail[4] || tail[5] || tail[6] || tail[7] || (tail[8]&128))return -1;
    }else if(tail[4]=='N' && tail[5]=='E' && tail[6]=='R' && tail[7]=='O'){
        *format=1;*footerBytes=8;
    }else return 0;
    dir=((unsigned long)tail[8]<<24)|((unsigned long)tail[9]<<16)|
        ((unsigned long)tail[10]<<8)|tail[11];
    footerOffset=imageBytes-*footerBytes;
    if(dir>=footerOffset || footerOffset-dir>RCD_NRG_MAX_DIRECTORY)return 0;
    *payload=dir;return 1;
}
#endif
