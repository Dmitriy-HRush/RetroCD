#ifndef RCD_GUI_CLI_PROCESS_H
#define RCD_GUI_CLI_PROCESS_H
/* NT4 opens the log inside the CLI. No GUI handles, including hidden
 * shell/CRT handles, may be inherited. Preserve Win9x redirection. */
static BOOL RcdGuiCreateCli(BOOL nt4, const char *exe, char *line,
                            const char *folder, HANDLE log,
                            PROCESS_INFORMATION *process)
{
    STARTUPINFOA startup;
    ClearMemory(&startup,sizeof(startup));
    startup.cb=sizeof(startup);
    if(!nt4){
        startup.dwFlags=STARTF_USESTDHANDLES;
        startup.hStdInput=startup.hStdOutput=startup.hStdError=log;
    }
    return CreateProcessA(exe,line,NULL,NULL,!nt4,DETACHED_PROCESS,
                          NULL,folder,&startup,process);
}
#endif
