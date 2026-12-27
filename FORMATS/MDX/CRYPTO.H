#ifndef RCDMDX_CRYPTO_H
#define RCDMDX_CRYPTO_H

#include "IMAGE.H"

/* Decode the MDX metadata in isolation from Win9x APIs. The caller supplies
 * a seek-and-read callback and a buffer for the restored MDS descriptor.
 * This decoder supports the AES-256/RIPEmd160 variant used by test images;
 * unknown header variants fail closed. No TrueCrypt/mdsx code is used here.
 */
int RcdMdxDecodeDescriptor(RCD_MDX_READ_AT readAt, void *opaque,
                           RCD_MDX_U32 imageBytes, RCD_MDX_U8 *descriptor,
                           RCD_MDX_U32 descriptorCapacity,
                           RCD_MDX_U32 *descriptorBytes);

/* External MDS v2.x: header[44] points to a 512-byte key record and
 * encrypted zlib metadata starts at offset 48. Same authenticated AES
 * metadata codec as MDX, but a different on-disk envelope. */
int RcdMdsV2DecodeDescriptor(RCD_MDX_READ_AT readAt, void *opaque,
                             RCD_MDX_U32 mdsBytes, RCD_MDX_U8 *descriptor,
                             RCD_MDX_U32 descriptorCapacity,
                             RCD_MDX_U32 *descriptorBytes);

/* For compressed MDX, read the zlib-wrapped group table directly from
 * the image. tableCapacity must cover image->GroupCount * 2 bytes.
 * The caller builds the compact index with RcdMdxBuildIndex afterwards.
 */
int RcdMdxDecodeGroupTable(RCD_MDX_READ_AT readAt, void *opaque,
                            const RCD_MDX_IMAGE *image,
                            RCD_MDX_U8 *table, RCD_MDX_U32 tableCapacity,
                            RCD_MDX_U8 *compressed,
                            RCD_MDX_U32 compressedCapacity);

#endif
