;============================================================================
; RetroCD - D8 baseline with drive-letter addressed SCSI targets
;
; First-stage goal: reproduce the proven D347PRT behavior as closely as
; possible.  No alternate IOS queue/completion design is introduced here.
; The request path, ProcessRequest path, AEP_DEVICE_INQUIRY and
; AEP_CONFIG_DCB below follow the original d347prt.pdr disassembly.
;============================================================================

.486p

MASM6       EQU 1
BLD_COFF    EQU 1
IS_32       EQU 1
INITLOG     EQU 1
DEBLEVEL    EQU 0

; Legacy trace routines were removed. Both build flavors use the same IOS path.

.xlist
include vmm.inc
include drp.inc
include ilb.inc
include ios.inc
include aep.inc
include isp.inc
include shell.inc

; Raw Win98 IOS/DCB/IOP/SRB offsets used by D347PRT 3.47.
; These are intentionally written as offsets so this source follows the
; recovered binary layout rather than depending on undocumented C structs.
RCD_DCB_DRIVE_LETTER     EQU 014H
RCD_DCB_TSD_FLAGS         EQU 016H
RCD_DCB_USER_DRVLET       EQU 048H
RCD_DCB_50               EQU 050H
RCD_DCB_75               EQU 075H
RCD_DCB_77               EQU 077H
RCD_DCB_TARGET            EQU 07CH
RCD_DCB_7D               EQU 07DH
RCD_DCB_7F               EQU 07FH
RCD_DCB_80               EQU 080H
RCD_DCB_INQUIRY_DATA      EQU 082H
RCD_DCB_BACKEND_A6        EQU 0A6H
RCD_DCB_ACTIVE_BYTE       EQU 0BBH

RCD_IOP_PHYSICAL_DCB      EQU 004H
RCD_IOP_LINK_0C           EQU 00CH
RCD_IOP_LINK_0E           EQU 00EH
RCD_IOP_CALLDOWN_PTR      EQU 010H
RCD_IOP_CALLBACK_PTR      EQU 014H
RCD_IOP_SRB               EQU 020H
RCD_IOP_IOR_FUNC_STATUS   EQU 068H
RCD_IOP_IOR_FLAGS         EQU 06CH
RCD_IOP_BUFFER_PTR        EQU 080H
RCD_IOP_CB_ENTRY_SIZE     EQU 008H

RCD_SRB_LENGTH            EQU 000H
RCD_SRB_FUNCTION          EQU 002H
RCD_SRB_STATUS            EQU 003H
RCD_SRB_SCSI_STATUS       EQU 004H
RCD_SRB_TARGET            EQU 006H
RCD_SRB_CDB_LENGTH        EQU 00AH
RCD_SRB_FLAGS             EQU 00CH
RCD_SRB_DATA_LEN          EQU 010H
RCD_SRB_FIELD_14          EQU 014H
RCD_SRB_DATA_BUFFER       EQU 018H
RCD_SRB_CDB               EQU 030H
RCD_SRB_PRIVATE_40        EQU 040H
RCD_SRB_PRIVATE_44        EQU 044H
RCD_SRB_PRIVATE_48        EQU 048H

RCD_ILB_ENQUEUE_IOP       EQU 020H
RCD_ILB_DEQUEUE_IOP       EQU 024H

include ifs.inc
include ifsmgr.inc
include configmg.inc
.list

RCD_MAJ EQU 4
RCD_MIN EQU 0

RCD_DT_COOKIE     EQU 0000015BH
RCD_DT_UNIT_COUNT EQU 8

; Win95 IFSMgr ring-0 file I/O.  IFSMGR.INC is included above because
; VxDCall does not use the public token value directly: the DDK macro expands
; the service name to its internal @@IFSMgr_* service-table symbol.
; RCDBUS.SYS calls the locked wrappers published in interface slots +10/+14/+18.
IFNDEF R0_OPENCREATFILE
R0_OPENCREATFILE    EQU 0000D500H
ENDIF
IFNDEF R0_READFILE
R0_READFILE         EQU 0000D600H
ENDIF
IFNDEF R0_CLOSEFILE
R0_CLOSEFILE        EQU 0000D700H
ENDIF
IFNDEF R0_GETFILESIZE
R0_GETFILESIZE      EQU 0000D800H
ENDIF

; Diagnostic stages (kept compatible with RETROCD STATUS).
RCD_STAGE_NONE        EQU 0
RCD_STAGE_DEVICE_INIT EQU 1
RCD_STAGE_AEP_INIT    EQU 2
RCD_STAGE_PARENT_OK   EQU 3
RCD_STAGE_BRIDGE_OK   EQU 4
RCD_STAGE_DDB_OK      EQU 5
RCD_STAGE_INQUIRY_OK  EQU 6
RCD_STAGE_CONFIG_DCB  EQU 7
RCD_STAGE_REGISTERED  EQU 8

; Diagnostic errors (kept compatible with RETROCD STATUS).
RCD_ERR_NONE            EQU 0
RCD_ERR_IOS_REGISTER    EQU 1
RCD_ERR_GET_PARENT      EQU 2
RCD_ERR_GET_PRIVATE     EQU 5
RCD_ERR_DEVICE_OBJECT   EQU 6
RCD_ERR_DRIVER_OBJECT   EQU 7
RCD_ERR_FASTIO_NULL     EQU 8
RCD_ERR_FASTIO_SIZE     EQU 9
RCD_ERR_BRIDGE_NULL     EQU 10
RCD_ERR_BRIDGE_CONNECT  EQU 11
RCD_ERR_BRIDGE_CONTEXT  EQU 12
RCD_ERR_CREATE_DDB      EQU 14
RCD_ERR_DDB_MISMATCH    EQU 15

;----------------------------------------------------------------------------
; Driver Registration Packet.  Keep this identical to the working 0.42d
; baseline except for the AER implementation below.
;----------------------------------------------------------------------------
VXD_IDATA_SEG

RCDName EQU <'RETROCD PORT DRV'>

; Exact D347PRT DRP bytes: LGN=DRP_MISC_PD, feature_code=0,
; interface requirements=0, bus_type=DRP_BT_SCSI (01h).
; Earlier RetroCD revisions omitted DRP_bus_type, leaving it at
; DRP_BT_ESDI (00h), which made IOS enumerate via DCB_unit_on_ctl.
Drv_Reg_Pkt DRP <EyeCatcher, DRP_MISC_PD, OFFSET32 RCD_AER, \
                 OFFSET32 rcd_ilb, RCDName, 00H, \
                 00000000H, 0000H, DRP_BT_SCSI>

VXD_IDATA_ENDS

;----------------------------------------------------------------------------
VXD_LOCKED_DATA_SEG

PUBLIC rcd_ilb
rcd_ilb ILB <>

; DT 3.47 private 48h interface.  The original PDR supplies only
; +00=1 and +04=8 match DT.  RetroCD extensions publish locked callbacks:
;   +08 = media arrival/removal notification
;   +0C = target -> actual IOS drive letter
; The backend fills +1C and +20.
RCD_Interface:
    DD 1                         ; +00 input flags
    DD RCD_DT_UNIT_COUNT         ; +04 unit count
    DD OFFSET32 RCD_MediaNotify     ; +08 RetroCD media-change callback
    DD OFFSET32 RCD_GetTargetLetter ; +0C target -> actual letter
    DD OFFSET32 RCD_FileOpen        ; +10 Win95 IFSMgr open/get-size
    DD OFFSET32 RCD_FileRead        ; +14 Win95 IFSMgr read
    DD OFFSET32 RCD_FileClose       ; +18 Win95 IFSMgr close
    DD 0                         ; +1C SCSI dispatcher (backend output)
    DD 0                         ; +20 DT-style Bus completion check
    DD 0                         ; +24 RetroCD drive-letter callback
    DD OFFSET32 RCD_AsyncReset   ; +28 DT PDR reset SRB+48
    DD OFFSET32 RCD_AsyncNotify  ; +2C DT PDR notify SRB+48
    DD 0                         ; +30 Bus ACK after IOS callback
    DD 0                         ; +34 reserved diagnostic callback
    DD OFFSET32 RCD_RemoveTarget ; +38 IOS REMOVE input
    DD OFFSET32 RCD_AddTarget     ; +3C IOS ADD input
    DD 0                         ; +40 backend output
    DD 0                         ; +44 backend output

; For 0.42e the registry descriptor argument is present in the exact bridge
; slot but intentionally empty.  Registry-path reconstruction is deferred
; until after the core PDR<->WDM transport is proven.
RCD_EmptyUnicode:
    DW 0
    DW 0
    DD 0

; IMPORTANT: the following 17 DWORDs are contiguous and match RETROCD STATUS.
PUBLIC rcd_stage
rcd_stage           DD RCD_STAGE_NONE
rcd_error           DD RCD_ERR_NONE
rcd_last_aep        DD 0
rcd_aep_count       DD 0
rcd_child_devnode   DD 0
rcd_parent_devnode  DD 0
rcd_parent_status   DD 0
rcd_parent_problem  DD 0
rcd_private_dword   DD 0
rcd_fastio          DD 0
rcd_bridge_context  DD 0
rcd_ddb             DD 0
rcd_reg_result      DD 0
rcd_inquiry_count   DD 0
rcd_config_count    DD 0
rcd_last_isp_result DD 0
rcd_last_target     DD 0

; Not part of the 17-DWORD diagnostic ABI above.
rcd_init_guard      DD 0             ; exact DT one-time bridge init guard
rcd_target_dcb      DD 8 DUP (0)     ; current IOS DCB for SCSI targets 0..7
; CONFIG of this DDB after successful calldown insertion; NOT a letter proof.
; Callers must also validate the current target table and physical IOS letter map.
rcd_config_candidate DD 8 DUP (0)
rcd_remove_state    DD 0             ; 2 pending, 1 confirmed, >=10000h failure
rcd_remove_event    DD 0
rcd_remove_running  DD 0
rcd_remove_target   DD 0
rcd_remove_letter   DD 0
rcd_remove_dcb      DD 0
rcd_remove_ddb      DD 0
rcd_remove_peers DD 8 DUP (0)
rcd_remove_unconfig DD 0
rcd_remove_blocked DD 8 DUP (0)
rcd_add_state DD 0
rcd_add_event DD 0
rcd_add_running DD 0
rcd_add_target DD 0
rcd_add_letter DD 0
rcd_add_ddb DD 0
rcd_add_devnode DD 0
rcd_add_seen DD 0
rcd_add_changed DD 0
rcd_add_cmresult DD 0
rcd_add_peers DD 8 DUP (0)
rcd_add_peerletters DD 8 DUP (0)


VXD_LOCKED_DATA_ENDS

