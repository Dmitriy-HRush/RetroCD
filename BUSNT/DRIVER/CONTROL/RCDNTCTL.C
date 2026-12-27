/* Separate legacy NT4 control device. Fixed protocol, privileged caller. */
#include <ntddk.h>
#include "..\CONTROL_ABI.H"
#include "../../../RCD_RELEASE.H"
#include "../../../GENERAL/RCDDISC.H"
#include "../../../GENERAL/RCD_CONTROL_CODES.H"
#if !RCD_RELEASE_BUILD
__declspec(dllimport) ULONG __cdecl RcdFileQControlAt(ULONG target,ULONG code,RCD_Q_STATUS *q);
#endif
#include "../../FORMATS/CUE_CONTROL.H"
#include "../../FORMATS/MDX_CONTROL.H"
__declspec(dllimport) ULONG __cdecl RcdFileMountMdxMultiAt(ULONG target,const RCD_MDX_MULTI_MOUNT *request,ULONG bytes,RCD04_REPLY *reply);
__declspec(dllimport) ULONG __cdecl RcdFileMountMdxAt(ULONG target,const RCD_MDX_MOUNT *request,ULONG bytes,RCD04_REPLY *reply);
#include "../AUDIO_BRIDGE.H"
__declspec(dllimport) ULONG __cdecl RcdFileMountCueAt(ULONG target,const RCD06_CUE_REQUEST *request,ULONG bytes,RCD04_REPLY *reply);
__declspec(dllimport) ULONG __cdecl RcdFileControlBAt(ULONG target,const RCD04_REQUEST *request,RCD04_REPLY *reply);
/* Historical export exists on NT4; original DDK declaration/link to test.
 * Declare explicitly for older headers that do not expose it. */
