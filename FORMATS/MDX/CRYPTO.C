#include "CRYPTO.H"
#include "BYTES.H"
#include "INFLATE.H"
#include "../../THIRD_PARTY/aes.h"
#include "../../THIRD_PARTY/ripemd-160.h"
#include <string.h>
#include <stdlib.h>

/* The MDX transform is described here as independent byte-level operations.
 * AES: tiny-AES-c (Unlicense); RIPEMD-160: RHash (BSD-0).
 * This file is original RetroCD code and uses neither mdsx nor TrueCrypt.
 */

static RCD_MDX_U32 mdx_crc(const RCD_MDX_U8 *bytes, unsigned length)
{
    RCD_MDX_U32 crc = 0xffffffffU;
    unsigned i, j;
    for (i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    }
    return ~crc;
}

static RCD_MDX_U32 mdx_edc64(const RCD_MDX_U8 *bytes)
{
    RCD_MDX_U32 edc = 0;
    unsigned i, j;
    for (i = 0; i < 64; ++i) {
        edc ^= bytes[i];
        for (j = 0; j < 8; ++j)
            edc = (edc >> 1) ^ ((edc & 1U) ? 0xd8018001U : 0U);
    }
    return edc;
}

static void mdx_password(const RCD_MDX_U8 *salt, RCD_MDX_U8 out[64])
{
    RCD_MDX_U32 state = mdx_edc64(salt) ^ 0x567372ffU;
    RCD_MDX_U32 value;
    unsigned i, j;
    memcpy(out, salt, 64);
    for (i = 0; i < 64; i += 4) {
        state = state * 0x35e85a6dU + 0x1548dce9U;
        value = RcdMdxLe32(out + i) ^ state ^ 0xec564717U;
        for (j = 0; j < 4; ++j) {
            out[i + j] = (RCD_MDX_U8)(value >> (8 * j));
            if (out[i + j] == 0)
                out[i + j] = 0x5f;
        }
    }
}

static void mdx_hmac(const RCD_MDX_U8 *key, unsigned keyLen,
                     const RCD_MDX_U8 *data, unsigned dataLen,
                     RCD_MDX_U8 output[20])
{
    RCD_MDX_U8 ipad[64], opad[64], inner[20];
    ripemd160_ctx ctx;
    unsigned i;
    memset(ipad, 0x36, sizeof(ipad));
    memset(opad, 0x5c, sizeof(opad));
    for (i = 0; i < keyLen; ++i) {
        ipad[i] ^= key[i];
        opad[i] ^= key[i];
    }
    rhash_ripemd160_init(&ctx);
    rhash_ripemd160_update(&ctx, ipad, sizeof(ipad));
    rhash_ripemd160_update(&ctx, data, dataLen);
    rhash_ripemd160_final(&ctx, inner);
    rhash_ripemd160_init(&ctx);
    rhash_ripemd160_update(&ctx, opad, sizeof(opad));
    rhash_ripemd160_update(&ctx, inner, sizeof(inner));
    rhash_ripemd160_final(&ctx, output);
}

static void mdx_derive(const RCD_MDX_U8 salt[64],
                       const RCD_MDX_U8 password[64],
                       RCD_MDX_U8 derived[64])
{
    RCD_MDX_U8 input[68], u[20], t[20];
    unsigned block, k, iteration, take, i;
    memcpy(input, salt, 64);
    for (block = 1; block <= 4; ++block) {
        input[64] = input[65] = input[66] = 0;
        input[67] = (RCD_MDX_U8)block;
        mdx_hmac(password, 64, input, 68, u);
        memcpy(t, u, sizeof(t));
        for (iteration = 1; iteration < 2000; ++iteration) {
            mdx_hmac(password, 64, u, sizeof(u), u);
            for (i = 0; i < sizeof(t); ++i)
                t[i] ^= u[i];
        }
        k = (block - 1) * 20;
        take = (k + 20 > 64) ? 64 - k : 20;
        memcpy(derived + k, t, take);
    }
}

