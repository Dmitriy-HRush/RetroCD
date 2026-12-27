/* RetroCD 0.82gd3: Win95/98 MCI CD Audio default selection.
 * User mode only; no driver, IOS, or Audio Worker modifications.
 *
 * MCICDA.DRV stores the zero-based default CD-ROM ordinal in a four-byte
 * REG_BINARY "Default Drive" value. We select the first RetroCD ADD by its
 * actual enumerated letter and preserve the currently selected CD-ROM during
 * any later ADD, including when new lower-letter devices change ordinals.
 *
 * Win9x keeps its original missing-key behavior; NT4 can create the key
 * when saving a preference. Manual Multimedia Control Panel changes are
 * honored by reading it before each ADD, not caching a RetroCD preference.
 */
#ifndef RCD_CDA_DEFAULT_H
#define RCD_CDA_DEFAULT_H

#include "../GENERAL/CDDA_REGISTRY.H"

typedef struct _RCD_CDA_ADD_CONTEXT {
    int SelectFirst;
    int PreservePrevious;
    int AllowCreate;          /* NT4 only */
    DWORD PreviousLetter;     /* 0=A, 4=E, 7=H */
    DWORD PreviousOrdinal;    /* before adding a new CD-ROM */
} RCD_CDA_ADD_CONTEXT;

/* Must be called before IOCTL_RCD_DRIVE_ADD / Win9x enumeration changes. */
static void RcdCdaBeforeAddEx(RCD_CDA_ADD_CONTEXT *ctx,int hadActive,int allowCreate)
{
    DWORD index, type, letter;
    ZeroMemory(ctx,sizeof(*ctx));
    ctx->AllowCreate=allowCreate;
    if (!hadActive) ctx->SelectFirst=1;
    /* A later ADD must not steal the existing user's CD Audio selection.
     * Save its logical letter (not the old numeric ordinal).
     */
    if (!RcdCdaReadDefault(&index,&type,allowCreate,NULL) ||
        !RcdCdaLetterForOrdinal(index,&letter)) return;
    ctx->PreservePrevious=1;
    ctx->PreviousLetter=letter;
    ctx->PreviousOrdinal=index;
}

/* Keep the existing Win9x caller and behavior. */
static void RcdCdaBeforeAdd(RCD_CDA_ADD_CONTEXT *ctx,int hadActive)
{
    RcdCdaBeforeAddEx(ctx,hadActive,0);
}

/* Called only after a successful ADD that exposes a real CD-ROM letter. */
static void RcdCdaAfterAdd(const RCD_CDA_ADD_CONTEXT *ctx,DWORD addedLetter)
{
    DWORD target, newIndex, oldIndex, type;
    int stored;
    if (!ctx) return;
    if (!ctx->SelectFirst && !ctx->PreservePrevious) return;
    target=ctx->SelectFirst ? addedLetter : ctx->PreviousLetter;
    if (!RcdCdaOrdinalForLetter(target,&newIndex)) return;
    if (!RcdCdaReadDefault(&oldIndex,&type,ctx->AllowCreate,&stored)) {
        if (ctx->SelectFirst)
            puts("CD Audio: Windows MCI default-drive setting unavailable.");
        return;
    }
    /* If changed by the user during ADD, do not overwrite. Also tolerate
     * Windows having automatically updated the ordinal to newIndex.
     */
    if (!ctx->SelectFirst && oldIndex!=ctx->PreviousOrdinal &&
        oldIndex!=newIndex) return;
    /* NT4 must materialize an unset preference even for ordinal zero.
     * Win9x keeps its old skip-write rule when the inferred default agrees. */
    if ((oldIndex!=newIndex || (ctx->AllowCreate && !stored)) &&
        !RcdCdaWriteDefault(newIndex,type,ctx->AllowCreate)) {
        puts("CD Audio: cannot update Windows default CD-ROM.");
        return;
    }
    if (ctx->SelectFirst && (!ctx->PreservePrevious || ctx->PreviousLetter!=target))
        printf("CD Audio: default drive %c:.\n", (int)('A'+target));
}
#endif