;----------------------------------------------------------------------------
; VxD declaration / control procedure.
;----------------------------------------------------------------------------
VXD_LOCKED_CODE_SEG

DECLARE_VIRTUAL_DEVICE RCDPRT, RCD_MAJ, RCD_MIN, RCD_CTL,, \
                       UNDEFINED_INIT_ORDER \
                       ,,,Drv_Reg_Pkt

RCD_CTL PROC NEAR
    Control_Dispatch SYS_DYNAMIC_DEVICE_INIT, RCD_INIT
    Control_Dispatch SYS_DYNAMIC_DEVICE_EXIT, RCD_EXIT
    clc
    ret
RCD_CTL ENDP

BeginProc RCD_EXIT
    ; No scheduled callback may outlive this PDR image.
    cmp DWORD PTR [rcd_remove_running], 0
    jne RCD_ExitBusy
    cmp DWORD PTR [rcd_add_running], 0
    jne RCD_ExitBusy
    pushad
    call RCD_CancelAdd
    call RCD_CancelRemove
    popad
    clc
    ret
RCD_ExitBusy:
    stc
    ret
EndProc RCD_EXIT

;----------------------------------------------------------------------------
; RetroCD extension used by RCDBUS after MOUNT/UNMOUNT.
; Called at application time through the private bridge input slot +08.
; Args: Target (DWORD), Present (DWORD).
; It asks IOS to broadcast a media-only arrival/removal for the target DCB.
;----------------------------------------------------------------------------
RCD_MediaNotify PROC NEAR
    push ebp
    mov ebp, esp
    push esi
    push edi

    mov eax, DWORD PTR [ebp+08H]
    cmp eax, 8
    jae RCD_MN_Fail

    mov esi, DWORD PTR [rcd_target_dcb+eax*4]
    test esi, esi
    jz RCD_MN_Fail

    sub esp, 0CH
    mov edi, esp
    xor eax, eax
    mov WORD PTR [edi+02H], ax
    mov DWORD PTR [edi+04H], esi
    mov DWORD PTR [edi+08H], 1      ; media-only flag

    cmp DWORD PTR [ebp+0CH], 0
    je RCD_MN_Removed
    mov WORD PTR [edi+00H], 0EH     ; ISP_DEVICE_ARRIVED
    jmp RCD_MN_Call

RCD_MN_Removed:
    mov WORD PTR [edi+00H], 0DH     ; ISP_DEVICE_REMOVED

RCD_MN_Call:
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+02H]
    add esp, 0CH
    test eax, eax
    jnz RCD_MN_IosError
    mov eax, 1
    jmp RCD_MN_Done

; Keep success=1 and missing DCB=0.  On an IOS rejection return
; 0001xxxxh, preserving the 16-bit IOS result for diagnostic builds.
; RCDBUS accepts ONLY 1, so this remains a failure at every call site.
RCD_MN_IosError:
    or eax, 10000H
    jmp RCD_MN_Done

RCD_MN_Fail:
    xor eax, eax

RCD_MN_Done:
    pop edi
    pop esi
    mov esp, ebp
    pop ebp
    ret 8
RCD_MediaNotify ENDP

;----------------------------------------------------------------------------
; RetroCD extension: return the drive letter currently assigned by IOS to a
; target DCB.  Return value is 0=A: .. 25=Z:, or FFFFFFFFh if the target is
; not configured / not yet associated with a logical drive.
;----------------------------------------------------------------------------
RCD_GetTargetLetter PROC NEAR
    push ebp
    mov ebp, esp
    push edx
    pushfd
    cli

    mov eax, DWORD PTR [ebp+08H]
    cmp eax, 8
    jae RCD_GTL_Fail

    mov edx, DWORD PTR [rcd_target_dcb+eax*4]
    test edx, edx
    jz RCD_GTL_Fail

    movzx eax, BYTE PTR [edx+RCD_DCB_DRIVE_LETTER]
    cmp eax, 25
    jbe RCD_GTL_Done

RCD_GTL_Fail:
    or eax, 0FFFFFFFFH

RCD_GTL_Done:
    popfd
    pop edx
    mov esp, ebp
    pop ebp
    ret 4
RCD_GetTargetLetter ENDP

; Win98/ME only. All IOS removal calls run in Appy Time.
; ULONG __stdcall RemoveTarget(Target, Letter, Start);
; Start=0 polls the mailbox; Start=1 schedules a new operation.
; The mailbox is PDR-owned; no pointer to bus/CLI storage survives the call.
RCD_RemoveTarget PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    cmp DWORD PTR [ebp+10H], 0
    je RCD_RM_Result
    cmp DWORD PTR [rcd_remove_state], 2
    je RCD_RM_Invalid
    cmp DWORD PTR [rcd_remove_running], 0
    jne RCD_RM_Invalid
    mov ecx, DWORD PTR [ebp+08H]
    cmp ecx, 8
    jae RCD_RM_Invalid
    mov eax, DWORD PTR [ebp+0CH]
    cmp eax, 25
    ja RCD_RM_Invalid

    ; Capture identity with interrupts disabled only for these few loads.
    pushfd
    cli
    cmp DWORD PTR [rcd_remove_blocked+ecx*4], 0
    jne RCD_RM_BadIdentity2
    mov esi, DWORD PTR [rcd_config_candidate+ecx*4]
    test esi, esi
    jz RCD_RM_BadIdentity1
    cmp esi, DWORD PTR [rcd_target_dcb+ecx*4]
    jne RCD_RM_BadIdentity2
    cmp BYTE PTR [esi+RCD_DCB_DRIVE_LETTER], al
    jne RCD_RM_BadIdentity3
    mov edx, DWORD PTR [rcd_ddb]
    test edx, edx
    jz RCD_RM_BadIdentity4
    mov DWORD PTR [rcd_remove_target], ecx
    mov DWORD PTR [rcd_remove_letter], eax
    mov DWORD PTR [rcd_remove_dcb], esi
    mov DWORD PTR [rcd_remove_ddb], edx
    mov DWORD PTR [rcd_remove_state], 2
    popfd

    ; DDK SHELL service: cdecl callback(refdata, flags). No RING0 flag:
    ; actual Appy Time is mandatory. Timeout callback must not touch IOS.
RCD_RM_Schedule:
    push 3000
    push CAAFL_TIMEOUT
    push 0
    push OFFSET32 RCD_RemoveAppy
    VxDCall _SHELL_CallAtAppyTime
    add esp, 10H
    test eax, eax
    jz RCD_RM_ScheduleFailed
    pushfd
    cli
    cmp DWORD PTR [rcd_remove_state], 2
    jne RCD_RM_Scheduled
    cmp DWORD PTR [rcd_remove_running], 0
    jne RCD_RM_Scheduled
    mov DWORD PTR [rcd_remove_event], eax
RCD_RM_Scheduled:
    popfd
    jmp RCD_RM_Result
RCD_RM_BadIdentity1:
    mov eax, 30001H
    jmp RCD_RM_IdentityResult
RCD_RM_BadIdentity2:
    mov eax, 30002H
    jmp RCD_RM_IdentityResult
RCD_RM_BadIdentity3:
    mov eax, 30003H
    jmp RCD_RM_IdentityResult
RCD_RM_BadIdentity4:
    mov eax, 30004H
RCD_RM_IdentityResult:
    popfd
    jmp RCD_RM_Done
RCD_RM_Invalid:
    mov eax, 30000H
    jmp RCD_RM_Done
RCD_RM_ScheduleFailed:
    mov DWORD PTR [rcd_remove_state], 50000H
RCD_RM_Result:
    mov eax, DWORD PTR [rcd_remove_state]
RCD_RM_Done:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 0CH
RCD_RemoveTarget ENDP

; Validate only through the live owned table, before dereferencing a DCB.
; ECX = target, ESI = expected pointer; returns EAX = 1 or diagnostic failure code.
RCD_RemoveIdentity PROC NEAR
    mov ecx, DWORD PTR [rcd_remove_target]
    mov esi, DWORD PTR [rcd_remove_dcb]
    mov eax, 30011H
    test esi, esi
    jz RCD_RI_Done
    mov edx, DWORD PTR [rcd_remove_ddb]
    test edx, edx
    jz RCD_RI_Done
    cmp edx, DWORD PTR [rcd_ddb]
    jne RCD_RI_Done
    mov eax, 30013H
    cmp esi, DWORD PTR [rcd_config_candidate+ecx*4]
    jne RCD_RI_Done
    cmp esi, DWORD PTR [rcd_target_dcb+ecx*4]
    jne RCD_RI_Done
    sub esp, 0CH
    mov edi, esp
    mov DWORD PTR [edi], ISP_GET_DCB
    mov DWORD PTR [edi+4], 0
    mov eax, DWORD PTR [rcd_remove_letter]
    mov DWORD PTR [edi+8], eax
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+2]
    mov edx, DWORD PTR [edi+4]
    add esp, 0CH
    test eax, eax
    mov eax, 30015H
    jnz RCD_RI_Done
    cmp edx, esi
    jne RCD_RI_Done
    mov ecx, DWORD PTR [rcd_remove_target]
    cmp esi, DWORD PTR [rcd_config_candidate+ecx*4]
    jne RCD_RI_Done
    cmp esi, DWORD PTR [rcd_target_dcb+ecx*4]
    jne RCD_RI_Done
    mov edx, DWORD PTR [rcd_ddb]
    cmp edx, DWORD PTR [rcd_remove_ddb]
    jne RCD_RI_Done
    mov eax, 30016H
    cmp DWORD PTR [esi], esi
    jne RCD_RI_Done
    cmp WORD PTR [esi+3EH], 4342H
    jne RCD_RI_Done
    mov edx, DWORD PTR [esi+20H]
    and edx, 0C000H
    cmp edx, 0C000H
    jne RCD_RI_Done
    movzx edx, BYTE PTR [esi+RCD_DCB_TARGET]
    cmp edx, ecx
    jne RCD_RI_Done
    mov eax, 30017H
    movzx edx, BYTE PTR [esi+RCD_DCB_DRIVE_LETTER]
    cmp edx, DWORD PTR [rcd_remove_letter]
    jne RCD_RI_Done
    mov eax, 1
RCD_RI_Done:
    ret
RCD_RemoveIdentity ENDP

; Cancel only a scheduled, not a running Appy callback. DDB teardown is
; also checked again after the query, which can run arbitrary shell code.
RCD_CancelRemove PROC NEAR
    cmp DWORD PTR [rcd_remove_running], 0
    jne RCD_CR_Done
    xor eax, eax
    xchg eax, DWORD PTR [rcd_remove_event]
    test eax, eax
    jz RCD_CR_Done
    mov DWORD PTR [rcd_remove_state], 30000H
    push eax
    VxDCall _SHELL_CancelAppyTimeEvent
    add esp, 4
