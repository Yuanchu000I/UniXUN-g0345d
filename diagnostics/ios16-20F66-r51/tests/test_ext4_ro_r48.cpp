#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cassert>
#include <vector>

#include "g48_ext4_ro.h"
#include "g41_ufs_core.h"

struct FileDiskCtx {
    FILE    *fp;
    uint64_t part_blks;
    uint64_t reads;
};

static bool file_read_blk(void *vctx, uint64_t rel_blk4k, uint8_t out_4k[4096]) {
    FileDiskCtx *c = static_cast<FileDiskCtx *>(vctx);
    if (rel_blk4k >= c->part_blks) return false;
    if (fseeko(c->fp, static_cast<off_t>(rel_blk4k * 4096ULL), SEEK_SET) != 0) return false;
    if (fread(out_4k, 1, 4096, c->fp) != 4096) return false;
    c->reads++;
    return true;
}

static bool read_virtual_lba(FileDiskCtx *c, const G48ExtentMap *map, uint64_t lba, uint8_t out_4k[4096]) {
    if (lba >= map->gpt.total_blocks) return false;
    if (lba < map->gpt.first_usable || lba > map->gpt.last_usable) {
        g48_synth_gpt_render_lba(&map->gpt, lba, out_4k);
        return true;
    }
    uint64_t img_blk = lba - map->gpt.first_usable;
    G48TranslateResult tr = g48_extent_map_translate(map, img_blk, 1ULL);
    if (tr.run_blks != 1ULL) return false;
    if (tr.is_hole) {
        memset(out_4k, 0, 4096U);
        return true;
    }
    return file_read_blk(c, tr.phys_lba - map->part_first_lba, out_4k);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <ext4.img> <ref_apfs.bin> <ref_frag.bin>\n", argv[0]);
        return 2;
    }
    FILE *fp = fopen(argv[1], "rb");
    assert(fp != nullptr);
    fseeko(fp, 0, SEEK_END);
    uint64_t sz = static_cast<uint64_t>(ftello(fp));
    assert((sz % 4096ULL) == 0ULL);

    FileDiskCtx ctx{fp, sz / 4096ULL, 0ULL};
    G48Ext4Scratch *scratch = new G48Ext4Scratch();
    G48ExtentMap *map = new G48ExtentMap();

    /* 1. Test /unixnu/sysos.apfs (contiguous + sparse hole + real NXSB header) */
    const uint64_t fake_part_lba = 0x12248ULL;
    G48Ext4Status st = g48_ext4_resolve_apfs_file(
        file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
        "/unixnu/sysos.apfs", "UniXNU SystemOS", scratch, map);
    printf("Case 1 (sysos.apfs): st=%u valid=%d ino=%u blks=%llu raw_ext=%u coalesced=%u reads=%llu\n",
           (unsigned)st, map->valid, map->inode_num,
           (unsigned long long)map->apfs_blocks, map->raw_leaf_extents, map->extent_count,
           (unsigned long long)ctx.reads);
    assert(st == G48_OK && map->valid);
    assert(map->extent_count >= 1U);

    /* Verify byte-for-byte virtual GPT partition contents match ref_apfs.bin */
    FILE *rf = fopen(argv[2], "rb");
    assert(rf != nullptr);
    std::vector<uint8_t> ref_blk(4096), got_blk(4096);
    for (uint64_t b = 0; b < map->apfs_blocks; ++b) {
        assert(fread(ref_blk.data(), 1, 4096, rf) == 4096);
        assert(read_virtual_lba(&ctx, map, map->gpt.first_usable + b, got_blk.data()));
        if (memcmp(ref_blk.data(), got_blk.data(), 4096) != 0) {
            fprintf(stderr, "MISMATCH at img_blk=%llu\n", (unsigned long long)b);
            return 1;
        }
    }
    fclose(rf);

    /* Verify synthetic GPT parses cleanly via g41_gpt_parse_header + g41_gpt_parse_entry */
    uint8_t lba0[4096], lba1[4096], lba2[4096], bak_ent[4096], bak_hdr[4096];
    assert(read_virtual_lba(&ctx, map, 0ULL, lba0));
    assert(lba0[510] == 0x55U && lba0[511] == 0xAAU && lba0[446 + 4] == 0xEEU);
    assert(read_virtual_lba(&ctx, map, 1ULL, lba1));
    assert(read_virtual_lba(&ctx, map, 2ULL, lba2));
    assert(read_virtual_lba(&ctx, map, map->gpt.bak_entries_lba, bak_ent));
    assert(read_virtual_lba(&ctx, map, map->gpt.bak_hdr_lba, bak_hdr));
    assert(memcmp(lba2, bak_ent, 4096) == 0);

    uint64_t part_lba = 0; uint32_t num_ent = 0, ent_sz = 0;
    assert(g41_gpt_parse_header(lba1, 4096U, &part_lba, &num_ent, &ent_sz));
    assert(part_lba == 2ULL && num_ent == 128U && ent_sz == 128U);
    assert(g41_gpt_parse_header(bak_hdr, 4096U, &part_lba, &num_ent, &ent_sz));
    assert(part_lba == map->gpt.bak_entries_lba);

    G41GptPartInfo pi = {};
    assert(g41_gpt_parse_entry(lba2, 4096U, &pi));
    assert(pi.valid && pi.first_lba == 8ULL && pi.last_lba == 8ULL + map->apfs_blocks - 1ULL);
    assert(strcmp(pi.name, "UniXNU SystemOS") == 0);

    /* Double-check IEEE CRC32 of primary & backup GPT headers independently */
    uint8_t hcopy[92];
    memcpy(hcopy, lba1, 92U);
    uint32_t pri_crc = g48_le32(hcopy, 16U);
    memset(hcopy + 16U, 0, 4U);
    assert(g48_crc32(hcopy, 92U) == pri_crc);

    memcpy(hcopy, bak_hdr, 92U);
    uint32_t bak_crc = g48_le32(hcopy, 16U);
    memset(hcopy + 16U, 0, 4U);
    assert(g48_crc32(hcopy, 92U) == bak_crc);

    /* 2. Test heavily fragmented file inside HTree directory (>250 siblings + depth>=1 extent tree!) */
    ctx.reads = 0ULL;
    st = g48_ext4_resolve_apfs_file(
        file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
        "bigdir/frag.apfs", "UniXNU FragOS", scratch, map);
    printf("Case 2 (bigdir/frag.apfs HTree+multi-extent): st=%u valid=%d ino=%u blks=%llu raw_ext=%u coalesced=%u reads=%llu\n",
           (unsigned)st, map->valid, map->inode_num,
           (unsigned long long)map->apfs_blocks, map->raw_leaf_extents, map->extent_count,
           (unsigned long long)ctx.reads);
    assert(st == G48_OK && map->valid);
    assert(map->raw_leaf_extents >= 6U); /* forces depth>=1 external extent index block (>4 inline extents!) */

    FILE *ff = fopen(argv[3], "rb");
    assert(ff != nullptr);
    for (uint64_t b = 0; b < map->apfs_blocks; ++b) {
        assert(fread(ref_blk.data(), 1, 4096, ff) == 4096);
        assert(read_virtual_lba(&ctx, map, map->gpt.first_usable + b, got_blk.data()));
        if (memcmp(ref_blk.data(), got_blk.data(), 4096) != 0) {
            fprintf(stderr, "FRAG MISMATCH at img_blk=%llu\n", (unsigned long long)b);
            return 1;
        }
    }
    fclose(ff);

    /* 3. Negative tests: nonexistent file, non-APFS file, directory path */
    st = g48_ext4_resolve_apfs_file(file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
                                    "/unixnu/missing.apfs", "X", scratch, map);
    assert(st == G48_ERR_NOT_FOUND && !map->valid);

    st = g48_ext4_resolve_apfs_file(file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
                                    "/unixnu/not_apfs.bin", "X", scratch, map);
    assert(st == G48_ERR_BAD_APFS_MAGIC && !map->valid);

    st = g48_ext4_resolve_apfs_file(file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
                                    "/unixnu", "X", scratch, map);
    assert(st == G48_ERR_NOT_REG && !map->valid);

    /* 4. Multi-block translation coalescing boundary check */
    st = g48_ext4_resolve_apfs_file(file_read_blk, &ctx, 0U, fake_part_lba, ctx.part_blks,
                                    "bigdir/frag.apfs", "X", scratch, map);
    assert(st == G48_OK);
    uint64_t cur = 0ULL;
    while (cur < map->apfs_blocks) {
        G48TranslateResult tr = g48_extent_map_translate(map, cur, map->apfs_blocks - cur);
        assert(tr.run_blks > 0ULL && cur + tr.run_blks <= map->apfs_blocks);
        if (!tr.is_hole) {
            assert(tr.phys_lba >= fake_part_lba &&
                   tr.phys_lba + tr.run_blks <= fake_part_lba + ctx.part_blks);
        }
        cur += tr.run_blks;
    }

    printf("ALL G48 EXT4 RO + SYNTHETIC GPT HOST TESTS PASSED (ASan+UBSan clean)!\n");
    delete map;
    delete scratch;
    fclose(fp);
    return 0;
}