static void mdx_decrypt(RCD_MDX_U8 *buffer, unsigned length,
                        const RCD_MDX_U8 *material)
{
    struct AES_ctx ctx;
    RCD_MDX_U8 prev[16], crypt[16], block[16];
    unsigned i, j;
    AES_init_ctx(&ctx, material + 32);
    for (i = 0; i < length; i += 16) {
        /* MDX encrypts the metadata payload in independent 512-byte
         * units.  Each unit starts with the SAME CBC IV; the previous
         * ciphertext must not chain across a unit boundary.  Short
         * v2.0 descriptors hid this bug because they fit in one unit. */
        if ((i & 511U) == 0)
            memcpy(prev, material, sizeof(prev));
        for (j = 0; j < 16; ++j)
            crypt[j] = buffer[i + j] ^ material[8 + (j & 7)];
        memcpy(block, crypt, sizeof(block));
        AES_ECB_decrypt(&ctx, block);
        for (j = 0; j < 16; ++j)
            buffer[i + j] = block[j] ^ prev[j];
        memcpy(prev, crypt, sizeof(prev));
    }
}


/* Descriptor metadata is often larger than one encrypted 2048-byte block:
 * MDS v2 DPM records can contain thousands of measurements. Avoid a large
 * local stack buffer on Win9x; allocate only after validating the on-disk
 * bounds. Both standalone MDS v2 and embedded MDX share this path. */
#define RCD_MDX_MAX_ENCRYPTED_DESCRIPTOR 65536U

static int mdx_inflate_encrypted_descriptor(
    RCD_MDX_READ_AT readAt, void *opaque,
    RCD_MDX_U32 offset, RCD_MDX_U32 compressedBytes,
    const RCD_MDX_U8 *material,
    RCD_MDX_U8 *dest, RCD_MDX_U32 destBytes)
{
    RCD_MDX_U8 *encrypted;
    int status;
    if (compressedBytes < 16U ||
        (compressedBytes & 15U) != 0 ||
        compressedBytes > RCD_MDX_MAX_ENCRYPTED_DESCRIPTOR)
        return RCD_MDX_UNSUPPORTED;
    encrypted = (RCD_MDX_U8 *)malloc((size_t)compressedBytes);
    if (!encrypted)
        return RCD_MDX_BOUNDS;
    if (!readAt(opaque, offset, encrypted, compressedBytes))
        status = RCD_MDX_IO;
    else {
        mdx_decrypt(encrypted, (unsigned)compressedBytes, material);
        status = RcdMdxInflateZlib(encrypted, compressedBytes,
                                    dest, destBytes) ?
                 RCD_MDX_OK : RCD_MDX_INFLATE;
    }
    free(encrypted);
    return status;
}

int RcdMdxDecodeDescriptor(RCD_MDX_READ_AT readAt, void *opaque,
                           RCD_MDX_U32 imageBytes, RCD_MDX_U8 *descriptor,
                           RCD_MDX_U32 capacity, RCD_MDX_U32 *descriptorBytes)
{
    RCD_MDX_U8 front[64], header[512], password[64], derived[64];
    RCD_MDX_U32 footerPos, footerLen, keyPos, compressedBytes, descBytes;
    RCD_MDX_U32 high;
    if (!readAt || !descriptor || !descriptorBytes ||
        capacity < 0x12 || imageBytes < 0x240)
        return RCD_MDX_BAD_FORMAT;
    *descriptorBytes = 0;
    if (!readAt(opaque, 0, front, sizeof(front)) ||
        memcmp(front, "MEDIA DESCRIPTOR", 16) != 0 ||
        front[16] != 2 || front[17] > 1 ||
        RcdMdxLe32(front + 44) != 0xffffffffU)
        return RCD_MDX_BAD_FORMAT;
    high = RcdMdxLe32(front + 52);
    if (high || RcdMdxLe32(front + 60))
        return RCD_MDX_UNSUPPORTED;
    footerPos = RcdMdxLe32(front + 48);
    footerLen = RcdMdxLe32(front + 56);
    if (footerLen < 80 ||
        footerPos > imageBytes || footerLen > imageBytes - footerPos)
        return RCD_MDX_BOUNDS;
    keyPos = footerPos + footerLen - 64;
    if (keyPos > imageBytes || 512 > imageBytes - keyPos)
        return RCD_MDX_BOUNDS;
    if (!readAt(opaque, keyPos, header, sizeof(header)))
        return RCD_MDX_IO;
    mdx_password(header, password);
    mdx_derive(header, password, derived);
    mdx_decrypt(header + 64, 448, derived);
    if (memcmp(header + 68, "EURT", 4) != 0 ||
        RcdMdxLe32(header + 64) != mdx_crc(header + 80, 256))
        return RCD_MDX_BAD_FORMAT;
    descBytes = RcdMdxLe32(header + 0x154);
    if (!descBytes || descBytes > capacity - 18)
        return RCD_MDX_BOUNDS;
    compressedBytes = footerLen - 64;
    memcpy(descriptor, front, 18);
    {
        int status = mdx_inflate_encrypted_descriptor(
            readAt, opaque, footerPos, compressedBytes, header + 80,
            descriptor + 18, descBytes);
        if (status != RCD_MDX_OK)
            return status;
    }
    *descriptorBytes = descBytes + 18;
    return RCD_MDX_OK;
}