RCD_CR_Done:
    ret
RCD_CancelRemove ENDP

RCD_RemoveAppy PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    mov DWORD PTR [rcd_remove_running], 1
    mov DWORD PTR [rcd_remove_event], 0
    mov ebx, 40000H
    test DWORD PTR [ebp+0CH], CAAFL_TIMEOUT
    jnz RCD_RA_Done
    cmp DWORD PTR [rcd_remove_state], 2
    jne RCD_RA_Invalid
    call RCD_RemoveIdentity
    cmp eax, 1
    jne RCD_RA_IdentityFailed

    push esi
    mov esi, OFFSET32 rcd_target_dcb
    mov edi, OFFSET32 rcd_remove_peers
    mov ecx, 8
    rep movsd
    pop esi
    mov DWORD PTR [rcd_remove_unconfig], 0
    ; Entire drive, not merely its medium. IOS/IFSMgr/apps may veto.
    sub esp, SIZE ISP_QUERY_REMOVE
    mov edi, esp
    mov DWORD PTR [edi], ISP_QUERY_REMOVE_DCB
    mov DWORD PTR [edi+04H], esi
    mov DWORD PTR [edi+08H], 0
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx ebx, WORD PTR [edi+02H]
    add esp, SIZE ISP_QUERY_REMOVE
    test ebx, ebx
    jnz RCD_RA_QueryFailed

    ; Query sends a shell broadcast which may reenter the PDR.
    call RCD_RemoveIdentity
    cmp eax, 1
    jne RCD_RA_IdentityFailed

    mov ecx, DWORD PTR [rcd_remove_target]
    mov DWORD PTR [rcd_remove_blocked+ecx*4], 1
    ; IOS drains only this physical DCB, errors subsequent requests and
    ; sends UNCONFIG_DCB before freeing it. Never dereference it afterward.
    sub esp, SIZE ISP_DCB_DESTROY
    mov edi, esp
    mov DWORD PTR [edi], ISP_DESTROY_DCB
    mov DWORD PTR [edi+04H], esi
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx ebx, WORD PTR [edi+02H]
    add esp, SIZE ISP_DCB_DESTROY
    test ebx, ebx
    jnz RCD_RA_DestroyFailed

    mov ebx, 60001H
    cmp DWORD PTR [rcd_remove_unconfig], 1
    jne RCD_RA_Done
    mov ecx, DWORD PTR [rcd_remove_target]
    cmp DWORD PTR [rcd_config_candidate+ecx*4], 0
    jne RCD_RA_Done
    cmp DWORD PTR [rcd_target_dcb+ecx*4], 0
    jne RCD_RA_Done
    sub esp, 0CH
    mov edi, esp
    mov DWORD PTR [edi], ISP_GET_DCB
    mov DWORD PTR [edi+4], 0
    mov eax, DWORD PTR [rcd_remove_letter]
    mov DWORD PTR [edi+8], eax
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+2]
    mov edx, DWORD PTR [edi+4]
    add esp, 0CH
    mov ebx, 60002H
    test eax, eax
    jnz RCD_RA_LetterGone
    test edx, edx
    jnz RCD_RA_Done
RCD_RA_LetterGone:
    mov ebx, 60003H
    mov eax, DWORD PTR [rcd_ddb]
    cmp eax, DWORD PTR [rcd_remove_ddb]
    jne RCD_RA_Done
    xor ecx, ecx
RCD_RA_PeerCheck:
    cmp ecx, DWORD PTR [rcd_remove_target]
    je RCD_RA_PeerNext
    mov eax, DWORD PTR [rcd_remove_peers+ecx*4]
    cmp eax, DWORD PTR [rcd_target_dcb+ecx*4]
    jne RCD_RA_Done
RCD_RA_PeerNext:
    inc ecx
    cmp ecx, 8
    jb RCD_RA_PeerCheck
    mov ecx, DWORD PTR [rcd_remove_target]
    mov DWORD PTR [rcd_remove_blocked+ecx*4], 0
    mov ebx, 1
    jmp RCD_RA_Done

RCD_RA_QueryFailed:
    or ebx, 10000H
    jmp RCD_RA_Done
RCD_RA_DestroyFailed:
    ; On error the DCB may have been partly torn down. Disable further
    ; destructive attempts on this target until it is configured again.
    or ebx, 20000H
    jmp RCD_RA_Done
RCD_RA_IdentityFailed:
    mov ebx, eax
    jmp RCD_RA_Done
RCD_RA_Invalid:
    mov ebx, 30000H
RCD_RA_Done:
    pushfd
    cli
    mov DWORD PTR [rcd_remove_state], ebx
    mov DWORD PTR [rcd_remove_running], 0
    popfd
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret                              ; cdecl, shell cleans arguments
RCD_RemoveAppy ENDP

; Win98/ME ADD mailbox: reserve in BUS, then enumerate the EXISTING IOS
; child from Appy Time. A CONFIGMG success alone is not a DCB registration.
; Result 1=confirmed, 2=pending, 1xxxx=no CONFIG (safe rollback),
; 2xxxx=uncertain (do not deactivate a possibly live SCSI target).
RCD_AddTarget PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    cmp DWORD PTR [ebp+10H], 0
    je RCD_AT_Result
    cmp DWORD PTR [rcd_add_state], 2
    je RCD_AT_Bad
    cmp DWORD PTR [rcd_add_running], 0
    jne RCD_AT_Bad
    mov ecx, DWORD PTR [ebp+08H]
    cmp ecx, 8
    jae RCD_AT_Bad
    cmp DWORD PTR [ebp+0CH], 25
    ja RCD_AT_Bad
    pushfd
    cli
    mov DWORD PTR [rcd_add_target], ecx
    mov eax, DWORD PTR [ebp+0CH]
    mov DWORD PTR [rcd_add_letter], eax
    mov eax, DWORD PTR [rcd_ddb]
    mov DWORD PTR [rcd_add_ddb], eax
    mov eax, DWORD PTR [rcd_child_devnode]
    mov DWORD PTR [rcd_add_devnode], eax
    mov DWORD PTR [rcd_add_seen], 0
    mov DWORD PTR [rcd_add_changed], 0
    mov DWORD PTR [rcd_add_state], 2
    popfd
    push 3000
    push CAAFL_TIMEOUT
    push 0
    push OFFSET32 RCD_AddAppy
    VxDCall _SHELL_CallAtAppyTime
    add esp, 10H
    test eax, eax
    jz RCD_AT_ScheduleFailed
    pushfd
    cli
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_AT_Scheduled
    cmp DWORD PTR [rcd_add_running], 0
    jne RCD_AT_Scheduled
    mov DWORD PTR [rcd_add_event], eax
RCD_AT_Scheduled:
    popfd
    jmp RCD_AT_Result
RCD_AT_ScheduleFailed:
    mov eax, 10001H
    call RCD_AddNoConfig
    mov DWORD PTR [rcd_add_state], eax
RCD_AT_Result:
    mov eax, DWORD PTR [rcd_add_state]
    jmp RCD_AT_Done
RCD_AT_Bad:
    mov eax, 20001H
RCD_AT_Done:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 0CH
RCD_AddTarget ENDP

; EAX = safe failure code on entry; promote to uncertain if CONFIG was seen
; (even if IOS removed that DCB again), or if topology has changed.
RCD_AddNoConfig PROC NEAR
    mov ecx, DWORD PTR [rcd_add_target]
    cmp DWORD PTR [rcd_add_seen], 0
    jne RCD_ANC_Unsafe
    cmp DWORD PTR [rcd_add_changed], 0
    jne RCD_ANC_Unsafe
    cmp DWORD PTR [rcd_target_dcb+ecx*4], 0
    jne RCD_ANC_Unsafe
    cmp DWORD PTR [rcd_config_candidate+ecx*4], 0
    jne RCD_ANC_Unsafe
    ret
RCD_ANC_Unsafe:
    mov eax, 20002H
    ret
RCD_AddNoConfig ENDP

; ECX=target, ESI=expected physical CONFIG DCB, EDX=letter.
; Same physical identity checks as REMOVE, without modifying its mailbox.
; Preserve all caller registers except EAX. Return 1 on match, 0 otherwise.
RCD_AddCheckDcb PROC NEAR
    push ebp
    mov ebp, esp
    push edx
    push ecx
    push ebx
    push edi
    mov ebx, ecx
    test esi, esi
    jz RCD_ACD_Fail
    cmp esi, DWORD PTR [rcd_config_candidate+ebx*4]
    jne RCD_ACD_Fail
    cmp esi, DWORD PTR [rcd_target_dcb+ebx*4]
    jne RCD_ACD_Fail
    cmp edx, 25
    ja RCD_ACD_Fail
    sub esp, 0CH
    mov edi, esp
    mov DWORD PTR [edi], ISP_GET_DCB
    mov DWORD PTR [edi+4], 0
    mov DWORD PTR [edi+8], edx
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+2]
    mov edx, DWORD PTR [edi+4]
    add esp, 0CH
    test eax, eax
    jnz RCD_ACD_Fail
    cmp edx, esi
    jne RCD_ACD_Fail
    cmp esi, DWORD PTR [rcd_config_candidate+ebx*4]
    jne RCD_ACD_Fail
    cmp esi, DWORD PTR [rcd_target_dcb+ebx*4]
    jne RCD_ACD_Fail
    cmp DWORD PTR [esi], esi
    jne RCD_ACD_Fail
    cmp WORD PTR [esi+3EH], 4342H
    jne RCD_ACD_Fail
    mov eax, DWORD PTR [esi+20H]
    and eax, 0C000H
    cmp eax, 0C000H
    jne RCD_ACD_Fail
    movzx eax, BYTE PTR [esi+RCD_DCB_TARGET]
    cmp eax, ebx
    jne RCD_ACD_Fail
    movzx eax, BYTE PTR [esi+RCD_DCB_DRIVE_LETTER]
    cmp eax, DWORD PTR [ebp-4]
    jne RCD_ACD_Fail
    mov eax, 1
    jmp RCD_ACD_Done
RCD_ACD_Fail:
    xor eax, eax
RCD_ACD_Done:
    pop edi
    pop ebx
    pop ecx
    pop edx
    pop ebp
    ret
RCD_AddCheckDcb ENDP

; A scheduled callback must not outlive the VxD. During execution, teardown
; is detected by the postcheck rather than canceling a running IOS service.
RCD_CancelAdd PROC NEAR
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_CA_Done
    mov DWORD PTR [rcd_add_changed], 1
    cmp DWORD PTR [rcd_add_running], 0
    jne RCD_CA_Done
    xor eax, eax
    xchg eax, DWORD PTR [rcd_add_event]
    test eax, eax
    jz RCD_CA_Done
    mov DWORD PTR [rcd_add_state], 20003H
    push eax
    VxDCall _SHELL_CancelAppyTimeEvent
    add esp, 4
