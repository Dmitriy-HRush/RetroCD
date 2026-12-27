/* RetroCD D15: optional per-letter AutoRun suppression on Win95/98/ME.
 * Policy is explicitly user-controlled. No driver or IOS changes.
 * All registry writes are restricted to HKCU and preserve unrelated bits.
 */
#ifndef RCD_AUTORUN_POLICY_H
#define RCD_AUTORUN_POLICY_H

#include "../GENERAL/AUTORUN_REGISTRY.H"

static int RcdArReadValue(const char *keyName, const char *valueName,
                         DWORD *result, int *existed)
{
    HKEY key;
    LONG rc;
    DWORD type;
    DWORD length;
    DWORD val;

    *result = 0;
    if (existed != NULL) *existed = 0;
    rc = RegOpenKeyExA(HKEY_CURRENT_USER, keyName, 0, KEY_QUERY_VALUE, &key);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 1;
    if (rc != ERROR_SUCCESS) {
        printf("AutoRun: RegOpenKeyEx error %ld.\n", rc);
        return 0;
    }

    val = 0;
    type = 0;
    length = sizeof(val);
    rc = RegQueryValueExA(key, valueName, NULL, &type,
                          (LPBYTE)&val, &length);
    RegCloseKey(key);
    if (rc == ERROR_FILE_NOT_FOUND) return 1;
    if (rc != ERROR_SUCCESS) {
        printf("AutoRun: RegQueryValueEx error %ld.\n", rc);
        return 0;
    }
    if (type != REG_DWORD || length != sizeof(DWORD)) {
        printf("AutoRun: %s has an unexpected registry type or length.\n", valueName);
        printf("AutoRun: existing value was not changed.\n");
        return 0;
    }
    *result = val;
    if (existed != NULL) *existed = 1;
    return 1;
}

static int RcdArWriteValue(const char *keyName, const char *valueName, DWORD value)
{
    HKEY key;
    LONG rc;
    DWORD disposition;

    rc = RegCreateKeyExA(HKEY_CURRENT_USER, keyName, 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL,
                         &key, &disposition);
    if (rc != ERROR_SUCCESS) {
        printf("AutoRun: RegCreateKeyEx error %ld.\n", rc);
        return 0;
    }
    rc = RegSetValueExA(key, valueName, 0, REG_DWORD,
                        (const BYTE *)&value, sizeof(value));
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        printf("AutoRun: RegSetValueEx error %ld.\n", rc);
        return 0;
    }
    return 1;
}

static void RcdArDeleteValue(const char *keyName, const char *valueName)
{
    HKEY key;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, keyName, 0,
                      KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueA(key, valueName);
        RegCloseKey(key);
    }
}

/* disable=1: set only previously clear bits; record only bits we changed.
 * disable=0: clear only bits previously set by this utility.
 * The caller determines the drive mask and confirms RetroCD ownership.
 */
static int RcdArChange(DWORD driveMask, int disable, int verbose)
{
    DWORD policy;
    DWORD owner;
    DWORD originallyAbsent;
    DWORD newlyOwned;
    DWORD newPolicy;
    DWORD newOwner;
    int policyExists;
    int ownerExists;
    int absentExists;

    if (!RcdArReadValue(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL,
                        &policy, &policyExists) ||
        !RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                        &owner, &ownerExists) ||
        !RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_ABSENT_VAL,
                        &originallyAbsent, &absentExists))
        return 0;

    if (disable) {
        newlyOwned = driveMask & ~policy;
        if (newlyOwned == 0) {
            if (verbose) printf("AutoRun: already disabled for the selected letters.\n");
            return 1;
        }
        /* Remember whether there was an original NoDriveAutoRun value.
         * This lets ON restore absence instead of leaving a DWORD=0.
         */
        if (owner == 0) {
            if (!RcdArWriteValue(RCD_AR_OWNER_KEY, RCD_AR_ABSENT_VAL,
                                 policyExists ? 0 : 1)) return 0;
        }
        newOwner = owner | newlyOwned;
        if (!RcdArWriteValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                             newOwner)) return 0;
        newPolicy = policy | driveMask;
        if (!RcdArWriteValue(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL,
                             newPolicy)) {
            RcdArWriteValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL, owner);
            return 0;
        }
        if (verbose) printf("AutoRun disabled for selected RetroCD drive(s).\n");
    } else {
        newlyOwned = driveMask & owner;
        if (newlyOwned == 0) {
            if (verbose) printf("AutoRun: no policy bits owned by RetroCD for these letters.\n");
            return 1;
        }
        newPolicy = policy & ~newlyOwned;
        newOwner = owner & ~newlyOwned;
        if (!RcdArWriteValue(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL,
                             newPolicy)) return 0;
        if (!RcdArWriteValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                             newOwner)) {
            printf("AutoRun: warning: restore succeeded but ownership tracking failed.\n");
            return 0;
        }
        if (newOwner == 0) {
            if (absentExists && originallyAbsent && newPolicy == 0)
                RcdArDeleteValue(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL);
            RcdArDeleteValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL);
            RcdArDeleteValue(RCD_AR_OWNER_KEY, RCD_AR_ABSENT_VAL);
        }
        if (verbose) printf("AutoRun restored for selected RetroCD drive(s).\n");
    }

    if (verbose)
        printf("Restart Windows (or Explorer) for the AutoRun policy to take effect.\n");
    return 1;
}

static void RcdArPrintLetterList(DWORD mask)
{
    int letter;
    int found = 0;
    for (letter = 0; letter < 26; letter++) {
        if (mask & (1UL << letter)) {
            printf("%c: ", 'A' + letter);
            found = 1;
        }
    }
    if (!found) printf("(none)");
    printf("\n");
}

static int RcdArStatus(void)
{
    DWORD policy;
    DWORD owner;
    DWORD ignored;
    if (!RcdArReadValue(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL,
                        &policy, NULL) ||
        !RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                        &owner, NULL)) return 0;
    ignored = policy & owner;
    printf("AutoRun disabled for drive letters: ");
    RcdArPrintLetterList(policy);
    printf("Disabled by RetroCD: ");
    RcdArPrintLetterList(ignored);
    printf("Explorer/Windows restart may be needed; system policy may also apply.\n");
    return 1;
}
#endif
