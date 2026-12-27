/* Worker-only original PW96 retrieval. Existing platform transport. */
#ifndef RCD_BUS_SUB_READ_H
#define RCD_BUS_SUB_READ_H
#if defined(RCD_SUB_BUS95) == defined(RCD_SUB_BUS98)
#error Select one SUB transport
#endif
static NTSTATUS RcdBusReadSub(PRCD_UNIT_STATE unit,ULONG lba,PUCHAR sub96
#if defined(RCD_SUB_BUS98)
                               ,PRCD_R0_PAGE_CACHE page
#endif
                               )
{
    ULONG off=0,fi=0,size=0,handle;
    int source,rc;
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_MULTI_RUNTIME *multi;
#if defined(RCD_SUB_BUS95)
    RCD_MDX_READ_CONTEXT95 io;
    ULONG actual=0;
#else
    RCD_MDX_READ_CONTEXT io;
    NTSTATUS st;
#endif
    source=RcdBusSubSource(unit,lba,&off,&fi,&size);
    if(source==RCD_BUS_SUB_NONE)return STATUS_DEVICE_NOT_READY;
#if defined(RCD_SUB_BUS98)
    st=RcdWindowPageReady98(page);
    if(!NT_SUCCESS(st))return st;
#endif
    if(source==RCD_BUS_SUB_CCD || source==RCD_BUS_SUB_MDS){
#if defined(RCD_SUB_BUS95)
        handle=source==RCD_BUS_SUB_CCD?unit->CcdSubHandle:unit->CueFileHandles[fi];
        if(!handle || !gRcdFileRead)return STATUS_DEVICE_NOT_READY;
        if(!gRcdFileRead(handle,sub96,96UL,off,&actual) || actual!=96UL)
            return STATUS_END_OF_FILE;
#else
        handle=source==RCD_BUS_SUB_CCD?unit->CcdSubHandle:unit->CueR0Handles[fi];
        if(!handle)return STATUS_DEVICE_NOT_READY;
        st=RcdReadR0Aligned(handle,size,off,sub96,96UL,page);
        if(!NT_SUCCESS(st))return st;
#endif
    }else{
#if defined(RCD_SUB_BUS95)
        io.Handle=unit->IsoRingHandle;
#else
        io.Handle=unit->IsoR0Handle;io.PageCache=page;
#endif
        if(!io.Handle)return STATUS_DEVICE_NOT_READY;
        if(source==RCD_BUS_SUB_MULTI){
            multi=(RCD_MDX_MULTI_RUNTIME*)unit->DiscMap;
            io.FileBytes=multi->Disc->ImageBytes;
            rc=RcdMultiReadSub(multi,lba,sub96,&io);
        }else{
            mdx=(PRCD_MDX_RUNTIME)unit->DiscMap;
            io.FileBytes=mdx->Image.ImageBytes;
#if defined(RCD_SUB_BUS95)
            rc=RcdMdxReadSub(&mdx->Image,lba,sub96,&io,RcdMdxRingRead95,RcdMdxInflateRaw);
#else
            rc=RcdMdxReadSub(&mdx->Image,lba,sub96,&io,RcdMdxRingRead98,RcdMdxInflateRaw);
#endif
            if(rc!=RCD_MDX_OK)mdx->Image.CacheValid=0;
        }
        if(rc!=RCD_MDX_OK)return STATUS_END_OF_FILE;
    }
    if(source!=RCD_BUS_SUB_CCD)RcdSub96Deinterleave(sub96,sub96);
    return STATUS_SUCCESS;
}
#endif