RCD_CA_Done:
    ret
RCD_CancelAdd ENDP

RCD_AddAppy PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    mov DWORD PTR [rcd_add_running], 1
    mov DWORD PTR [rcd_add_event], 0
    mov ebx, 20003H
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_AA_Done
    mov eax, 10002H
    test DWORD PTR [ebp+0CH], CAAFL_TIMEOUT
    jnz RCD_AA_NoConfig
    mov eax, DWORD PTR [rcd_add_ddb]
    test eax, eax
    jz RCD_AA_Preflight
    cmp eax, DWORD PTR [rcd_ddb]
    jne RCD_AA_Done
    mov eax, DWORD PTR [rcd_add_devnode]
    test eax, eax
    jz RCD_AA_Preflight
    cmp eax, DWORD PTR [rcd_child_devnode]
    jne RCD_AA_Done

    ; Snapshot all peers (including empty slots), validate live letter
    ; mapping before invoking CONFIGMG. Do not retain a borrowed DCB beyond
    ; this callback or dereference a pointer that is no longer tracked.
    xor ecx, ecx
RCD_AA_Snapshot:
    mov esi, DWORD PTR [rcd_target_dcb+ecx*4]
    cmp esi, DWORD PTR [rcd_config_candidate+ecx*4]
    jne RCD_AA_Preflight
    mov DWORD PTR [rcd_add_peers+ecx*4], esi
    cmp ecx, DWORD PTR [rcd_add_target]
    jne RCD_AA_SnapshotPeer
    test esi, esi
    jnz RCD_AA_Preflight
    jmp RCD_AA_SnapshotNext
RCD_AA_SnapshotPeer:
    test esi, esi
    jz RCD_AA_SnapshotNext
    movzx edx, BYTE PTR [esi+RCD_DCB_DRIVE_LETTER]
    mov DWORD PTR [rcd_add_peerletters+ecx*4], edx
    call RCD_AddCheckDcb
    cmp eax, 1
    jne RCD_AA_Preflight
RCD_AA_SnapshotNext:
    inc ecx
    cmp ecx, 8
    jb RCD_AA_Snapshot

    cmp DWORD PTR [rcd_add_seen], 0
    jne RCD_AA_Preflight
    cmp DWORD PTR [rcd_add_changed], 0
    jne RCD_AA_Preflight
    mov eax, DWORD PTR [rcd_add_ddb]
    cmp eax, DWORD PTR [rcd_ddb]
    jne RCD_AA_Done
    mov eax, DWORD PTR [rcd_add_devnode]
    cmp eax, DWORD PTR [rcd_child_devnode]
    jne RCD_AA_Done

    ; Recheck requested letter in IOS just before starting the scan.
    ; Win32 may have allocated it since the CLI's earlier free-letter check.
    sub esp, 0CH
    mov edi, esp
    mov DWORD PTR [edi], ISP_GET_DCB
    mov DWORD PTR [edi+4], 0
    mov eax, DWORD PTR [rcd_add_letter]
    mov DWORD PTR [edi+8], eax
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+2]
    mov edx, DWORD PTR [edi+4]
    add esp, 0CH
    test eax, eax
    jnz RCD_AA_LetterFree
    test edx, edx
    jnz RCD_AA_Preflight
RCD_AA_LetterFree:
    cmp DWORD PTR [rcd_add_seen], 0
    jne RCD_AA_Preflight
    cmp DWORD PTR [rcd_add_changed], 0
    jne RCD_AA_Preflight

    ; On Win98 DDK this is a cdecl VxD service (DEVNODE, ULONG).
    ; Synchronous CM scan only INSIDE Appy Time; IOCTL/CLI are asynchronous.
    push CM_REENUMERATE_SYNCHRONOUS
    push DWORD PTR [rcd_add_devnode]
    VxDCall _CONFIGMG_Reenumerate_DevNode
    add esp, 8
    mov DWORD PTR [rcd_add_cmresult], eax

    mov ebx, 20004H
    mov eax, DWORD PTR [rcd_add_ddb]
    cmp eax, DWORD PTR [rcd_ddb]
    jne RCD_AA_Done
    mov eax, DWORD PTR [rcd_add_devnode]
    cmp eax, DWORD PTR [rcd_child_devnode]
    jne RCD_AA_Done
    cmp DWORD PTR [rcd_add_changed], 0
    jne RCD_AA_Done
    xor ecx, ecx
RCD_AA_PostPeers:
    cmp ecx, DWORD PTR [rcd_add_target]
    je RCD_AA_PostNext
    mov esi, DWORD PTR [rcd_add_peers+ecx*4]
    cmp esi, DWORD PTR [rcd_target_dcb+ecx*4]
    jne RCD_AA_Done
    cmp esi, DWORD PTR [rcd_config_candidate+ecx*4]
    jne RCD_AA_Done
    test esi, esi
    jz RCD_AA_PostNext
    mov edx, DWORD PTR [rcd_add_peerletters+ecx*4]
    call RCD_AddCheckDcb
    cmp eax, 1
    jne RCD_AA_Done
RCD_AA_PostNext:
    inc ecx
    cmp ecx, 8
    jb RCD_AA_PostPeers

    ; No CONFIG after a completed synchronous scan: no registered DCB,
    ; including the IOS first-enumeration/no-scan case. Safe rollback only
    ; if the live tables also remain empty for the reserved target.
    cmp DWORD PTR [rcd_add_seen], 0
    jne RCD_AA_New
    mov eax, DWORD PTR [rcd_add_cmresult]
    and eax, 0FFFFH
    or eax, 11000H
    jmp RCD_AA_NoConfig
RCD_AA_New:
    mov eax, DWORD PTR [rcd_add_cmresult]
    cmp eax, CR_SUCCESS
    je RCD_AA_CheckNew
    and eax, 0FFFH
    or eax, 21000H
    mov ebx, eax
    jmp RCD_AA_Done
RCD_AA_CheckNew:
    mov ebx, 20005H
    mov ecx, DWORD PTR [rcd_add_target]
    mov esi, DWORD PTR [rcd_config_candidate+ecx*4]
    mov edx, DWORD PTR [rcd_add_letter]
    call RCD_AddCheckDcb
    cmp eax, 1
    jne RCD_AA_Done
    cmp DWORD PTR [rcd_add_changed], 0
    jne RCD_AA_Done
    mov ebx, 1
    jmp RCD_AA_Done
RCD_AA_Preflight:
    mov eax, 10003H
RCD_AA_NoConfig:
    call RCD_AddNoConfig
    mov ebx, eax
RCD_AA_Done:
    pushfd
    cli
    mov DWORD PTR [rcd_add_state], ebx
    mov DWORD PTR [rcd_add_running], 0
    popfd
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
RCD_AddAppy ENDP


;----------------------------------------------------------------------------
; Win95 image-file backend.
;
; These locked wrappers deliberately use the context-independent Ring-0 file
; API.  The file handle returned by R0_OPENCREATFILE is global and can be used
; by later SCSI requests independently of the process that issued MOUNT.
;
; ULONG __stdcall RCD_FileOpen(char *Path, ULONG *SizeOut)
;   return: ring-0 handle, or 0 on error
;----------------------------------------------------------------------------
RCD_FileOpen PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    push ecx
    push edx

    mov esi, DWORD PTR [ebp+08H]
    test esi, esi
    jz RCD_FO_Fail

    ; INT 21h/6Ch-compatible flags:
    ;   access = read-only (0)
    ;   sharing = deny none (4 << 4 = 40h)
    ;   action = open existing, fail if absent (DL=1)
    mov eax, R0_OPENCREATFILE
    mov ebx, 00000040H
    xor ecx, ecx
    ; D68 Win98: match DT347's uncached Ring-0 backing-file open.
    ; DL=1 (open existing); DH=3 (NO_CACHE | NO_COMPRESS).
    mov edx, 00000301H
    VxDCall IFSMgr_Ring0_FileIO
    jc RCD_FO_Fail

    mov edi, eax                    ; preserve ring-0 file handle

    mov ebx, edi
    mov eax, R0_GETFILESIZE
    VxDCall IFSMgr_Ring0_FileIO
    jc RCD_FO_CloseFail

    mov edx, DWORD PTR [ebp+0CH]
    test edx, edx
    jz RCD_FO_CloseFail
    mov DWORD PTR [edx], eax        ; file size

    mov eax, edi                    ; return handle
    jmp RCD_FO_Done

RCD_FO_CloseFail:
    mov ebx, edi
    mov eax, R0_CLOSEFILE
    VxDCall IFSMgr_Ring0_FileIO

RCD_FO_Fail:
    xor eax, eax

RCD_FO_Done:
    pop edx
    pop ecx
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret 8
RCD_FileOpen ENDP

;----------------------------------------------------------------------------
; ULONG __stdcall RCD_FileRead(
;     ULONG Handle, void *Buffer, ULONG Length, ULONG Offset, ULONG *BytesRead)
;   return: 1 success, 0 failure
;----------------------------------------------------------------------------
RCD_FileRead PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    push edx

    mov ebx, DWORD PTR [ebp+08H]
    mov esi, DWORD PTR [ebp+0CH]
    mov ecx, DWORD PTR [ebp+10H]
    mov edx, DWORD PTR [ebp+14H]

    test ebx, ebx
    jz RCD_FR_Fail
    test esi, esi
    jz RCD_FR_Fail

    ; D68 Win98: DT347's filesystem read uses MM READ/WRITE and NO_CACHE
    ; on EVERY read, not only on the opening call.  The Bus supplies a
    ; page-aligned bounce buffer and page-aligned file ranges.
    mov eax, 8100D600H
    VxDCall IFSMgr_Ring0_FileIO
    jc RCD_FR_Fail

    mov edx, DWORD PTR [ebp+18H]
    test edx, edx
    jz RCD_FR_Success
    ; Original Win95 DDK is wrong here: real count is returned in EAX.
    ; Walter Oney's WDM FILEIO erratum and DT347 agree on EAX.
    mov DWORD PTR [edx], eax

RCD_FR_Success:
    mov eax, 1
    jmp RCD_FR_Done

RCD_FR_Fail:
    mov edx, DWORD PTR [ebp+18H]
    test edx, edx
    jz RCD_FR_FailNoStore
    mov DWORD PTR [edx], 0
RCD_FR_FailNoStore:
    xor eax, eax

RCD_FR_Done:
    pop edx
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret 20
RCD_FileRead ENDP

