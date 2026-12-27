/* Host C89 test of the actual production command grammar. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "../../../GENERAL/CLI_COMMAND.H"

typedef struct {
    char *v[5];
    int result, command;
    unsigned long letter;
    const char *image, *action;
} CASE;

static CASE cases[] = {
    {{0},RCD_CLI_SYNTAX,RCD_CLI_UNKNOWN,RCD_CLI_AUTO,0,0},
    {{"-h"},RCD_CLI_OK,RCD_CLI_HELP,RCD_CLI_AUTO,0,0},
    {{"HeLp"},RCD_CLI_OK,RCD_CLI_HELP,RCD_CLI_AUTO,0,0},
    {{"help","E:"},RCD_CLI_SYNTAX,RCD_CLI_HELP,RCD_CLI_AUTO,0,0},
    {{"status"},RCD_CLI_OK,RCD_CLI_STATUS,RCD_CLI_AUTO,0,0},
    {{"status","E:"},RCD_CLI_SYNTAX,RCD_CLI_STATUS,RCD_CLI_AUTO,0,0},
    {{"audiocd","E:"},RCD_CLI_OK,RCD_CLI_AUDIOCD,4,0,0},
    {{"AUDIOCD","z"},RCD_CLI_OK,RCD_CLI_AUDIOCD,25,0,0},
    {{"audiocd","status"},RCD_CLI_OK,RCD_CLI_AUDIOCD,RCD_CLI_AUTO,0,"status"},
    {{"audiocd","C:"},RCD_CLI_DRIVE,RCD_CLI_AUDIOCD,RCD_CLI_AUTO,0,0},
    {{"audiocd"},RCD_CLI_SYNTAX,RCD_CLI_AUDIOCD,RCD_CLI_AUTO,0,0},
    {{"audiocd","E:","extra"},RCD_CLI_SYNTAX,RCD_CLI_AUDIOCD,RCD_CLI_AUTO,0,0},
    {{"audiocd","unknown"},RCD_CLI_DRIVE,RCD_CLI_AUDIOCD,RCD_CLI_AUTO,0,0},
    {{"ADD"},RCD_CLI_OK,RCD_CLI_ADD,RCD_CLI_AUTO,0,0},
    {{"-a","e:"},RCD_CLI_OK,RCD_CLI_ADD,4,0,0},
    {{"add","Z"},RCD_CLI_OK,RCD_CLI_ADD,25,0,0},
    {{"add","D:"},RCD_CLI_DRIVE,RCD_CLI_ADD,RCD_CLI_AUTO,0,0},
    {{"add","E:x"},RCD_CLI_DRIVE,RCD_CLI_ADD,RCD_CLI_AUTO,0,0},
    {{"add",""},RCD_CLI_DRIVE,RCD_CLI_ADD,RCD_CLI_AUTO,0,0},
    {{"add","F:","G:"},RCD_CLI_SYNTAX,RCD_CLI_ADD,RCD_CLI_AUTO,0,0},
    {{"remove"},RCD_CLI_OK,RCD_CLI_REMOVE,RCD_CLI_AUTO,0,0},
    {{"-r","G"},RCD_CLI_OK,RCD_CLI_REMOVE,6,0,0},
    {{"-r","?"},RCD_CLI_DRIVE,RCD_CLI_REMOVE,RCD_CLI_AUTO,0,0},
    {{"mount","D:\\My Image.iso"},RCD_CLI_OK,RCD_CLI_MOUNT,RCD_CLI_AUTO,"D:\\My Image.iso",0},
    {{"-m","f:","D:\\a.mdx"},RCD_CLI_OK,RCD_CLI_MOUNT,5,"D:\\a.mdx",0},
    {{"mount"},RCD_CLI_SYNTAX,RCD_CLI_MOUNT,RCD_CLI_AUTO,0,0},
    {{"mount",""},RCD_CLI_SYNTAX,RCD_CLI_MOUNT,RCD_CLI_AUTO,0,0},
    {{"mount","C:","x.iso"},RCD_CLI_DRIVE,RCD_CLI_MOUNT,RCD_CLI_AUTO,0,0},
    {{"mount","E:","x.iso","extra"},RCD_CLI_SYNTAX,RCD_CLI_MOUNT,RCD_CLI_AUTO,0,0},
    {{"unmount"},RCD_CLI_OK,RCD_CLI_UNMOUNT,RCD_CLI_AUTO,0,0},
    {{"UMOUNT","G:"},RCD_CLI_OK,RCD_CLI_UNMOUNT,6,0,0},
    {{"-u","e"},RCD_CLI_OK,RCD_CLI_UNMOUNT,4,0,0},
    {{"-u","F:","G:"},RCD_CLI_SYNTAX,RCD_CLI_UNMOUNT,RCD_CLI_AUTO,0,0},
    {{"autorun","off"},RCD_CLI_OK,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,"off"},
    {{"autorun","ON","F:"},RCD_CLI_OK,RCD_CLI_AUTORUN,5,0,"ON"},
    {{"autorun","off","A:"},RCD_CLI_DRIVE,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"autorun","SCAN"},RCD_CLI_OK,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,"SCAN"},
    {{"autorun","auto"},RCD_CLI_OK,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,"auto"},
    {{"autorun","status"},RCD_CLI_OK,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,"status"},
    {{"autorun","SCAN","E:"},RCD_CLI_SYNTAX,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"autorun","auto","E:"},RCD_CLI_SYNTAX,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"autorun","status","E:"},RCD_CLI_SYNTAX,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"autorun","typo"},RCD_CLI_SYNTAX,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"autorun"},RCD_CLI_SYNTAX,RCD_CLI_AUTORUN,RCD_CLI_AUTO,0,0},
    {{"typo"},RCD_CLI_INTERNAL,RCD_CLI_UNKNOWN,RCD_CLI_AUTO,0,0}
};

static void Internal(char *verb,int argc,int nt,int diag,int expected)
{
    char *argv[4];
    argv[0]="retrocd";argv[1]=verb;argv[2]="E:";argv[3]=0;
    assert(RcdCliInternalAllowed(argc,argv,nt,diag)==expected);
}
int main(void)
{
    unsigned int i;
    int n,j;
    char *argv[7];
    RCD_CLI_REQUEST r;
    for(i=0;i<sizeof(cases)/sizeof(cases[0]);++i){
        argv[0]="retrocd";
        for(n=0;n<5 && cases[i].v[n];++n)argv[n+1]=cases[i].v[n];
        argv[n+1]=0;
        j=RcdCliParse(n+1,argv,&r);
        assert(j==cases[i].result && r.Command==cases[i].command);
        if(j==RCD_CLI_OK){
            assert(r.Letter==cases[i].letter);
            assert(cases[i].image ? r.Image && !strcmp(r.Image,cases[i].image) : !r.Image);
            assert(cases[i].action ? r.Action && !strcmp(r.Action,cases[i].action) : !r.Action);
        }
    }
    Internal("audioworker",2,0,0,1); Internal("audioworker",2,1,0,1);
    Internal("audioworker",3,1,0,0);
    Internal("nt-pool-reset",2,1,0,1); Internal("nt-pool-reset",2,0,0,0);
    Internal("nt-boot-service",2,1,0,1); Internal("nt-boot-install",2,1,0,1);
    Internal("qstatus",2,1,1,1); Internal("qclear",2,0,1,1);
    Internal("qstatus",2,1,0,0); Internal("qstatus",3,1,1,0);
    Internal("perfstatus",3,0,1,1); Internal("perfstatus",3,1,1,0);
    Internal("scitrace",2,0,1,1); Internal("scitrace",2,0,0,0);
    Internal("typo",2,0,0,0); Internal("typo",2,1,0,0);
    assert(RcdCliMutatesMedia(RCD_CLI_ADD) && RcdCliMutatesMedia(RCD_CLI_REMOVE));
    assert(RcdCliMutatesMedia(RCD_CLI_MOUNT) && RcdCliMutatesMedia(RCD_CLI_UNMOUNT));
    assert(!RcdCliMutatesMedia(RCD_CLI_STATUS) && !RcdCliMutatesMedia(RCD_CLI_AUTORUN));
    assert(!RcdCliMutatesMedia(RCD_CLI_AUDIOCD));
    printf("NT10 CLI PASS (%u grammar cases)\n",(unsigned)(sizeof(cases)/sizeof(cases[0])));
    return 0;
}