int RcdMdsV2DecodeDescriptor(RCD_MDX_READ_AT readAt, void *opaque,
                             RCD_MDX_U32 mdsBytes, RCD_MDX_U8 *descriptor,
                             RCD_MDX_U32 capacity,
                             RCD_MDX_U32 *descriptorBytes)
{
    RCD_MDX_U8 front[48], header[512], password[64], derived[64];
    RCD_MDX_U32 keyPos, compressedBytes, descBytes;
    if (!readAt || !descriptor || !descriptorBytes ||
        capacity < 18U || mdsBytes < 48U+16U+512U)
        return RCD_MDX_BAD_FORMAT;
    *descriptorBytes = 0;
    if (!readAt(opaque, 0, front, sizeof(front)) ||
        memcmp(front, "MEDIA DESCRIPTOR", 16) != 0 ||
        front[16] != 2 || front[17] > 1)
        return RCD_MDX_BAD_FORMAT;
    keyPos = RcdMdxLe32(front + 44);
    if (keyPos < 48U+16U || keyPos > mdsBytes ||
        512U > mdsBytes-keyPos)
        return RCD_MDX_BOUNDS;
    compressedBytes = keyPos-48U;
    if (compressedBytes < 16U ||
        compressedBytes > RCD_MDX_MAX_ENCRYPTED_DESCRIPTOR ||
        (compressedBytes & 15U) != 0)
        return RCD_MDX_UNSUPPORTED;
    if (!readAt(opaque, keyPos, header, sizeof(header)))
        return RCD_MDX_IO;
    mdx_password(header, password);
    mdx_derive(header, password, derived);
    mdx_decrypt(header + 64, 448, derived);
    if (memcmp(header + 68, "EURT", 4) != 0 ||
        RcdMdxLe32(header + 64) != mdx_crc(header + 80, 256))
        return RCD_MDX_BAD_FORMAT;
    descBytes = RcdMdxLe32(header + 0x154);
    if (!descBytes || descBytes > capacity-18U)
        return RCD_MDX_BOUNDS;
    memcpy(descriptor, front, 18);
    {
        int status = mdx_inflate_encrypted_descriptor(
            readAt, opaque, 48U, compressedBytes, header + 80,
            descriptor + 18, descBytes);
        if (status != RCD_MDX_OK)
            return status;
    }
    *descriptorBytes = descBytes+18U;
    return RCD_MDX_OK;
}

int RcdMdxDecodeGroupTable(RCD_MDX_READ_AT readAt, void *opaque,
                            const RCD_MDX_IMAGE *image,
                            RCD_MDX_U8 *table, RCD_MDX_U32 tableCapacity,
                            RCD_MDX_U8 *compressed,
                            RCD_MDX_U32 compressedCapacity)
{
    RCD_MDX_U8 front[64];
    RCD_MDX_U32 footer, size;
    if (!readAt || !image || !table || !compressed ||
        !image->TableOffset || image->GroupCount > 0x7fffffffU / 2 ||
        image->GroupCount * 2 > tableCapacity ||
        !readAt(opaque, 0, front, sizeof(front)))
        return RCD_MDX_BAD_FORMAT;
    if (memcmp(front, "MEDIA DESCRIPTOR", 16) != 0 ||
        RcdMdxLe32(front + 44) != 0xffffffffU ||
        RcdMdxLe32(front + 52) != 0)
        return RCD_MDX_BAD_FORMAT;
    footer = RcdMdxLe32(front + 48);
    if (footer <= image->TableOffset || footer > image->ImageBytes)
        return RCD_MDX_BOUNDS;
    size = footer - image->TableOffset;
    if (size > compressedCapacity)
        return RCD_MDX_BOUNDS;
    if (!readAt(opaque, image->TableOffset, compressed, size))
        return RCD_MDX_IO;
    return RcdMdxInflateZlib(compressed, size, table,
                             image->GroupCount * 2) ?
           RCD_MDX_OK : RCD_MDX_INFLATE;
}
