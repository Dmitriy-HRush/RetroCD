/* NT4 Disk Administrator CD-ROM letter persistence (user mode only).
 * Include after windows.h, stdio.h, string.h. Never modify Information.
 * Caller must prove device identity and serialize with other letter tools. */
#ifndef RCD09_PERSIST_H
#define RCD09_PERSIST_H
typedef struct _RCD09_SAVED_LETTER {
    int Present;
    char Data[3];
} RCD09_SAVED_LETTER;

static int Rcd09ReadSaved(HKEY key,const char *name,RCD09_SAVED_LETTER *value)
{
    DWORD type=0,size=sizeof(value->Data);LONG rc;
    memset(value,0,sizeof(*value));
    rc=RegQueryValueExA(key,name,NULL,&type,(LPBYTE)value->Data,&size);
    if(rc==ERROR_FILE_NOT_FOUND)return 1;
    if(rc!=ERROR_SUCCESS || type!=REG_SZ || size!=3 ||
       value->Data[1]!=':' || value->Data[2]!=0 ||
       (value->Data[0]!='%' && (value->Data[0]<'A' || value->Data[0]>'Z'))){
        printf("REFUSED: registry %s query=%ld type=%lu bytes=%lu (expected REG_SZ X: or %%:)\n",
               name,(long)rc,(unsigned long)type,(unsigned long)size);
        return 0;
    }
    value->Present=1;
    return 1;
}

static int Rcd09SavedEqual(const RCD09_SAVED_LETTER *a,const RCD09_SAVED_LETTER *b)
{
    return a->Present==b->Present && (!a->Present || !memcmp(a->Data,b->Data,3));
}

/* Also reject a boot-time CD-ROM reservation even when no live DOS link
 * exists. Do not query or change unrelated values (notably Information). */
static int Rcd09ReservationFree(HKEY key,const char *name,const char *letter)
{
    DWORD index=0,len;LONG rc;char other[256];RCD09_SAVED_LETTER value;
    for(;;){
        len=sizeof(other);
        rc=RegEnumValueA(key,index++,other,&len,NULL,NULL,NULL,NULL);
        if(rc==ERROR_NO_MORE_ITEMS)return 1;
        if(rc!=ERROR_SUCCESS){printf("Registry enumeration failed: %ld\n",(long)rc);return 0;}
        if(len>=sizeof(other))return 0;
        other[len]=0;
        if(len<14 || !lstrcmpiA(other,name))continue;
        /* Compare prefix without modifying the actual name passed to Query. */
        if((other[13]<'0' || other[13]>'9'))continue;
        {
            char prefix[14];
            memcpy(prefix,other,13);prefix[13]=0;
            if(lstrcmpiA(prefix,"\\Device\\CdRom"))continue;
        }
        if(!Rcd09ReadSaved(key,other,&value))return 0;
        if(value.Present && !strcmp(value.Data,letter)){
            printf("REFUSED: %s reserved at boot by %s\n",letter,other);return 0;
        }
    }
}

/* Restore only our own exact write, never overwrite a third-party change.
 * Absence is distinct from the hidden marker. Flush and read back rollback. */
static int Rcd09RestoreSaved(HKEY key,const char *name,const RCD09_SAVED_LETTER *old,
                             const RCD09_SAVED_LETTER *desired)
{
    RCD09_SAVED_LETTER now;LONG rc;
    if(!Rcd09ReadSaved(key,name,&now))return 0;
    if(!Rcd09SavedEqual(&now,old)){
        if(!Rcd09SavedEqual(&now,desired))return 0;
        if(old->Present)rc=RegSetValueExA(key,name,0,REG_SZ,(const BYTE*)old->Data,3);
        else rc=RegDeleteValueA(key,name);
        if(rc!=ERROR_SUCCESS)return 0;
    }
    if(RegFlushKey(key)!=ERROR_SUCCESS)return 0;
    return Rcd09ReadSaved(key,name,&now) && Rcd09SavedEqual(&now,old);
}

/* Return 1 on confirmed persisted state, 0 on refusal or failed write.
 * Report rollback result separately; no success merely on SetValue. */
static int Rcd09CommitSaved(HKEY key,const char *name,const RCD09_SAVED_LETTER *old,
                            const char *data)
{
    RCD09_SAVED_LETTER now,desired;LONG rc;
    memset(&desired,0,sizeof(desired));desired.Present=1;memcpy(desired.Data,data,3);
    if(!Rcd09ReadSaved(key,name,&now) || !Rcd09SavedEqual(&now,old)){
        puts("REFUSED: registry changed during validation.");return 0;
    }
    if(data[0]!='%' && !Rcd09ReservationFree(key,name,data))return 0;
    if(!Rcd09ReadSaved(key,name,&now) || !Rcd09SavedEqual(&now,old)){
        puts("REFUSED: registry changed before write.");return 0;
    }
    rc=RegSetValueExA(key,name,0,REG_SZ,(const BYTE*)desired.Data,3);
    if(rc==ERROR_SUCCESS)rc=RegFlushKey(key);
    if(rc==ERROR_SUCCESS && Rcd09ReadSaved(key,name,&now) && Rcd09SavedEqual(&now,&desired)){
        printf("PERSIST PASS %s REG_SZ = %s\n",name,data);return 1;
    }
    printf("PERSIST FAILED: registry API result=%ld; checking rollback\n",(long)rc);
    puts(Rcd09RestoreSaved(key,name,old,&desired)?
         "REGISTRY ROLLBACK VERIFIED":"REGISTRY ROLLBACK NOT VERIFIED; STOP, inspect Disk Administrator");
    return 0;
}
#endif