;----------------------------------------------------------------------------
; ULONG __stdcall RCD_FileClose(ULONG Handle)
;   return: 1 success, 0 failure
;----------------------------------------------------------------------------
RCD_FileClose PROC NEAR
    push ebp
    mov ebp, esp
    push ebx

    mov ebx, DWORD PTR [ebp+08H]
    test ebx, ebx
    jz RCD_FC_Fail

    mov eax, R0_CLOSEFILE
    VxDCall IFSMgr_Ring0_FileIO
    jc RCD_FC_Fail

    mov eax, 1
    jmp RCD_FC_Done

RCD_FC_Fail:
    xor eax, eax

RCD_FC_Done:
    pop ebx
    mov esp, ebp
    pop ebp
    ret 4
RCD_FileClose ENDP

;----------------------------------------------------------------------------
; RetroCD strict drive-letter support.
;
; DCB_user_drvlet is a pair of zero-based drive numbers, not ASCII letters.
; For a pinned G: range the value is therefore 0606h.  DCB_TSD_USER_SET tells
; the Win9x TSD that a caller supplied a drive-letter range.  AUTO leaves the
; normal INF/IOS policy untouched.
;----------------------------------------------------------------------------
RCD_PrepareDesiredLetter PROC NEAR
    push ebp
    mov ebp, esp
    push esi
    push ecx
    push edx

    mov esi, DWORD PTR [ebp+08H]
    test esi, esi
    jz RCD_PDL_Done

    mov eax, DWORD PTR [RCD_Interface+24H]
    test eax, eax
    jz RCD_PDL_Done

    movzx ecx, BYTE PTR [esi+RCD_DCB_TARGET]
    push ecx
    call eax
    cmp eax, 25
    ja RCD_PDL_Done

    ; DCB_user_drvlet = {first,last}, both zero-based drive numbers.
    mov ecx, eax
    mov edx, eax
    shl edx, 8
    or ecx, edx
    mov WORD PTR [esi+RCD_DCB_USER_DRVLET], cx
    or WORD PTR [esi+RCD_DCB_TSD_FLAGS], 0010H ; DCB_TSD_USER_SET

RCD_PDL_Done:
    pop edx
    pop ecx
    pop esi
    mov esp, ebp
    pop ebp
    ret 4
RCD_PrepareDesiredLetter ENDP

;----------------------------------------------------------------------------
; Strictly bind a pinned target to its requested drive letter using IOS itself.
;
; ISP_DRIVE_LETTER_PICK with USE_RANGE|USER_ONLY and a one-letter range means
; IOS must return exactly the requested letter or fail.  ISP_ASSOCIATE_DCB then
; binds the physical CD-ROM DCB to that drive number.  AUTO is a no-op so the
; first boot-time drive can still use the normal E..Z policy.
;
; Return EAX=1 on success/AUTO, EAX=0 if the requested letter cannot be bound.
;----------------------------------------------------------------------------
RCD_AssociateDesiredLetter PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov esi, DWORD PTR [ebp+08H]
    test esi, esi
    jz RCD_ADA_Success

    mov eax, DWORD PTR [RCD_Interface+24H]
    test eax, eax
    jz RCD_ADA_Success

    movzx ecx, BYTE PTR [esi+RCD_DCB_TARGET]
    push ecx
    call eax
    cmp eax, 25
    ja RCD_ADA_Success
    mov ebx, eax                            ; requested 0=A .. 25=Z

    ; ISP_pick_drive_letter is 0Ch bytes.
    sub esp, 0CH
    mov edi, esp
    xor eax, eax
    mov DWORD PTR [edi+00H], eax
    mov DWORD PTR [edi+04H], eax
    mov DWORD PTR [edi+08H], eax
    mov WORD PTR [edi+00H], 10H            ; ISP_DRIVE_LETTER_PICK
    mov DWORD PTR [edi+04H], esi           ; physical DCB
    mov BYTE PTR [edi+08H], bl             ; range first
    mov BYTE PTR [edi+09H], bl             ; range last
    mov BYTE PTR [edi+0AH], 09H            ; USER_ONLY | USE_RANGE

    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+02H]
    mov DWORD PTR [rcd_last_isp_result], eax
    test eax, eax
    jnz RCD_ADA_Fail

    ; A pinned range must never silently become another drive letter.
    cmp BYTE PTR [edi+08H], bl
    jne RCD_ADA_Fail

    ; Reuse the same 0Ch for ISP_dcb_associate.
    xor eax, eax
    mov DWORD PTR [edi+00H], eax
    mov DWORD PTR [edi+04H], eax
    mov DWORD PTR [edi+08H], eax
    mov WORD PTR [edi+00H], 06H            ; ISP_ASSOCIATE_DCB
    mov DWORD PTR [edi+04H], esi
    mov BYTE PTR [edi+08H], bl
    mov BYTE PTR [edi+09H], 0              ; flags

    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi+02H]
    mov DWORD PTR [rcd_last_isp_result], eax
    test eax, eax
    jnz RCD_ADA_Fail

    mov BYTE PTR [esi+RCD_DCB_DRIVE_LETTER], bl
    add esp, 0CH

RCD_ADA_Success:
    mov eax, 1
    jmp RCD_ADA_Done

RCD_ADA_Fail:
    add esp, 0CH
    xor eax, eax

RCD_ADA_Done:
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret 4
RCD_AssociateDesiredLetter ENDP

;----------------------------------------------------------------------------
; If the bridge has connected, publish the 17-DWORD PDR state into RCDBUS.
; Backend callback +20h is RetroCD-only diagnostic plumbing for this phase.
;----------------------------------------------------------------------------
RCD_PushDiag PROC NEAR
    ; DT interface +20 is a backend API slot.  Do not hijack it for RetroCD
    ; diagnostics in the baseline port.
    ret
RCD_PushDiag ENDP

;----------------------------------------------------------------------------
; Core DT-like bridge probe.
;
; Input: [esp+4] = AEP pointer
; Return: EAX = 1 on bridge success, 0 on failure.
;
; A failure here does NOT fail AEP_INITIALIZE.  0.42d proved that the driver
; can load cleanly; 0.42e keeps that baseline and exposes bridge status through
; RETROCD STATUS instead of turning every bridge experiment into Code 10.
;----------------------------------------------------------------------------
RCD_TryBridge PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov esi, DWORD PTR [ebp+8]

    ; Child devnode supplied by IOS in AEP_INITIALIZE.
    mov eax, DWORD PTR [esi.AEP_bi_i_hdevnode]
    mov DWORD PTR [rcd_child_devnode], eax
    test eax, eax
    jnz RCD_TB_HaveChild

    mov DWORD PTR [rcd_error], RCD_ERR_GET_PARENT
    jmp RCD_TB_Fail

RCD_TB_HaveChild:
    ; CONFIGMG_Get_Parent(&parent, child, 0)
    lea eax, rcd_parent_devnode
    push 0
    push DWORD PTR [rcd_child_devnode]
    push eax
    VxDCall _CONFIGMG_Get_Parent
    add esp, 0CH

    test eax, eax
    jz RCD_TB_ParentOK

    mov DWORD PTR [rcd_error], RCD_ERR_GET_PARENT
    jmp RCD_TB_Fail

RCD_TB_ParentOK:
    mov DWORD PTR [rcd_stage], RCD_STAGE_PARENT_OK

    ; CONFIGMG_Get_Private_DWord(&private, child, parent, 0)
    lea eax, rcd_private_dword
    push 0
    push DWORD PTR [rcd_parent_devnode]
    push DWORD PTR [rcd_child_devnode]
    push eax
    VxDCall _CONFIGMG_Get_Private_DWord
    add esp, 10H

    test eax, eax
    jz RCD_TB_PrivateOK

    mov DWORD PTR [rcd_error], RCD_ERR_GET_PRIVATE
    jmp RCD_TB_Fail

RCD_TB_PrivateOK:
    ; Recovered DT chain:
    ; private DWORD -> DEVICE_OBJECT -> DRIVER_OBJECT -> FastIoDispatch.
    mov eax, DWORD PTR [rcd_private_dword]
    test eax, eax
    jnz RCD_TB_DeviceOK

    mov DWORD PTR [rcd_error], RCD_ERR_DEVICE_OBJECT
    jmp RCD_TB_Fail

RCD_TB_DeviceOK:
    mov eax, DWORD PTR [eax+08H]
    test eax, eax
    jnz RCD_TB_DriverOK

    mov DWORD PTR [rcd_error], RCD_ERR_DRIVER_OBJECT
    jmp RCD_TB_Fail

RCD_TB_DriverOK:
    mov eax, DWORD PTR [eax+28H]
    mov DWORD PTR [rcd_fastio], eax
    test eax, eax
    jnz RCD_TB_FastIoOK

    mov DWORD PTR [rcd_error], RCD_ERR_FASTIO_NULL
    jmp RCD_TB_Fail

RCD_TB_FastIoOK:
    cmp DWORD PTR [eax], 74H
    je RCD_TB_SizeOK

    mov DWORD PTR [rcd_error], RCD_ERR_FASTIO_SIZE
    jmp RCD_TB_Fail

RCD_TB_SizeOK:
    mov edx, DWORD PTR [eax+70H]
    test edx, edx
    jnz RCD_TB_EntryOK

    mov DWORD PTR [rcd_error], RCD_ERR_BRIDGE_NULL
    jmp RCD_TB_Fail

RCD_TB_EntryOK:
    ; Match D347PRT input interface: 1, 8.  RetroCD uses +08 as an
    ; extension callback for IOS media arrival/removal notification.
    mov DWORD PTR [RCD_Interface+00H], 1
    mov DWORD PTR [RCD_Interface+04H], RCD_DT_UNIT_COUNT
    mov DWORD PTR [RCD_Interface+08H], OFFSET32 RCD_MediaNotify
    mov DWORD PTR [RCD_Interface+0CH], OFFSET32 RCD_GetTargetLetter
    mov DWORD PTR [RCD_Interface+10H], OFFSET32 RCD_FileOpen
    mov DWORD PTR [RCD_Interface+14H], OFFSET32 RCD_FileRead
    mov DWORD PTR [RCD_Interface+18H], OFFSET32 RCD_FileClose
    mov DWORD PTR [RCD_Interface+1CH], 0
    mov DWORD PTR [RCD_Interface+20H], 0
    mov DWORD PTR [RCD_Interface+24H], 0
    mov DWORD PTR [RCD_Interface+28H], OFFSET32 RCD_AsyncReset
    ; DT +2Ch is always republished, including rescan/reconnect.
    mov DWORD PTR [RCD_Interface+2CH], OFFSET32 RCD_AsyncNotify
    mov DWORD PTR [RCD_Interface+30H], 0
    mov DWORD PTR [RCD_Interface+34H], 0
    mov DWORD PTR [RCD_Interface+38H], OFFSET32 RCD_RemoveTarget
    mov DWORD PTR [RCD_Interface+3CH], OFFSET32 RCD_AddTarget
    mov DWORD PTR [RCD_Interface+40H], 0
    mov DWORD PTR [RCD_Interface+44H], 0

    mov DWORD PTR [rcd_bridge_context], 0

    ; DT-shaped five-argument private bridge call:
    ;   (loadHandle, registryDescriptor, 15Bh, interface, &context)
    ; LoadHandle and registry descriptor are deliberately inert in 0.42e;
    ; the transport and object-chain are what this revision proves.
    push OFFSET32 rcd_bridge_context
    push OFFSET32 RCD_Interface
    push RCD_DT_COOKIE
    push OFFSET32 RCD_EmptyUnicode
    push 0
    call edx

    cmp DWORD PTR [rcd_bridge_context], 0
    jne RCD_TB_ContextOK

    mov DWORD PTR [rcd_error], RCD_ERR_BRIDGE_CONTEXT
    jmp RCD_TB_Fail

