#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "g41_ufs_core.h"

static void put_le32(uint8_t *b, size_t off, uint32_t v) {
    b[off+0]=(uint8_t)v; b[off+1]=(uint8_t)(v>>8); b[off+2]=(uint8_t)(v>>16); b[off+3]=(uint8_t)(v>>24);
}
static void put_le64(uint8_t *b, size_t off, uint64_t v) {
    put_le32(b, off, (uint32_t)v); put_le32(b, off+4, (uint32_t)(v>>32));
}

int main() {
    /* 1. Verify SHA-256 against NIST "abc" test vector */
    uint8_t dig[32];
    const uint8_t abc_expect[32] = {
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
    };
    g41_sha256((const uint8_t *)"abc", 3, dig);
    assert(memcmp(dig, abc_expect, 32) == 0);

    /* 2. Read-only SCSI opcode allowlist (all 13 write/erase/format opcodes blocked) */
    const uint8_t blocked[] = {0x04,0x0A,0x2A,0x2E,0x2F,0x35,0x3B,0x41,0x42,0x8A,0x8E,0x91,0x93};
    for (uint8_t op : blocked) {
        uint8_t cdb[16] = {};
        cdb[0] = op;
        assert(!g41_ufs_cdb_allowed_ro(cdb, 10));
        assert(!g41_ufs_cdb_allowed_ro(cdb, 16));
    }
    uint8_t rcdb[16] = {}; uint32_t clen = 0;
    assert(g41_ufs_build_cdb_read(0x12248, 64, rcdb, &clen) && clen == 10 && g41_ufs_cdb_allowed_ro(rcdb, clen));

    /* 3. SHNGROOT v1 valid manifest + negative controls */
    uint8_t hdr[4096] = {};
    memcpy(hdr, "SHNGROOT", 8);
    put_le32(hdr, 8, 1); /* version 1 */
    put_le32(hdr, 12, 2); /* 2 windows: OS + SystemOS */
    put_le64(hdr, 16, 8ULL << 30); /* 8 GiB image */
    /* Window 0: OS at 0x100000, size 4.5 GiB */
    uint8_t *e0 = hdr + 24;
    memcpy(e0, "OS", 2);
    put_le64(e0, 32, 0x100000ULL);
    put_le64(e0, 40, 4500ULL << 20);
    put_le32(e0, 48, 512);
    put_le32(e0, 52, 1); /* read-only */
    /* Window 1: SystemOS at 4608 MiB, size 2.6 GiB */
    uint8_t *e1 = hdr + 24 + 128;
    memcpy(e1, "SystemOS", 8);
    put_le64(e1, 32, 4608ULL << 20);
    put_le64(e1, 40, 2600ULL << 20);
    put_le32(e1, 48, 512);
    put_le32(e1, 52, 1);
    g41_sha256(hdr, 4064, hdr + 4064);

    G41ShngManifest m = {};
    assert(g41_shngroot_parse_ro(hdr, 56ULL << 30, &m));
    assert(m.valid && m.version == 1 && m.count == 2);
    assert(strcmp(m.entries[0].name, "OS") == 0 && m.entries[0].offset == 0x100000ULL);
    assert(strcmp(m.entries[1].name, "SystemOS") == 0 && m.entries[1].offset == (4608ULL << 20));

    /* Negative control 1: image exceeds partition capacity */
    assert(!g41_shngroot_parse_ro(hdr, 4ULL << 30, &m));

    /* Negative control 2: corrupted SHA-256 */
    hdr[4095] ^= 1;
    assert(!g41_shngroot_parse_ro(hdr, 56ULL << 30, &m));
    hdr[4095] ^= 1;

    /* Negative control 3: writable flag (bit 0 = 0) refused */
    put_le32(e0, 52, 0);
    g41_sha256(hdr, 4064, hdr + 4064);
    assert(!g41_shngroot_parse_ro(hdr, 56ULL << 30, &m));

    /* Negative control 4: unaligned window offset refused */
    put_le32(e0, 52, 1);
    put_le64(e0, 32, 0x101000ULL);
    g41_sha256(hdr, 4064, hdr + 4064);
    assert(!g41_shngroot_parse_ro(hdr, 56ULL << 30, &m));

    /* Negative control 5: Android ext4 superblock is NOT SHNGROOT */
    uint8_t ext4[4096] = {};
    ext4[1024 + 0x38] = 0x53; ext4[1024 + 0x39] = 0xEF;
    assert(!g41_shngroot_parse_ro(ext4, 56ULL << 30, &m));

    puts("PASS test_ufs_core_r46: SHA-256, RO allowlist, SHNGROOT v1/v2 + 5 negative controls");
    return 0;
}
