#ifndef RCD_NT_INSTALL_H
#define RCD_NT_INSTALL_H

#include "NT_SETUP.H"

typedef SC_HANDLE (WINAPI *RCD_NT_CREATE_SERVICE)(
    SC_HANDLE, LPCSTR, LPCSTR, DWORD, DWORD, DWORD, DWORD, LPCSTR, LPCSTR,
    LPDWORD, LPCSTR, LPCSTR, LPCSTR);

static int RcdNtInstall(const char *base)
{
    static const char dependencies[] = RCD_NT_BUS_SERVICE "\0";
    static const char bootDependencies[] = RCD_NT_CTL_SERVICE "\0Cdrom\0";
    char source[RCD_NT_DRIVER_COUNT][MAX_PATH];
    char dest[RCD_NT_DRIVER_COUNT][MAX_PATH];
    char bootSource[MAX_PATH],bootDest[MAX_PATH],bootCmd[MAX_PATH+40];
    RCD_NT_SCM scm;
    RCD_NT_CREATE_SERVICE create;
    SC_HANDLE bus = NULL, ctl = NULL, boot = NULL;
    HANDLE mutex;
    DWORD error;
    unsigned i, copied = 0;
    int present, result = 1, bootCopied=0;

    mutex = RcdNtLockSetup();
    if (!mutex) {
        puts("Unable to acquire the RetroCD setup lock.");
        return PauseAndReturn(1);
    }
    error = RcdNtDriverPaths(dest);
    if (error != ERROR_SUCCESS) {
        printf("Cannot resolve NT driver directory (error %lu).\n", error);
        goto done;
    }
    present = RcdNtSetupPresence(dest, gRcdInstallVerbose);
    if (present != 0) {
        if (present > 0) {
            gRcdPreviousDriverPresent = 1;
            puts("Uninstall the previous NT driver and restart Windows before installing.");
            result = 2;
        }
        goto done;
    }
    if (!ConfirmInstall()) {
        puts("Installation cancelled. No changes were made.");
        result = 0;
        goto done;
    }

    gRcdInstallStage = "prerequisite checks";
    for (i = 0; i < RCD_NT_DRIVER_COUNT; ++i) {
        char relative[32];
        sprintf(relative, "WinNT\\%s", RcdNtDriverNames[i]);
        if (!JoinPath(source[i], sizeof(source[i]), base, relative)) {
            puts("NT driver source path is too long.");
            goto done;
        }
        if (!RcdSetupRequiredFile(source[i])) goto done;
    }

    if(!JoinPath(bootSource,sizeof(bootSource),base,"RetroCD.exe") ||
       RcdNtBootPath(bootDest)!=ERROR_SUCCESS){
        puts("Cannot resolve NT boot helper path.");goto done;
    }
    if (!RcdSetupRequiredFile(bootSource)) goto done;
    sprintf(bootCmd,"\"%s\" nt-boot-service",bootDest);

    error = RcdNtOpenScm(&scm, SC_MANAGER_CREATE_SERVICE);
    if (error != ERROR_SUCCESS) {
        printf("Cannot open the Service Control Manager (error %lu).\n", error);
        goto done;
    }
    create = (RCD_NT_CREATE_SERVICE)GetProcAddress(scm.Advapi, "CreateServiceA");
    if (!create) {
        puts("CreateServiceA is unavailable.");
        goto closeScm;
    }

    gRcdInstallStage = "copying driver files";
    for (i = 0; i < RCD_NT_DRIVER_COUNT; ++i) {
        error = RcdSetupCopyFreshFile(source[i], dest[i]);
        if (error != ERROR_SUCCESS) {
            printf("Cannot copy %s (error %lu).\n", dest[i], error);
            goto rollback;
        }
        ++copied;
    }

    error=RcdSetupCopyFreshFile(bootSource,bootDest);
    if(error!=ERROR_SUCCESS){printf("Cannot copy NT boot helper (error %lu).\n",error);goto rollback;}
    bootCopied=1;

    gRcdInstallStage = "NT driver registration";
    bus = create(scm.Handle, RCD_NT_BUS_SERVICE, "RetroCD NT SCSI miniport " RCD_VERSION_STRING,
                 DELETE, SERVICE_KERNEL_DRIVER, SERVICE_SYSTEM_START,
                 SERVICE_ERROR_NORMAL, "\\SystemRoot\\System32\\drivers\\rcdnt.sys",
                 "SCSI miniport", NULL,
                 NULL, NULL, NULL);
    if (!bus) {
        printf("Cannot register RcdNt (error %lu).\n", GetLastError());
        goto rollback;
    }
    ctl = create(scm.Handle, RCD_NT_CTL_SERVICE, "RetroCD NT control " RCD_VERSION_STRING,
                 DELETE, SERVICE_KERNEL_DRIVER, SERVICE_AUTO_START,
                 SERVICE_ERROR_NORMAL, "\\SystemRoot\\System32\\drivers\\rcdntctl.sys",
                 NULL, NULL, dependencies,
                 NULL, NULL);
    if (!ctl) {
        printf("Cannot register RcdNtCtl (error %lu).\n", GetLastError());
        goto rollback;
    }

    boot=create(scm.Handle,RCD_NT_BOOT_SERVICE,"RetroCD NT boot drive reset " RCD_VERSION_STRING,DELETE,
                SERVICE_WIN32_OWN_PROCESS,SERVICE_AUTO_START,SERVICE_ERROR_NORMAL,
                bootCmd,NULL,NULL,bootDependencies,NULL,NULL);
    if(!boot){printf("Cannot register RcdNtBoot (error %lu).\n",GetLastError());goto rollback;}
    scm.Close(boot);
    scm.Close(ctl);
    scm.Close(bus);
    gRcdInstallSucceeded = 1;
    result = 0;
    /* As on Win9x, reserve the eligible AutoRun bits BEFORE reboot and
     * the first Explorer logon. Protect every present physical CD-ROM.
     * This is the installing user's HKCU, never the boot service's HKCU. */
    if (!RcdArAutoConfigure(0))
        puts("WARNING: AutoRun setup failed; run RETROCD AUTORUN AUTO after reboot.");
    else
        puts("AutoRun defaults configured for the installing user.");
    puts("Restart Windows to load the RetroCD NT drivers.");
    goto closeScm;

rollback:
    /* Keep the complete SYS set if service registration could not be undone. */
    if(ctl){
        if(!scm.Delete(ctl)){puts("Cannot roll back RcdNtCtl. Run Uninstall.exe.");copied=0;}
        scm.Close(ctl);
    }
    if(bootCopied && !DeleteFileA(bootDest))printf("Cannot roll back %s.\n",bootDest);
    if (bus) {
        if (!scm.Delete(bus)) {
            printf("Cannot roll back RcdNt (error %lu). Run Uninstall.exe.\n",
                   GetLastError());
            copied = 0;
        }
        scm.Close(bus);
    }
    while (copied != 0) {
        --copied;
        if (!DeleteFileA(dest[copied]))
            printf("Cannot roll back %s (error %lu).\n", dest[copied], GetLastError());
    }
closeScm:
    scm.Close(scm.Handle);
done:
    RcdNtUnlockSetup(mutex);
    return PauseAndReturn(result);
}

#endif