RCD_TB_ContextOK:
    cmp DWORD PTR [RCD_Interface+1CH], 0
    jne RCD_TB_Success

    mov DWORD PTR [rcd_error], RCD_ERR_BRIDGE_CONNECT
    jmp RCD_TB_Fail

RCD_TB_Success:
    mov DWORD PTR [rcd_stage], RCD_STAGE_BRIDGE_OK
    mov DWORD PTR [rcd_error], RCD_ERR_NONE
    call RCD_PushDiag
    mov eax, 1
    jmp RCD_TB_Done

RCD_TB_Fail:
    xor eax, eax

RCD_TB_Done:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 4
RCD_TryBridge ENDP

;----------------------------------------------------------------------------
; D347PRT 3.47 request path.
;
; This is a semantic port of the original code recovered from d347prt.pdr:
;   - prepare SRB exactly before queueing
;   - ILB enqueue/dequeue and DCB+BBh active byte
;   - ProcessRequest dispatch by SRB.Function 00h/10h/12h
;   - backend call Dispatch(DDB+20h, SRB)
;   - AL=0 synchronous completion path
;   - IOS callback-stack handling and in-function next-IOP loop
;----------------------------------------------------------------------------

RCD_ProcessRequest PROC NEAR
    push ebp
    mov  ebp, esp
    push ebx
    push esi
    mov  esi, DWORD PTR [ebp+08H]          ; current IOP
    push edi
    mov  edi, DWORD PTR [ebp+0CH]          ; physical DCB
    xor  ebx, ebx

RCD_PR_Loop:
    mov eax, DWORD PTR [esi+RCD_IOP_IOR_FLAGS]
    test ah, ah                             ; exact D347PRT sign-bit test
    mov ecx, DWORD PTR [esi+RCD_IOP_CALLDOWN_PTR]
    mov DWORD PTR [ebp+08H], esi            ; current completed IOP
    jns RCD_PR_LegacyLink

    mov edx, DWORD PTR [ecx+08H]
    mov eax, DWORD PTR [esi+RCD_IOP_SRB]
    mov DWORD PTR [eax+RCD_SRB_PRIVATE_44], edx
    mov DWORD PTR [eax+RCD_SRB_PRIVATE_48], 1

    mov cx, WORD PTR [esi+RCD_IOP_LINK_0E]
    mov WORD PTR [esi+RCD_IOP_LINK_0C], cx

    movzx ecx, BYTE PTR [eax+RCD_SRB_FUNCTION]
    sub ecx, ebx
    mov BYTE PTR [eax+RCD_SRB_SCSI_STATUS], bl
    jz RCD_PR_ExecuteScsi                   ; Function 00h

    sub ecx, 10H
    jz RCD_PR_Function10                    ; Function 10h

    sub ecx, 02H
    jz RCD_PR_Function12                    ; Function 12h

    mov BYTE PTR [eax+RCD_SRB_STATUS], 022H
    jmp RCD_PR_PopCallback

RCD_PR_Function12:
    mov BYTE PTR [eax+RCD_SRB_STATUS], 001H
    jmp RCD_PR_PopCallback

RCD_PR_Function10:
    mov BYTE PTR [eax+RCD_SRB_STATUS], 003H
    jmp RCD_PR_PopCallback

RCD_PR_ExecuteScsi:
    ; D347PRT requires the DDB associated with the call-down chain.
    cmp edx, DWORD PTR [rcd_ddb]
    je RCD_PR_HaveDdb

    mov BYTE PTR [eax+RCD_SRB_SCSI_STATUS], 0FFH
    mov BYTE PTR [eax+RCD_SRB_STATUS], 00AH
    jmp RCD_PR_PopCallback

RCD_PR_HaveDdb:
    mov edx, DWORD PTR [edx+20H]            ; backend context, like DT
    ; The original DT PDR reads SRB+40h on completion but never writes it.
    ; Preserve the IOS-owned association instead of overwriting this field.
    push eax                                ; SRB
    push edx                                ; context
    call DWORD PTR [RCD_Interface+1CH]

    test al, al
    jnz RCD_PR_Return                       ; exact DT branch; no invented meaning

RCD_PR_PopCallback:
    mov eax, DWORD PTR [esi+RCD_IOP_CALLBACK_PTR]
    sub eax, RCD_IOP_CB_ENTRY_SIZE
    mov DWORD PTR [ebp+0CH], eax
    mov DWORD PTR [esi+RCD_IOP_CALLBACK_PTR], eax
    jmp RCD_PR_Complete

RCD_PR_LegacyLink:
    mov ecx, DWORD PTR [ecx+0CH]
    mov DWORD PTR [ebp+0CH], ecx
    mov DWORD PTR [esi+RCD_IOP_CALLDOWN_PTR], ecx

RCD_PR_Complete:
    cli
    push edi
    call DWORD PTR [rcd_ilb+RCD_ILB_DEQUEUE_IOP]
    mov esi, eax
    add esp, 4

    cmp esi, ebx
    jne RCD_PR_HaveNext
    mov BYTE PTR [edi+RCD_DCB_ACTIVE_BYTE], bl

RCD_PR_HaveNext:
    sti

    push DWORD PTR [ebp+08H]                ; IOP -- exact DT callback argument
    mov eax, DWORD PTR [ebp+0CH]            ; callback entry
    call DWORD PTR [eax]
    add esp, 4

    cmp esi, ebx
    jne RCD_PR_Loop

RCD_PR_Return:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 8
RCD_ProcessRequest ENDP

;----------------------------------------------------------------------------
; D34: original DT completion-state ABI from d347prt.pdr +290/+340/+35D.
; The Bus calls +2C when a pending request is ready for another check.  PDR
; calls Bus +20 BEFORE decrementing SRB+48.  Bus can reset the count via
; PDR +28 only after its owned request has been finished and released.
; A counter >1 is retried through DT's actual VMM asynchronous timeout.
;----------------------------------------------------------------------------
RCD_AsyncReset PROC NEAR
    mov ecx, DWORD PTR [esp+08H]   ; (Context,Srb)
    test ecx, ecx
    jz RCD_AR_Done
    mov eax, 1
    xchg DWORD PTR [ecx+RCD_SRB_PRIVATE_48], eax
RCD_AR_Done:
    ret 8
RCD_AsyncReset ENDP

RCD_AsyncNotify PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push edx
    mov ebx, DWORD PTR [ebp+0CH]      ; (Context,Srb)
    test ebx, ebx
    jz RCD_AN_Done
    mov edx, 1
    lock xadd DWORD PTR [ebx+RCD_SRB_PRIVATE_48], edx
    inc edx                            ; original DT: only 1->2 enters
    cmp edx, 2
    jne RCD_AN_Done
    push ebx
    call RCD_AsyncDrain
RCD_AN_Done:
    pop edx
    pop ebx
    pop ebp
    ret 8
RCD_AsyncNotify ENDP

; Same VMM callback contract as d347prt.pdr+270: EDX is the saved SRB.
RCD_AsyncTimeout PROC NEAR
    push ecx
    push edx
    call RCD_AsyncDrain
    pop ecx
    ret
RCD_AsyncTimeout ENDP

RCD_AsyncDrain PROC NEAR
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    mov ebx, DWORD PTR [ebp+08H]    ; SRB

    ; DT PDR+290: derive Bus context through SRB+44 -> DDB+20, then call
    ; Bus completion checker (Context,Target) through bridge +20.
    mov edx, DWORD PTR [ebx+RCD_SRB_PRIVATE_44]
    test edx, edx
    jz RCD_AD_Decrement
    mov edx, DWORD PTR [edx+20H]
    mov eax, DWORD PTR [RCD_Interface+20H]
    test eax, eax
    jz RCD_AD_Decrement
    movzx ecx, BYTE PTR [ebx+RCD_SRB_TARGET]
    push ecx                          ; Target
    push edx                          ; Context
    call eax                          ; NTAPI, callee cleans 8 bytes

RCD_AD_Decrement:
    mov eax, -1
    lock xadd DWORD PTR [ebx+RCD_SRB_PRIVATE_48], eax
    dec eax                            ; resulting reference count
    cmp eax, 1
    jle RCD_AD_CountLeOne

    ; Original PDR+2D2: Set_Async_Time_Out(1ms, RCD_AsyncTimeout, Srb).
    ; EAX=time, EDX=reference, ESI=callback, VMM service ID=000100FEh.
    mov eax, 1
    mov edx, ebx
    mov esi, OFFSET32 RCD_AsyncTimeout
    int 20H
    DD 000100FEH
    jmp RCD_AD_Done

RCD_AD_CountLeOne:
    test eax, eax
    jnz RCD_AD_Done                ; not ready: count 2->1, retain IOP

    mov esi, DWORD PTR [ebx+RCD_SRB_PRIVATE_40] ; held IOP
    ; Original IOS initializes this field; RetroCD must not overwrite it.
    mov edi, DWORD PTR [esi+RCD_IOP_PHYSICAL_DCB]
    mov ebx, DWORD PTR [esi+RCD_IOP_CALLBACK_PTR]
    sub ebx, RCD_IOP_CB_ENTRY_SIZE
    mov DWORD PTR [esi+RCD_IOP_CALLBACK_PTR], ebx

    ; Same IOS completion sequence as synchronous RCD_ProcessRequest.
    push esi                         ; completed IOP, preserve across dequeue
    cli
    push edi
    call DWORD PTR [rcd_ilb+RCD_ILB_DEQUEUE_IOP]
    add esp, 4
    mov esi, eax                     ; next IOP, if any
    test esi, esi
    jnz RCD_AD_NextReady
    mov BYTE PTR [edi+RCD_DCB_ACTIVE_BYTE], 0