NTKERNELAPI BOOLEAN SeSinglePrivilegeCheck(LUID PrivilegeValue,KPROCESSOR_MODE PreviousMode);
static BOOLEAN Authorized(PIRP irp)
{
    LUID privilege;
    privilege.LowPart=10;privilege.HighPart=0; /* SeLoadDriverPrivilege */
    return SeSinglePrivilegeCheck(privilege,irp->RequestorMode);
}
static NTSTATUS Complete(PIRP irp,NTSTATUS status,ULONG bytes)
{
    irp->IoStatus.Status=status;irp->IoStatus.Information=bytes;
    IoCompleteRequest(irp,IO_NO_INCREMENT);return status;
}
static NTSTATUS Reject(PDEVICE_OBJECT dev,PIRP irp)
{
    (void)dev;return Complete(irp,STATUS_INVALID_DEVICE_REQUEST,0);
}
static NTSTATUS OpenClose(PDEVICE_OBJECT dev,PIRP irp)
{
    PIO_STACK_LOCATION sp=IoGetCurrentIrpStackLocation(irp);
    ULONG i;
    (void)dev;
    if(sp->MajorFunction==IRP_MJ_CLEANUP)
        for(i=0;i<RCD04_SLOT_COUNT;++i)RcdFileAudioControlAt(i,0,sp->FileObject,NULL);
    if(sp->MajorFunction==IRP_MJ_CREATE){
        if(sp->FileObject->FileName.Length)return Complete(irp,STATUS_OBJECT_NAME_INVALID,0);
        if(!Authorized(irp))return Complete(irp,STATUS_ACCESS_DENIED,0);
    }
    return Complete(irp,STATUS_SUCCESS,0);
}
static NTSTATUS Control(PDEVICE_OBJECT dev,PIRP irp)
{
    PIO_STACK_LOCATION sp=IoGetCurrentIrpStackLocation(irp);
    RCD04_REQUEST *q;
    RCD04_REPLY *r;
    RCD04_REQUEST request;
    NTSTATUS st;
    ULONG target=*(ULONG*)dev->DeviceExtension;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL || !Authorized(irp))
        return Complete(irp,STATUS_ACCESS_DENIED,0);
    {
        ULONG code=sp->Parameters.DeviceIoControl.IoControlCode;
#if !RCD_RELEASE_BUILD
        if(code==IOCTL_RCD_Q_STATUS || code==IOCTL_RCD_Q_CLEAR){
            ULONG outBytes=code==IOCTL_RCD_Q_STATUS?sizeof(RCD_Q_STATUS):0;
            RCD_Q_STATUS *qs=(RCD_Q_STATUS*)irp->AssociatedIrp.SystemBuffer;
            if(!qs || sp->Parameters.DeviceIoControl.InputBufferLength!=sizeof(*qs) ||
               sp->Parameters.DeviceIoControl.OutputBufferLength<outBytes)
                return Complete(irp,STATUS_INVALID_PARAMETER,0);
            st=(NTSTATUS)RcdFileQControlAt(target,code,qs);
            return Complete(irp,st,st==STATUS_SUCCESS?outBytes:0);
        }
#endif
        if(code==IOCTL_RCD_AUDIO_REGISTER || code==IOCTL_RCD_AUDIO_POLL ||
           code==IOCTL_RCD_AUDIO_REPORT || code==RCD06_AUDIO_MAP_IOCTL){
            ULONG outBytes=code==IOCTL_RCD_AUDIO_POLL?sizeof(RCD_AUDIO_MESSAGE):
                code==RCD06_AUDIO_MAP_IOCTL?sizeof(RCD06_CUE_REQUEST):0;
            RCD_AUDIO_MESSAGE *msg=(RCD_AUDIO_MESSAGE*)irp->AssociatedIrp.SystemBuffer;
            if(!msg || sp->Parameters.DeviceIoControl.InputBufferLength!=sizeof(*msg) ||
               sp->Parameters.DeviceIoControl.OutputBufferLength<outBytes)
                return Complete(irp,STATUS_INVALID_PARAMETER,0);
            st=(NTSTATUS)(code==RCD06_AUDIO_MAP_IOCTL?
                RcdFileAudioMapAt(msg->Target,sp->FileObject,msg,msg):
                RcdFileAudioControlAt(msg->Target,code,sp->FileObject,msg));
            return Complete(irp,st,st==STATUS_SUCCESS?outBytes:0);
        }
    }
    if(sp->Parameters.DeviceIoControl.IoControlCode==RCD06_MDX_MULTI_IOCTL){
        ULONG bytes=sp->Parameters.DeviceIoControl.InputBufferLength;
        r=(RCD04_REPLY*)irp->AssociatedIrp.SystemBuffer;
        if(!r || sp->Parameters.DeviceIoControl.OutputBufferLength<sizeof(*r) ||
           !Rcd06MdxMultiWireShape((const RCD_MDX_MULTI_MOUNT*)r,bytes))
            return Complete(irp,STATUS_INVALID_PARAMETER,0);
        st=(NTSTATUS)RcdFileMountMdxMultiAt(target,(const RCD_MDX_MULTI_MOUNT*)r,bytes,r);
        return Complete(irp,st,st==STATUS_SUCCESS?sizeof(*r):0);
    }
    if(sp->Parameters.DeviceIoControl.IoControlCode==RCD06_MDX_IOCTL){
        ULONG bytes=sp->Parameters.DeviceIoControl.InputBufferLength;
        r=(RCD04_REPLY*)irp->AssociatedIrp.SystemBuffer;
        if(!r || sp->Parameters.DeviceIoControl.OutputBufferLength<sizeof(*r) ||
           !Rcd06MdxWireShape((const RCD_MDX_MOUNT*)r,bytes))
            return Complete(irp,STATUS_INVALID_PARAMETER,0);
        st=(NTSTATUS)RcdFileMountMdxAt(target,(const RCD_MDX_MOUNT*)r,bytes,r);
        return Complete(irp,st,st==STATUS_SUCCESS?sizeof(*r):0);
    }
    if(sp->Parameters.DeviceIoControl.IoControlCode==RCD06_CUE_IOCTL){
        ULONG bytes=sp->Parameters.DeviceIoControl.InputBufferLength;
        if(bytes<sizeof(RCD06_CUE_REQUEST) || bytes>RCD06_CUE_WIRE_MAX ||
           sp->Parameters.DeviceIoControl.OutputBufferLength<sizeof(RCD04_REPLY) ||
           !irp->AssociatedIrp.SystemBuffer)
            return Complete(irp,STATUS_INVALID_PARAMETER,0);
        /* Worker copies request before writing overlapping reply. */
        r=(RCD04_REPLY*)irp->AssociatedIrp.SystemBuffer;
        st=(NTSTATUS)RcdFileMountCueAt(target,(const RCD06_CUE_REQUEST*)r,bytes,r);
        return Complete(irp,st,st==STATUS_SUCCESS?sizeof(*r):0);
    }
    if(sp->Parameters.DeviceIoControl.IoControlCode!=RCD04_IOCTL ||
       sp->Parameters.DeviceIoControl.InputBufferLength!=sizeof(RCD04_REQUEST) ||
       sp->Parameters.DeviceIoControl.OutputBufferLength<sizeof(RCD04_REPLY) ||
       !irp->AssociatedIrp.SystemBuffer)
        return Complete(irp,STATUS_INVALID_PARAMETER,0);
    q=(RCD04_REQUEST*)irp->AssociatedIrp.SystemBuffer;
    if(q->Abi!=RCD04_ABI || q->Operation>RCD04_UNMOUNT)
        return Complete(irp,STATUS_INVALID_PARAMETER,0);
    RtlCopyMemory(&request,q,sizeof(request));
    r=(RCD04_REPLY*)q;
    RtlZeroMemory(r,sizeof(*r));
    st=(NTSTATUS)RcdFileControlBAt(target,&request,r);
    return Complete(irp,st,st==STATUS_SUCCESS?sizeof(*r):0);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry)
{
    static WCHAR *names[RCD04_SLOT_COUNT]={RCD04_DEVICE,RCD04_DEVICE_SECOND,RCD04_DEVICE_THIRD,RCD04_DEVICE_FOURTH};
    static WCHAR *links[RCD04_SLOT_COUNT]={RCD04_LINK,RCD04_LINK_SECOND,RCD04_LINK_THIRD,RCD04_LINK_FOURTH};
    UNICODE_STRING name,link;
    PDEVICE_OBJECT devices[RCD04_SLOT_COUNT],dev;
    NTSTATUS st;
    ULONG i,j;
    (void)registry;
    for(i=0;i<=IRP_MJ_MAXIMUM_FUNCTION;i++)driver->MajorFunction[i]=Reject;
    driver->MajorFunction[IRP_MJ_CREATE]=OpenClose;
    driver->MajorFunction[IRP_MJ_CLOSE]=OpenClose;
    driver->MajorFunction[IRP_MJ_CLEANUP]=OpenClose;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL]=Control;
    for(i=0;i<RCD04_SLOT_COUNT;++i){
        RtlInitUnicodeString(&name,names[i]);
        RtlInitUnicodeString(&link,links[i]);
        st=IoCreateDevice(driver,sizeof(ULONG),&name,FILE_DEVICE_UNKNOWN,0,FALSE,&dev);
        if(st!=STATUS_SUCCESS)goto failed;
        *(ULONG*)dev->DeviceExtension=i;
        st=IoCreateSymbolicLink(&link,&name);
        if(st!=STATUS_SUCCESS){IoDeleteDevice(dev);goto failed;}
        devices[i]=dev;
    }
    for(j=0;j<RCD04_SLOT_COUNT;++j)devices[j]->Flags&=~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
failed:
    while(i){
        --i;RtlInitUnicodeString(&link,links[i]);
        IoDeleteSymbolicLink(&link);IoDeleteDevice(devices[i]);
    }
    return st;
}
