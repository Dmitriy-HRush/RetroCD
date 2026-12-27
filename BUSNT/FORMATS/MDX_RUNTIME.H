/* Included only by RCDFILE.C after ReadExact. All I/O and allocations
 * at PASSIVE_LEVEL in the same worker; no platform code in MDX core. */
#ifndef RCD_NT06_MDX_RUNTIME_H
#define RCD_NT06_MDX_RUNTIME_H
static VOID Rcd06MdxFree(RCD06_MDX_RUNTIME *rt)
{
    if(!rt)return;
    if(rt->Multi)RcdMultiFreeRuntime(rt->Multi);
    if(rt->Groups)ExFreePool(rt->Groups);
    if(rt->Buffers)ExFreePool(rt->Buffers);
    if(rt->Dpm)ExFreePool(rt->Dpm);
    ExFreePool(rt);
}
static NTSTATUS Rcd06MdxNew(const RCD_MDX_MOUNT *p,ULONG bytes,
                           RCD06_MDX_RUNTIME **out)
{
    RCD06_MDX_RUNTIME *rt;
    ULONG groups,offset;
    NTSTATUS st=STATUS_INSUFFICIENT_RESOURCES;
    *out=NULL;
    if(!Rcd06MdxWireShape(p,bytes))return STATUS_INVALID_PARAMETER;
    groups=p->TableOffset?p->GroupCount:0;
    rt=(RCD06_MDX_RUNTIME*)ExAllocatePool(NonPagedPool,sizeof(*rt));
    if(!rt)return st;
    RtlZeroMemory(rt,sizeof(*rt));
    if(groups){
        rt->Groups=(RCD_MDX_GROUP*)ExAllocatePool(NonPagedPool,groups*sizeof(*rt->Groups));
        if(!rt->Groups)goto failed;
    }
    if(RcdMdxValidateMount(p,bytes,&rt->Image,rt->Groups,groups)!=RCD_MDX_OK){
        st=STATUS_INVALID_PARAMETER;goto failed;
    }
    if(p->Version==RCD_MDX_MOUNT_DPM_VERSION){
        offset=RcdMdxMountDpmOffset(p);
        rt->DpmBytes=bytes-offset;
        if(!RcdDpmProfileValid((PRCD_DPM_PROFILE)((const UCHAR*)p+offset),
                               rt->DpmBytes,p->SectorCount)){
            st=STATUS_INVALID_PARAMETER;goto failed;
        }
        rt->Dpm=(PRCD_DPM_PROFILE)ExAllocatePool(NonPagedPool,rt->DpmBytes);
        if(!rt->Dpm)goto failed;
        RtlCopyMemory(rt->Dpm,(const UCHAR*)p+offset,rt->DpmBytes);
    }
    if(groups){
        rt->Buffers=(RCD_MDX_U8*)ExAllocatePool(NonPagedPool,2*RCD_MDX_GROUP_BUFFER);
        if(!rt->Buffers)goto failed;
        RcdMdxSetBuffers(&rt->Image,rt->Buffers,rt->Buffers+RCD_MDX_GROUP_BUFFER);
    }
    *out=rt;return STATUS_SUCCESS;
failed:
    Rcd06MdxFree(rt);return st;
}
static int Rcd06MdxReadAt(void *opaque,RCD_MDX_U32 offset,RCD_MDX_U8 *dest,RCD_MDX_U32 bytes);
static NTSTATUS Rcd06MdxMultiNew(const RCD_MDX_MULTI_MOUNT *p,ULONG bytes,RCD06_MDX_RUNTIME **out)
{
    RCD06_MDX_RUNTIME *rt;
    const RCD_MDX_U8 *suffix;
    RCD_MDX_U32 suffixBytes;
    NTSTATUS st=STATUS_INSUFFICIENT_RESOURCES;
    *out=NULL;
    if(!Rcd06MdxMultiWireShape(p,bytes))return STATUS_INVALID_PARAMETER;
    rt=(RCD06_MDX_RUNTIME*)ExAllocatePool(NonPagedPool,sizeof(*rt));
    if(!rt)return st;
    RtlZeroMemory(rt,sizeof(*rt));
    rt->Multi=RcdMultiNewRuntime(p,bytes,Rcd06MdxReadAt);
    if(!rt->Multi){st=STATUS_INVALID_PARAMETER;goto failed;}
    if(RCD_MDX_MULTI_HAS_DPM(p->Version)){
        suffix=RcdMdxMultiDpmSuffix(p,bytes,&suffixBytes);
        if(!suffix || !RcdDpmProfileValid((PRCD_DPM_PROFILE)suffix,suffixBytes,p->LeadOutLba)){
            st=STATUS_INVALID_PARAMETER;goto failed;
        }
        rt->Dpm=(PRCD_DPM_PROFILE)ExAllocatePool(NonPagedPool,suffixBytes);
        if(!rt->Dpm)goto failed;
        rt->DpmBytes=suffixBytes;RtlCopyMemory(rt->Dpm,suffix,suffixBytes);
    }
    *out=rt;return STATUS_SUCCESS;
failed:
    Rcd06MdxFree(rt);return st;
}
static int Rcd06MdxReadAt(void *opaque,RCD_MDX_U32 offset,
                          RCD_MDX_U8 *dest,RCD_MDX_U32 bytes)
{
    ULONG actual;
    return ReadExact((HANDLE)opaque,offset,bytes,dest,&actual)==STATUS_SUCCESS;
}
static NTSTATUS Rcd06MdxCheckFile(const RCD06_MDX_RUNTIME *rt,HANDLE h,
                                const FILE_STANDARD_INFORMATION *info)
{
    UCHAR front[64];
    ULONG footer,length;
    const RCD_MDX_IMAGE *im=rt->Multi?&rt->Multi->Disc->Tracks[0].Image:&rt->Image;
    if(info->EndOfFile.HighPart || info->EndOfFile.LowPart!=im->ImageBytes ||
       im->ImageBytes<0x240U || !Rcd06MdxReadAt(h,0,front,sizeof(front)) ||
       !RcdMdxHasMagic(front) || front[16]!=2 || front[17]>1 ||
       Le32(front+44)!=0xFFFFFFFFUL || Le32(front+52) || Le32(front+60))
        return STATUS_INVALID_PARAMETER;
    footer=Le32(front+48);length=Le32(front+56);
    if(footer>im->ImageBytes || length<80 || length>im->ImageBytes-footer ||
       im->ImageBytes-footer-length<448UL || im->BaseOffset>=footer)
        return STATUS_INVALID_PARAMETER;
    if(rt->Multi)
        return footer==rt->Multi->Disc->FooterOffset?STATUS_SUCCESS:STATUS_INVALID_PARAMETER;
    if(im->TableOffset){
        if(im->TableOffset>=footer)return STATUS_INVALID_PARAMETER;
    }else if(im->SectorCount>(footer-im->BaseOffset)/im->RawSectorBytes)
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}
static NTSTATUS Rcd06MdxRead(PRCD04_SLOT ctx,RCD06_MDX_RUNTIME *rt,HANDLE h,ULONG lba,ULONG bytes,
                             int checkMedia)
{
    ULONG blocks,i,batch,j;
    RCD_MDX_U8 *dest=(RCD_MDX_U8*)ctx->Mail.Data;
    RCD_MDX_IMAGE *im=&rt->Image;
    int rc;
    ctx->Mail.Bytes=0;
    if(!bytes || bytes>RCD04_BYTES || (bytes&2047UL))return STATUS_INVALID_PARAMETER;
    blocks=bytes>>11;
    if(rt->Multi){
        if(lba>=rt->Multi->Disc->LeadOutLba ||
           blocks>rt->Multi->Disc->LeadOutLba-lba)return STATUS_INVALID_PARAMETER;
        for(i=0;i<blocks;++i){
            rc=RcdMultiReadData(rt->Multi,lba+i,dest+i*2048UL,h);
            if(rc==RCD_MDX_MAPPED_ERROR && checkMedia)return ReadMediumError(ctx,lba+i);
            if(rc!=RCD_MDX_OK){
                rt->Multi->Reader.Image.CacheValid=0;
                return STATUS_IO_DEVICE_ERROR;
            }
        }
        ctx->Mail.Bytes=bytes;return STATUS_SUCCESS;
    }
    if(lba>=im->SectorCount || blocks>im->SectorCount-lba)return STATUS_INVALID_PARAMETER;
    /* For protected/metadata-bearing media keep reads sector-granular.
     * Actual timing and EDC/ECC policies are not enabled in NT06g. */
    if(!rt->Dpm && !im->TableOffset && im->RawSectorBytes==2048U){
        rc=RcdMdxReadFlatBlocks(im,lba,blocks,dest,h,Rcd06MdxReadAt);
        if(rc==RCD_MDX_OK){ctx->Mail.Bytes=bytes;return STATUS_SUCCESS;}
    }
    i=0;
    while(i<blocks){
        if(!rt->Dpm && !im->TableOffset && im->RawSectorBytes==2144U){
            batch=blocks-i;
            if(batch>RCD_MDX_STRIDE2144_BATCH_SECTORS)
                batch=RCD_MDX_STRIDE2144_BATCH_SECTORS;
            rc=RcdMdxReadStride2144Blocks(im,lba+i,batch,dest+i*2048UL,
                                         ctx->RawBatch,sizeof(ctx->RawBatch),h,Rcd06MdxReadAt);
            if(rc==RCD_MDX_OK){
                if(checkMedia)
                    for(j=0;j<batch;++j)
                        if(RcdSectorErrorMdxCooked(im,dest+(i+j)*2048UL))
                            return ReadMediumError(ctx,lba+i+j);
                i+=batch;continue;
            }
        }
        rc=RcdMdxReadSector(im,lba+i,dest+i*2048UL,h,Rcd06MdxReadAt,RcdMdxInflateRaw);
        if(rc!=RCD_MDX_OK){
            im->CacheValid=0; /* a failed refill may have modified old cache */
            return rc==RCD_MDX_IO?STATUS_IO_DEVICE_ERROR:STATUS_INVALID_PARAMETER;
        }
        if(checkMedia && RcdSectorErrorMdxCooked(im,dest+i*2048UL))
            return ReadMediumError(ctx,lba+i);
        ++i;
    }
    ctx->Mail.Bytes=bytes;return STATUS_SUCCESS;
}

/* Called only by the existing PASSIVE_LEVEL worker. Same cache and
 * physical addressing as READ(10/12), no second MDX decoder. */
static NTSTATUS Rcd06MdxReadSub(PRCD04_SLOT ctx,RCD06_MDX_RUNTIME *rt,HANDLE h,ULONG lba)
{
    int rc;
    ctx->Mail.Bytes=0;
    if(!rt || !h)return STATUS_INVALID_PARAMETER;
    if(rt->Multi)
        rc=RcdMultiReadSub(rt->Multi,lba,(RCD_MDX_U8*)ctx->Mail.Data,h);
    else{
        rc=RcdMdxReadSub(&rt->Image,lba,(RCD_MDX_U8*)ctx->Mail.Data,h,
                         Rcd06MdxReadAt,RcdMdxInflateRaw);
        if(rc!=RCD_MDX_OK)rt->Image.CacheValid=0;
    }
    if(rc!=RCD_MDX_OK)return STATUS_IO_DEVICE_ERROR;
    RcdSub96Deinterleave((const UCHAR*)ctx->Mail.Data,(UCHAR*)ctx->Mail.Data);
    ctx->Mail.Bytes=96UL;
    return STATUS_SUCCESS;
}
#endif