RCD_AD_NextReady:
    sti
    pop eax                          ; original completed IOP
    push eax
    call DWORD PTR [ebx]            ; IOS callback(IOP)
    add esp, 4
    test esi, esi
    jz RCD_AD_Ack
    push edi
    push esi
    call RCD_ProcessRequest

RCD_AD_Ack:
    ; IOS may free the IOP/SRB in its callback.  Notify Bus using only the
    ; stable bridge context, after the next queued IOP has been dispatched.
    mov eax, DWORD PTR [RCD_Interface+30H]
    test eax, eax
    jz RCD_AD_Done
    push DWORD PTR [rcd_bridge_context]
    call eax
    jmp RCD_AD_Done

RCD_AD_Done:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 4
RCD_AsyncDrain ENDP


RCD_Request PROC NEAR
    mov eax, DWORD PTR [esp+04H]             ; IOP
    mov ecx, DWORD PTR [eax+RCD_IOP_IOR_FLAGS]
    test ch, ch                              ; exact D347PRT sign-bit test
    push esi
    mov esi, DWORD PTR [eax+RCD_IOP_PHYSICAL_DCB]
    jns RCD_RQ_Queue

    ; Exact SRB preparation done by D347PRT before enqueue.
    cmp WORD PTR [eax+RCD_IOP_IOR_FUNC_STATUS], 0FH
    mov ecx, DWORD PTR [eax+RCD_IOP_SRB]
    jne RCD_RQ_NotFunc0F

    mov dx, WORD PTR [ecx+RCD_SRB_FIELD_14]
    mov WORD PTR [eax+RCD_IOP_LINK_0E], dx
    mov WORD PTR [eax+RCD_IOP_LINK_0C], dx

RCD_RQ_NotFunc0F:
    test BYTE PTR [ecx+RCD_SRB_FLAGS], 0C0H
    mov DWORD PTR [ecx+RCD_SRB_DATA_BUFFER], 0
    jz RCD_RQ_Queue

    mov edx, DWORD PTR [eax+RCD_IOP_BUFFER_PTR]
    mov DWORD PTR [ecx+RCD_SRB_DATA_BUFFER], edx
    test BYTE PTR [eax+RCD_IOP_IOR_FLAGS], 02H
    jz RCD_RQ_Queue

    mov edx, DWORD PTR [edx+04H]
    mov DWORD PTR [ecx+RCD_SRB_DATA_BUFFER], edx

RCD_RQ_Queue:
    push esi
    push eax
    call DWORD PTR [rcd_ilb+RCD_ILB_ENQUEUE_IOP]
    add esp, 8

    cli
    mov al, BYTE PTR [esi+RCD_DCB_ACTIVE_BYTE]
    test al, al
    jnz RCD_RQ_Exit

    push esi
    call DWORD PTR [rcd_ilb+RCD_ILB_DEQUEUE_IOP]
    add esp, 4
    test eax, eax
    jz RCD_RQ_Exit

    mov BYTE PTR [esi+RCD_DCB_ACTIVE_BYTE], 1
    sti

    push esi
    push eax
    call RCD_ProcessRequest
    pop esi
    ret

RCD_RQ_Exit:
    sti
    pop esi
    ret
RCD_Request ENDP


; RetroCD-specific eight-byte backend signature at DCB+0A6h.
; Keep the existing D347PRT-compatible AEP_CONFIG_DCB layout unchanged.
RCD_FillDcbBackend PROC NEAR
    mov eax, DWORD PTR [esp+04H]
    mov DWORD PTR [eax+00H], 050444352H      ; "RCDP"
    mov DWORD PTR [eax+04H], 020205452H      ; "RT  "
    ret 4
RCD_FillDcbBackend ENDP

;----------------------------------------------------------------------------
; Minimal asynchronous event handler.
;----------------------------------------------------------------------------
BeginProc RCD_AER, esp

ArgVar AEPPtr, DWORD

    EnterProc
    mov ebx, AEPPtr

    inc DWORD PTR [rcd_aep_count]
    movzx eax, WORD PTR [ebx.AEP_Func]
    mov DWORD PTR [rcd_last_aep], eax
    mov WORD PTR [ebx.AEP_result], AEP_SUCCESS

    cmp ax, AEP_INITIALIZE
    je RCD_AI
    cmp ax, AEP_DEVICE_INQUIRY
    je RCD_DI
    cmp ax, AEP_CONFIG_DCB
    je RCD_CD
    cmp ax, AEP_UNCONFIG_DCB
    je RCD_AEP04
    cmp ax, 05H
    je RCD_AEP05
    cmp ax, 0FH
    je RCD_AEP0F

    ; Original D347PRT leaves unhandled AEPs successful at this dispatcher
    ; level.  Keep the baseline equally conservative.
    jmp RCD_AX

RCD_AI:
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_AI_NoAdd
    mov DWORD PTR [rcd_add_changed], 1
RCD_AI_NoAdd:
    mov DWORD PTR [rcd_stage], RCD_STAGE_AEP_INIT

    ; Exact D347PRT initialization shape:
    ; the bridge/object-chain setup is attempted only once.  XCHG with
    ; memory is atomic on x86, matching the original one-time init guard.
    mov eax, 1
    xchg eax, DWORD PTR [rcd_init_guard]
    test eax, eax
    jnz RCD_AI_BridgeAlreadyInitialized

    push ebx
    call RCD_TryBridge
    test eax, eax
    jnz RCD_AI_BridgeReady

    mov WORD PTR [ebx.AEP_result], 0FFFFH
    jmp RCD_AX

RCD_AI_BridgeAlreadyInitialized:
    ; 0.5 dynamic-target extension.  Original DT keeps a static adapter and
    ; therefore connects the private WDM bridge only once.  RetroCD ADD/REMOVE
    ; can reconnect after actual PnP teardown. RCDBUS drops its PDR
    ; callback pointers during that transition,
    ; so every subsequent AEP_INITIALIZE must republish this PDR instance's
    ; callbacks/interface to the still-loaded backend.
    ;
    ; This does not alter the recovered DDB/SRB request path; it only restores
    ; the private bridge after a real PnP reconnect.
    push ebx
    call RCD_TryBridge
    test eax, eax
    jnz RCD_AI_BridgeReady

    mov WORD PTR [ebx.AEP_result], 0FFFFH
    jmp RCD_AX

RCD_AI_BridgeReady:
    ; D347PRT keeps one 1Ch local ISP packet and reuses it for CREATE_DDB
    ; and, on the duplicate path, ISP_DEALLOC_DDB.
    sub esp, 1CH
    mov edi, esp
    mov [edi].ISP_func, ISP_CREATE_DDB
    mov [edi].ISP_ddb_size, 24H
    mov [edi].ISP_ddb_flags, 0

    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx ecx, [edi].ISP_result
    mov DWORD PTR [rcd_last_isp_result], ecx
    mov edx, [edi].ISP_ddb_ptr             ; candidate DDB

    test edx, edx
    jz RCD_AI_DdbFailWithPacket

    ; D347PRT publishes exactly one DDB.  If another AEP_INITIALIZE races or
    ; repeats after the first one, the newly-created DDB is immediately
    ; deallocated and this INITIALIZE is reported as failed.
    xor eax, eax
    lock cmpxchg DWORD PTR [rcd_ddb], edx
    test eax, eax
    jz RCD_AI_DdbAcceptedWithPacket

    ; Exact duplicate-DDB packet recovered from the original binary:
    ;   +00 = 09h (ISP_DEALLOC_DDB)
    ;   +04 = candidate DDB
    ;   +08 = interface slot +18h
    mov eax, DWORD PTR [RCD_Interface+18H]
    mov DWORD PTR [edi+08H], eax
    mov WORD PTR [edi+00H], 09H
    mov DWORD PTR [edi+04H], edx
    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    add esp, 1CH

    mov DWORD PTR [rcd_error], RCD_ERR_DDB_MISMATCH
    mov WORD PTR [ebx.AEP_result], 0FFFFH
    jmp RCD_AX

RCD_AI_DdbAcceptedWithPacket:
    add esp, 1CH
    mov eax, edx
    mov ecx, DWORD PTR [rcd_bridge_context]
    mov DWORD PTR [eax+20H], ecx

    ; Exact D347PRT post-CREATE_DDB initialization.
    mov BYTE PTR [eax+10H], 1
    mov ecx, DWORD PTR [ebx+17H]
    mov DWORD PTR [eax+18H], ecx
    mov BYTE PTR [ebx+11H], 0FH
    mov BYTE PTR [ebx+12H], 0

    mov DWORD PTR [rcd_stage], RCD_STAGE_DDB_OK
    mov DWORD PTR [rcd_error], RCD_ERR_NONE
    jmp RCD_AX

RCD_AI_InitFail:
    cmp DWORD PTR [rcd_error], RCD_ERR_NONE
    jne RCD_AI_SetFailResult
    mov DWORD PTR [rcd_error], RCD_ERR_BRIDGE_CONTEXT
RCD_AI_SetFailResult:
    mov WORD PTR [ebx.AEP_result], 0FFFFH
    jmp RCD_AX

RCD_AI_DdbFailWithPacket:
    add esp, 1CH

RCD_AI_DdbFail:
    cmp DWORD PTR [rcd_error], RCD_ERR_NONE
    jne RCD_AI_DdbFailResult
    mov DWORD PTR [rcd_error], RCD_ERR_CREATE_DDB
RCD_AI_DdbFailResult:
    mov WORD PTR [ebx.AEP_result], 0FFFFH
    jmp RCD_AX


; Track DCB lifetime for RetroCD media notifications.
RCD_AEP04:
    mov edx, DWORD PTR [ebx+0CH]
    test edx, edx
    jz RCD_AX
    xor ecx, ecx
RCD_AEP04_Loop:
    cmp ecx, 8
    jae RCD_AX
    cmp DWORD PTR [rcd_remove_running], 1
    jne RCD_AEP04_CheckCandidate
    cmp ecx, DWORD PTR [rcd_remove_target]
    jne RCD_AEP04_CheckCandidate
    cmp edx, DWORD PTR [rcd_remove_dcb]
    jne RCD_AEP04_CheckCandidate
    mov DWORD PTR [rcd_remove_unconfig], 1
RCD_AEP04_CheckCandidate:
    cmp DWORD PTR [rcd_config_candidate+ecx*4], edx
    jne RCD_AEP04_CheckTrackedLive
    mov DWORD PTR [rcd_config_candidate+ecx*4], 0
