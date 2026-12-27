/* C89 test fixture generator; creates new files only, no device access.
 * Minimal ISO9660 volume with empty root, valid path tables, and test
 * sectors outside the allocated filesystem metadata. */
#include <stdio.h>
#include <string.h>
#include "INTEGRITY_FIXTURE.H"
#include "../../../SECTOR/CD_INTEGRITY.H"
static unsigned char raw[2352],inverse[256];
#include "INTEGRITY_REFERENCE.H"
static void Be32(unsigned char *p,unsigned long v)
{
    unsigned i;
    for(i=0;i<4;++i)p[i]=(unsigned char)(v>>(24-8*i));
}
static void Both32(unsigned char *p,unsigned long v)
{
    Put32(p,v);Be32(p+4,v);
}
static void Both16(unsigned char *p,unsigned v)
{
    p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);
    p[2]=p[1];p[3]=p[0];
}
static unsigned char Bcd(unsigned long n)
{
    return (unsigned char)(((n/10)<<4)|(n%10));
}
static void Dir(unsigned char *p,unsigned id)
{
    memset(p,0,34);p[0]=34;
    Both32(p+2,20);Both32(p+10,2048);
    p[18]=126;p[19]=12;p[20]=18;p[25]=2;
    Both16(p+28,1);p[32]=1;p[33]=(unsigned char)id;
}
static void TextField(unsigned char *p,unsigned n,const char *s)
{
    unsigned len=(unsigned)strlen(s);
    memset(p,' ',n);if(len>n)len=n;memcpy(p,s,len);
}
static void Payload(unsigned char *p,unsigned long lba)
{
    unsigned i;
    memset(p,0,2048);
    if(lba==16){
        p[0]=1;memcpy(p+1,"CD001",5);p[6]=1;
        TextField(p+8,32,"RETROCD");TextField(p+40,32,"NT08_INTEGRITY");
        Both32(p+80,RCD08_FIXTURE_SECTORS);
        Both16(p+120,1);Both16(p+124,1);Both16(p+128,2048);
        Both32(p+132,10);Put32(p+140,18);Be32(p+148,19);
        Dir(p+156,0);
        TextField(p+190,128,"");TextField(p+318,128,"");
        TextField(p+446,128,"");TextField(p+574,128,"RETROCD TEST");
        TextField(p+702,37,"");TextField(p+739,37,"");TextField(p+776,37,"");
        for(i=813;i<=864;i+=17)memcpy(p+i,"0000000000000000",16);
        memcpy(p+813,"2026121800000000",16);p[881]=1;
    }else if(lba==17){
        p[0]=255;memcpy(p+1,"CD001",5);p[6]=1;
    }else if(lba==18 || lba==19){
        p[0]=1;
        if(lba==18){Put32(p+2,20);p[6]=1;}
        else{Be32(p+2,20);p[7]=1;}
    }else if(lba==20){
        Dir(p,0);Dir(p+34,1);
    }else if(lba>=40 && lba<80){
        for(i=0;i<2048;++i)p[i]=(unsigned char)(lba*29UL+i*73UL+(i>>3));
        memcpy(p,"NT08 ordinary integrity fixture",30);Put32(p+32,lba);
    }
}
static int Build(unsigned long lba,int damaged)
{
    unsigned long msf=lba+150;
    int light=RCD_CD_GOOD,full=RCD_CD_GOOD;
    memset(raw,0,sizeof(raw));memset(raw+1,255,10);
    raw[12]=Bcd(msf/(60*75));raw[13]=Bcd((msf/75)%60);
    raw[14]=Bcd(msf%75);raw[15]=1;
    Payload(raw+16,lba);RefSeal(0);
    if(damaged){
        if(lba==RCD08_FIXTURE_DATA || lba==RCD08_FIXTURE_LATE){
            raw[16+997]^=1;light=full=RCD_CD_BAD_EDC;
        }else if(lba==RCD08_FIXTURE_EDC){
            raw[2064]^=1;light=full=RCD_CD_BAD_EDC;
        }else if(lba==RCD08_FIXTURE_P){
            raw[2076]^=1;full=RCD_CD_BAD_ECC;
        }else if(lba==RCD08_FIXTURE_Q){
            raw[2351]^=1;full=RCD_CD_BAD_ECC;
        }
    }
    return RcdCdCheckRaw2352Edc(raw,0)==light && RcdCdCheckRaw2352(raw,0)==full;
}
static int Exists(const char *path)
{
    FILE *f=fopen(path,"rb");if(!f)return 0;fclose(f);return 1;
}
static int Make(const char *bin,const char *cue,int damaged)
{
    FILE *f;
    unsigned long i;
    int ok=1;
    f=fopen(bin,"wb");if(!f)return 0;
    for(i=0;i<RCD08_FIXTURE_SECTORS;++i)
        if(!Build(i,damaged) || fwrite(raw,1,sizeof(raw),f)!=sizeof(raw)){ok=0;break;}
    if(fclose(f))ok=0;
    if(!ok){remove(bin);return 0;}
    f=fopen(cue,"wt");if(!f){remove(bin);return 0;}
    ok=fprintf(f,"FILE \"%s\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n",bin)>0;
    if(fclose(f))ok=0;
    if(!ok){remove(bin);remove(cue);}
    return ok;
}
int main(void)
{
    if(Exists("NT08_OK.BIN") || Exists("NT08_OK.CUE") ||
       Exists("NT08_BAD.BIN") || Exists("NT08_BAD.CUE")){
        puts("Refusing to overwrite fixture files; use a new empty directory.");return 2;
    }
    RefInit();
    if(!Make("NT08_OK.BIN","NT08_OK.CUE",0)){
        puts("NT08 FIXTURE FAIL");return 1;
    }
    if(!Make("NT08_BAD.BIN","NT08_BAD.CUE",1)){
        remove("NT08_OK.BIN");remove("NT08_OK.CUE");
        puts("NT08 FIXTURE FAIL");return 1;
    }
    puts("NT08 FIXTURE PASS: NT08_OK.CUE and NT08_BAD.CUE (128 sectors each).");
    return 0;
}
