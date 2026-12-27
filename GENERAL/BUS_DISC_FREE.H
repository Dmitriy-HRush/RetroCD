/* RetroCD 0.82gd3: shared RcdFreeDiscMap. Both platform behaviors are preserved. */
#ifndef RCD_GD3_RCDFREEDISCMAP_H
#define RCD_GD3_RCDFREEDISCMAP_H
#if defined(RCD_GD3_BUS95) == defined(RCD_GD3_BUS98)
#error Select exactly one RCD_GD3_BUS95 / RCD_GD3_BUS98
#endif
static VOID
RcdFreeDiscMap(ULONG Target)
{
    RCD_MDX_MULTI_RUNTIME *rt;
    if (Target >= RCD_DT_UNIT_COUNT)
        return;

    if (gRcdUnits[Target].DiscMap != NULL) {
#if defined(RCD_GD3_BUS95)
#else /* RCD_GD3_BUS98 */
        /* MountedImageType can already be cleared during eject. Use the
         * runtime's exact magic and DiscMapBytes==0 to own suballocations. */
#endif
        rt=(RCD_MDX_MULTI_RUNTIME *)gRcdUnits[Target].DiscMap;
        if (gRcdUnits[Target].DiscMapBytes==0 &&
            rt->Magic==RCD_MDX_MULTI_RUNTIME_MAGIC)
            RcdMultiFreeRuntime(rt);
        else
            ExFreePool(gRcdUnits[Target].DiscMap);
        gRcdUnits[Target].DiscMap = NULL;
    }
    gRcdUnits[Target].DiscMapBytes = 0;
    RcdDpmDetachUnit(&gRcdUnits[Target]);
}
#endif
