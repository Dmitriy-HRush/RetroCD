/* C89 generator for a deterministic 128-sector MODE2 XA Form 1 CD. */
#include <stdio.h>
#include <string.h>
#include "../../../SECTOR/CD_INTEGRITY.H"
static unsigned char raw[2352],inverse[256];
#include "INTEGRITY_REFERENCE.H"
#define XA1_SECTORS 128UL
static void Be32(unsigned char *p,unsigned long v)
{ unsigned i;for(i=0;i<4;++i)p[i]=(unsigned char)(v>>(24-8*i)); }
static void Both32(unsigned char *p,unsigned long v)
{ Put32(p,v);Be32(p+4,v); }
static void Both16(unsigned char *p,unsigned v)
{ p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);p[2]=p[1];p[3]=p[0]; }
static unsigned char Bcd(unsigned long n)
{ return (unsigned char)(((n/10)<<4)|(n%10)); }
static void Field(unsigned char *p,unsigned n,const char *s)
{ unsigned z=(unsigned)strlen(s);memset(p,' ',n);if(z>n)z=n;memcpy(p,s,z); }
static void Dir(unsigned char *p,unsigned id)
{
    memset(p,0,34);p[0]=34;Both32(p+2,20);Both32(p+10,2048);
    p[18]=126;p[19]=12;p[20]=20;p[25]=2;Both16(p+28,1);
    p[32]=1;p[33]=(unsigned char)id;
}
static void Payload(unsigned char *p,unsigned long lba)
{
    unsigned i;memset(p,0,2048);
    if(lba==16){
        p[0]=1;memcpy(p+1,"CD001",5);p[6]=1;
        Field(p+8,32,"RETROCD");Field(p+40,32,"NT08_XA_FORM1");
        Both32(p+80,XA1_SECTORS);Both16(p+120,1);Both16(p+124,1);
        Both16(p+128,2048);Both32(p+132,10);Put32(p+140,18);Be32(p+148,19);
        Dir(p+156,0);for(i=190;i<=574;i+=128)Field(p+i,128,"RETROCD TEST");
        for(i=702;i<=776;i+=37)Field(p+i,37,"");
        for(i=813;i<=864;i+=17)memcpy(p+i,"0000000000000000",16);
        memcpy(p+813,"2026122000000000",16);p[881]=1;
    }else if(lba==17){p[0]=255;memcpy(p+1,"CD001",5);p[6]=1;}
    else if(lba==18 || lba==19){p[0]=1;if(lba==18){Put32(p+2,20);p[6]=1;}
        else{Be32(p+2,20);p[7]=1;}}
    else if(lba==20){Dir(p,0);Dir(p+34,1);}
    else if(lba>=40){
        for(i=0;i<2048;++i)p[i]=(unsigned char)(lba*31UL+i*67UL+(i>>2));
        memcpy(p,"NT08 XA FORM1 FIXTURE",21);Put32(p+32,lba);
    }
}
static int Build(unsigned long lba)
{
    unsigned long msf=lba+150;
    memset(raw,0,sizeof(raw));memset(raw+1,255,10);
    raw[12]=Bcd(msf/(60*75));raw[13]=Bcd((msf/75)%60);raw[14]=Bcd(msf%75);
    raw[15]=2;raw[18]=8;raw[22]=8; /* duplicated XA DATA/Form 1 subheader */
    Payload(raw+24,lba);RefSeal(1);
    return RcdCdCheckRaw2352Edc(raw,1)==RCD_CD_GOOD &&
           RcdCdCheckRaw2352(raw,1)==RCD_CD_GOOD;
}
static int Exists(const char *p)
{ FILE *f=fopen(p,"rb");if(!f)return 0;fclose(f);return 1; }
int main(void)
{
    FILE *f;unsigned long i;int ok=1;
    if(Exists("NT08_XA1.BIN") || Exists("NT08_XA1.CUE")){
        puts("Refusing to overwrite NT08_XA1 fixture files.");return 2;
    }
    RefInit();f=fopen("NT08_XA1.BIN","wb");if(!f)return 1;
    for(i=0;i<XA1_SECTORS;++i)
        if(!Build(i) || fwrite(raw,1,sizeof(raw),f)!=sizeof(raw)){ok=0;break;}
    if(fclose(f))ok=0;
    if(!ok){remove("NT08_XA1.BIN");puts("NT08 XA1 FIXTURE FAIL");return 1;}
    f=fopen("NT08_XA1.CUE","wt");if(!f){remove("NT08_XA1.BIN");return 1;}
    ok=fprintf(f,"FILE \"NT08_XA1.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")>0;
    if(fclose(f))ok=0;
    if(!ok){remove("NT08_XA1.BIN");remove("NT08_XA1.CUE");return 1;}
    puts("NT08 XA1 FIXTURE PASS: NT08_XA1.CUE / NT08_XA1.BIN");return 0;
}