RCD_AEP04_CheckTrackedLive:
    cmp DWORD PTR [rcd_target_dcb+ecx*4], edx
    jne RCD_AEP04_Next
    mov DWORD PTR [rcd_target_dcb+ecx*4], 0
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_AEP04_Next
    mov DWORD PTR [rcd_add_changed], 1
RCD_AEP04_Next:
    inc ecx
    jmp RCD_AEP04_Loop

; Exact D347PRT AEP function 05h handler.
; It validates the event DDB/DCB relationship and returns result=1 on
; mismatch; otherwise the dispatcher-level success result is preserved.
RCD_AEP05:
    mov ecx, ebx
    mov eax, DWORD PTR [rcd_ddb]
    cmp DWORD PTR [ecx+04H], eax
    mov edx, DWORD PTR [ecx+0CH]
    jne RCD_AEP05_Fail
    test BYTE PTR [edx+6DH], 80H
    jz RCD_AEP05_Fail
    mov edx, DWORD PTR [edx+20H]
    cmp DWORD PTR [edx+44H], eax
    je RCD_AX
RCD_AEP05_Fail:
    mov WORD PTR [ecx+02H], 1
    jmp RCD_AX

; Exact D347PRT AEP function 0Fh handler.
; Atomically clears the global DDB if the event refers to that DDB.
RCD_AEP0F:
    mov eax, DWORD PTR [ebx+04H]
    xor ecx, ecx
    mov edx, OFFSET32 rcd_ddb
    lock cmpxchg DWORD PTR [edx], ecx
    jne RCD_AX

    push edi
    mov edi, OFFSET32 rcd_target_dcb
    xor eax, eax
    mov ecx, 8
    rep stosd
    mov edi, OFFSET32 rcd_config_candidate
    mov ecx, 8
    rep stosd
    pop edi
    call RCD_CancelAdd
    call RCD_CancelRemove
    jmp RCD_AX


; D347PRT AEP_DEVICE_INQUIRY.  It sends a real SCSI INQUIRY through the
; backend and copies the resulting 36 bytes to DCB+82h.
RCD_DI:
    inc DWORD PTR [rcd_inquiry_count]

    mov edx, DWORD PTR [ebx.AEP_ddb]
    mov esi, DWORD PTR [ebx.AEP_i_d_dcb]
    xor eax, eax

    cmp DWORD PTR [rcd_ddb], eax
    je RCD_DI_Mismatch
    cmp edx, DWORD PTR [rcd_ddb]
    jne RCD_DI_Mismatch

    cmp BYTE PTR [esi+RCD_DCB_75], al
    jne RCD_DI_Mismatch
    cmp BYTE PTR [esi+RCD_DCB_7D], al
    jne RCD_DI_Mismatch
    cmp BYTE PTR [esi+RCD_DCB_TARGET], 8
    jb RCD_DI_DoInquiry

    mov WORD PTR [ebx.AEP_result], 2
    jmp RCD_DI_Done

RCD_DI_DoInquiry:
    sub esp, 64H
    mov edi, esp                              ; local SRB base
    push 10H
    xor eax, eax
    pop ecx
    rep stosd                                 ; zero 64-byte SRB

    mov edi, esp                              ; SRB base again
    mov WORD PTR [edi+RCD_SRB_LENGTH], 40H
    mov BYTE PTR [edi+RCD_SRB_CDB_LENGTH], 6
    mov al, BYTE PTR [esi+RCD_DCB_TARGET]
    mov BYTE PTR [edi+RCD_SRB_TARGET], al

    lea eax, [esp+40H]                        ; 36-byte inquiry buffer
    mov DWORD PTR [edi+RCD_SRB_DATA_BUFFER], eax
    mov DWORD PTR [edi+RCD_SRB_DATA_LEN], 24H
    mov DWORD PTR [edi+RCD_SRB_FLAGS], 64H
    mov BYTE PTR [edi+RCD_SRB_CDB+0], 12H
    mov BYTE PTR [edi+RCD_SRB_CDB+4], 24H

    push edi
    push DWORD PTR [edx+20H]
    call DWORD PTR [RCD_Interface+1CH]

    mov al, BYTE PTR [edi+RCD_SRB_STATUS]
    and al, 3FH
    cmp al, 01H
    je RCD_DI_Copy
    cmp al, 12H
    je RCD_DI_Copy

    mov WORD PTR [ebx.AEP_result], 1
    add esp, 64H
    jmp RCD_DI_Done

RCD_DI_Copy:
    push esi
    call RCD_PrepareDesiredLetter

    lea edi, [esi+RCD_DCB_INQUIRY_DATA]
    mov ecx, 9
    lea esi, [esp+40H]
    rep movsd
    add esp, 64H
    mov DWORD PTR [rcd_stage], RCD_STAGE_INQUIRY_OK
    jmp RCD_DI_Done

RCD_DI_Mismatch:
    or WORD PTR [ebx.AEP_result], 0FFFFH

RCD_DI_Done:
    jmp RCD_AX


; D347PRT AEP_CONFIG_DCB.
RCD_CD:
    inc DWORD PTR [rcd_config_count]
    mov DWORD PTR [rcd_stage], RCD_STAGE_CONFIG_DCB

    mov esi, DWORD PTR [ebx.AEP_d_c_dcb]
    test esi, esi
    jz RCD_CD_Done

    movzx eax, BYTE PTR [esi+RCD_DCB_TARGET]
    cmp eax, 8
    jae RCD_CD_NoTrack
    cmp DWORD PTR [rcd_add_state], 2
    jne RCD_CD_AddTracked
    cmp eax, DWORD PTR [rcd_add_target]
    jne RCD_CD_AddPeer
    mov DWORD PTR [rcd_add_seen], 1
    jmp RCD_CD_AddTracked
RCD_CD_AddPeer:
    mov DWORD PTR [rcd_add_changed], 1
RCD_CD_AddTracked:
    mov DWORD PTR [rcd_target_dcb+eax*4], esi
    mov DWORD PTR [rcd_config_candidate+eax*4], 0
    mov DWORD PTR [rcd_remove_blocked+eax*4], 0
RCD_CD_NoTrack:
    push esi
    call RCD_PrepareDesiredLetter

    lea eax, [esi+RCD_DCB_BACKEND_A6]
    push eax
    call RCD_FillDcbBackend

    mov BYTE PTR [esi+RCD_DCB_77], 1
    mov DWORD PTR [esi+RCD_DCB_50], 00020000H
    mov BYTE PTR [esi+RCD_DCB_7F], 12H
    xor eax, eax
    mov WORD PTR [esi+RCD_DCB_80], ax
    mov DWORD PTR [esi+RCD_DCB_ACTIVE_BYTE], eax

    ; Exact D347PRT CONFIG_DCB path: the DDB and backend context were
    ; established during AEP_INITIALIZE.  CONFIG_DCB does not republish or
    ; overwrite either of them; it only prepares the DCB and inserts calldown.
RCD_CD_Insert:
    sub esp, SIZE ISP_calldown_insert
    mov edi, esp
    xor eax, eax
    mov WORD PTR [edi].ISP_i_cd_expan_len, ax
    mov WORD PTR [edi].ISP_func, ISP_INSERT_CALLDOWN
    mov DWORD PTR [edi].ISP_i_cd_flags, 00000009H
    mov DWORD PTR [edi].ISP_i_cd_dcb, esi
    mov DWORD PTR [edi].ISP_i_cd_req, OFFSET32 RCD_Request
    mov eax, DWORD PTR [ebx.AEP_ddb]
    mov DWORD PTR [edi].ISP_i_cd_ddb, eax
    mov al, BYTE PTR [ebx.AEP_lgn]
    mov BYTE PTR [edi].ISP_i_cd_lgn, al
    mov BYTE PTR [edi].ISP_pad4, 0

    push edi
    call [rcd_ilb.ILB_Service_rtn]
    add esp, 4
    movzx eax, WORD PTR [edi].ISP_result
    mov DWORD PTR [rcd_last_isp_result], eax
    add esp, SIZE ISP_calldown_insert

    ; CONFIG concerns the port driver's calldown. The TSD owns the
    ; eventual logical drive association (98DDK ISP_ASSOCIATE_DCB).
    ; Remember the physical CONFIG candidate before the optional explicit
    ; letter request. This is not a successful ADD: Appy must still prove
    ; the actual IOS letter maps to exactly this live DCB.
    test eax, eax
    jnz RCD_CD_InsertFailed
    mov eax, DWORD PTR [rcd_ddb]
    test eax, eax
    jz RCD_CD_Done
    cmp DWORD PTR [ebx.AEP_ddb], eax
    jne RCD_CD_Done
    movzx eax, BYTE PTR [esi+RCD_DCB_TARGET]
    cmp eax, 8
    jae RCD_CD_Done
    cmp esi, DWORD PTR [rcd_target_dcb+eax*4]
    jne RCD_CD_Done
    mov DWORD PTR [rcd_config_candidate+eax*4], esi

    ; Keep the exact pinned-letter request, but do not veto CONFIG when
    ; this optional attempt fails. IOS can finish the association itself.
    ; UNCONFIG clears the candidate even if IOS reenters during this call.
    push esi
    call RCD_AssociateDesiredLetter
    jmp RCD_CD_Done

RCD_CD_InsertFailed:
    ; A true port-layer failure: the DDK defines 1 as AEP_DEREGISTER,
    ; not AEP_FAILURE. Never publish a candidate on failed insertion.
    mov WORD PTR [ebx.AEP_result], AEP_FAILURE
RCD_CD_Done:
    jmp RCD_AX

RCD_AX:
    LeaveProc
    Return

EndProc RCD_AER

VXD_LOCKED_CODE_ENDS

;----------------------------------------------------------------------------
; Dynamic initialization.  Keep the working 0.42d acceptance rule.
;----------------------------------------------------------------------------
VXD_ICODE_SEG

BeginProc RCD_INIT

    mov DWORD PTR [rcd_stage], RCD_STAGE_DEVICE_INIT
    mov DWORD PTR [rcd_error], RCD_ERR_NONE

    push OFFSET32 Drv_Reg_Pkt
    VxDCall IOS_Register
    add esp, 4

    movzx eax, Drv_Reg_Pkt.DRP_reg_result
    mov DWORD PTR [rcd_reg_result], eax

    cmp ax, DRP_REMAIN_RESIDENT
    je RCD_IOK
    cmp ax, DRP_MINIMIZE
    je RCD_IOK

    mov DWORD PTR [rcd_error], RCD_ERR_IOS_REGISTER
    call RCD_PushDiag
    stc
    ret

RCD_IOK:
    mov DWORD PTR [rcd_stage], RCD_STAGE_REGISTERED
    call RCD_PushDiag
    clc
    ret

EndProc RCD_INIT

VXD_ICODE_ENDS

END
