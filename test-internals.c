/* Focused tests for code paths that cannot be selected through the host CLI. */
#undef NDEBUG /* Assertions include fixture setup and must run in release builds. */
#define _FILE_OFFSET_BITS 64
#include <config.h>
#include <unistd.h>
static ssize_t fixture_readlink(const char *path, char *buffer, size_t capacity);
#define readlink fixture_readlink
#define GENEXT2FS_INTERNAL_TEST 1
#define main genext2fs_main
#include "genext2fs.c"
#undef main
#undef readlink
#include <assert.h>

static const char *replacement_link;

static void
test_directory_tail_layout(void)
{
	int swap;
	ext4_profile = 1;
	for(swap = 0; swap <= 1; swap++) {
		filesystem *fs = init_fs(128, 32, 0, 0, 0, 0, swap, "-", 0);
		dirwalker dw;
		blk_info *bi;
		uint32 physical;
		block buffer;
		unsigned usable = BLOCKSIZE - EXT4_DIR_TAIL_SIZE;
		uint32 original_flags = fs->sb->s_feature_ro_compat;
		fs->sb->s_feature_ro_compat |= EXT4_FEATURE_RO_COMPAT_METADATA_CSUM;
		new_dir(fs, EXT2_ROOT_INO, ".", 1, &dw);
		assert(dw.d.d_rec_len == usable);
		shrink_dir(&dw, EXT2_ROOT_INO, "..", 2);
		assert(!next_dir(&dw));
		buffer = dir_data(&dw);
		assert(!memcmp(buffer + usable, "\0\0\0\0\14\0\0\336\0\0\0\0", EXT4_DIR_TAIL_SIZE));
		physical = alloc_blk(fs, EXT2_ROOT_INO);
		memcpy(get_blk(fs, physical, &bi), buffer, BLOCKSIZE);
		put_blk(bi);
		put_dir(&dw);
		assert(get_dir(fs, physical, &dw)->d_rec_len == 12);
		assert(next_dir(&dw)->d_rec_len == usable - 12);
		assert(!next_dir(&dw));
		put_dir(&dw);
		buffer = get_blk(fs, physical, &bi);
		init_empty_directory_block(fs, buffer);
		put_blk(bi);
		assert(get_dir(fs, physical, &dw)->d_rec_len == usable);
		assert(!next_dir(&dw));
		put_dir(&dw);
		free_blk(fs, physical);
		fs->sb->s_feature_ro_compat = original_flags;
		if(swap) flush_fs_caches(fs); /* Synthetic opposite-endian cache bytes. */
		else finish_fs(fs);
		free_fs(fs);
	}
	ext4_profile = 0;
}

static void
test_checksum_primitives(void)
{
	const uint8 digits[] = "123456789", little[] = {0x78, 0x56, 0x34, 0x12};
	uint8 zero[32] = {0};
	uint32 crc = crc32c(UINT32_MAX, digits, 9);
	assert((crc ^ UINT32_MAX) == 0xe3069283U);
	assert((crc32c(UINT32_MAX, zero, sizeof(zero)) ^ UINT32_MAX) == 0x8a9136aaU);
	assert(crc32c(UINT32_MAX, digits, 0) == UINT32_MAX);
	assert(crc32c(crc32c(UINT32_MAX, digits, 4), digits + 4, 5) == crc);
	assert(crc32c_le32(crc, 0x12345678) == crc32c(crc, little, sizeof(little)));
	assert(sizeof(groupdescriptor) == 32 && sizeof(directory_tail) == EXT4_DIR_TAIL_SIZE);
	assert(offsetof(groupdescriptor, bg_block_bitmap_csum_lo) == 0x18);
	assert(offsetof(groupdescriptor, bg_inode_bitmap_csum_lo) == 0x1a);
	assert(offsetof(groupdescriptor, bg_checksum) == 0x1e);
	assert(offsetof(directory_tail, checksum) == 8);
	assert(offsetof(struct ext2_xattr_header, h_checksum) == 0x10);
	assert(EXTRA_OFFSET(i_checksum_hi) == 0x82);
}

/* Legal full-capacity nodes, with only the rightmost path full. Underfilled
 * sibling chains force deep splits without exponentially large fixtures. */
struct deep_extent_fixture {
	filesystem *fs;
	inode *node;
	uint32 nod, logical, map[1024];
	uint8 seen[4096];
};

static uint32
deep_extent_alloc(struct deep_extent_fixture *fixture)
{
	uint32 physical = alloc_blk(fixture->fs, fixture->nod);
	assert(physical < sizeof(fixture->seen) && !fixture->seen[physical]);
	fixture->seen[physical] = 1;
	fixture->node->i_blocks += INOBLK;
	return physical;
}

static uint32
deep_extent_subtree(struct deep_extent_fixture *fixture, unsigned height, int full)
{
	unsigned capacity = (BLOCKSIZE - 12) / 12, entries = full ? capacity : 1, i;
	block buffer = get_workblk();
	blk_info *bi;
	uint32 physical;
	ext_header(buffer, capacity, height);
	ext_put16(buffer + 2, entries);
	for(i = 0; i < entries; i++) {
		uint8 *entry = buffer + 12 * (i + 1);
		uint32 logical = fixture->logical;
		if(height) {
			physical = deep_extent_subtree(fixture, height - 1, full && i + 1 == entries);
			ext_index(entry, logical, physical);
		} else {
			assert(logical < sizeof(fixture->map) / sizeof(fixture->map[0]));
			physical = deep_extent_alloc(fixture);
			fixture->map[fixture->logical++] = physical;
			memset(get_blk(fixture->fs, physical, &bi), logical % 251 + 1, BLOCKSIZE);
			put_blk(bi);
			ext_put32(entry, logical);
			ext_put16(entry + 4, 1);
			ext_put32(entry + 8, physical);
		}
	}
	/* Allocate the node after its children, so the final data block cannot
	 * coalesce with the appended block and hide the full-path split. */
	physical = deep_extent_alloc(fixture);
	memcpy(get_blk(fixture->fs, physical, &bi), buffer, BLOCKSIZE);
	put_blk(bi);
	free_workblk(buffer);
	return physical;
}

static unsigned
test_extent_node_checksums(filesystem *fs, const uint8 *root, uint32 seed)
{
	unsigned i, nodes = 0;
	if(!ext_get16(root + 6)) return 0;
	for(i = 0; i < ext_get16(root + 2); i++) {
		uint32 physical = ext_get32(root + 12 * (i + 1) + 4);
		block child = get_workblk();
		unsigned tail;
		read_metadata(fs, (off_t)physical * BLOCKSIZE, child, BLOCKSIZE);
		assert(ext_get16(child + 4) == (BLOCKSIZE - 12) / 12);
		assert(ext_get16(child + 6) + 1 == ext_get16(root + 6));
		tail = 12 + ext_get16(child + 4) * 12;
		assert(ext_get32(child + tail) == crc32c(seed, child, tail));
		nodes += 1 + test_extent_node_checksums(fs, child, seed);
		free_workblk(child);
	}
	return nodes;
}

static void
test_extent_deep_tree(void)
{
	uint32 saved_blocksize = blocksize;
	unsigned depth, checksums;
	blocksize = 1024;
	ext4_profile = 1;
	for(checksums = 0; checksums <= 1; checksums++)
	for(depth = 2; depth < 5; depth++) {
		struct deep_extent_fixture fixture = {0};
		filesystem *fs = fixture.fs = init_fs(4096, 64, 0, 0, 0, 0, 0, "-", 0);
		nod_info *ni;
		inode_pos pos;
		blockwalker bw;
		block expected = get_workblk();
		uint32 before, i, physical;
		uint8 *root;
		fixture.nod = mknod_fs(fs, EXT2_ROOT_INO, "deep", FM_IFREG | 0644, 0, 0, 0, 0, 0, 0);
		fixture.node = get_nod(fs, fixture.nod, &ni);
		before = fs->sb->s_free_blocks_count;
		root = (uint8 *)fixture.node->i_block;
		ext_header(root, 4, depth);
		ext_put16(root + 2, 4);
		for(i = 0; i < 4; i++) {
			uint32 first = fixture.logical;
			physical = deep_extent_subtree(&fixture, depth - 1, i == 3);
			ext_index(root + 12 * (i + 1), first, physical);
		}
		fixture.node->i_size = fixture.logical * BLOCKSIZE;
		inode_pos_init(fs, &pos, fixture.nod, INODE_POS_EXTEND, NULL);
		memset(expected, 0xa7, BLOCKSIZE);
		extend_inode_blk(fs, &pos, expected, 1);
		pos.inod->i_size += BLOCKSIZE;
		assert(ext_get16(root + 6) == depth + 1);
		inode_pos_finish(fs, &pos);
		assert(fixture.node->i_blocks == (before - fs->sb->s_free_blocks_count) * INOBLK);
		init_bw(&bw);
		for(i = 0; i <= fixture.logical; i++) {
			blk_info *bi;
			physical = walk_bw(fs, fixture.nod, &bw, NULL, 0);
			assert(physical && physical != WALK_END);
			if(i < fixture.logical) assert(physical == fixture.map[i]);
			else assert(physical < sizeof(fixture.seen) && !fixture.seen[physical]);
			memset(expected, i < fixture.logical ? i % 251 + 1 : 0xa7, BLOCKSIZE);
			assert(!memcmp(get_blk(fs, physical, &bi), expected, BLOCKSIZE));
			put_blk(bi);
		}
		assert(walk_bw(fs, fixture.nod, &bw, NULL, 0) == WALK_END);
		assert(bw.bnum * INOBLK == fixture.node->i_blocks);
		if(checksums) {
			uint8 root_copy[60], prefix[8];
			uint32 seed = crc32c(UINT32_MAX, fs->sb->s_uuid, 16);
			memcpy(root_copy, root, sizeof(root_copy));
			ext_put32(prefix, fixture.nod);
			ext_put32(prefix + 4, fixture.node->i_version);
			seed = crc32c(seed, prefix, sizeof(prefix));
			put_nod(ni);
			finish_fs(fs); /* Terminal raw-byte boundary: no mutation follows. */
			assert(test_extent_node_checksums(fs, root_copy, seed) > depth);
			free_fs(fs);
			free_workblk(expected);
			continue;
		}
		inode_pos_init(fs, &pos, fixture.nod, INODE_POS_TRUNCATE, NULL);
		assert(fs->sb->s_free_blocks_count == before && !pos.inod->i_blocks && !pos.inod->i_size);
		assert(!ext_get16(root + 2) && !ext_get16(root + 6));
		extend_inode_blk(fs, &pos, expected, 1);
		pos.inod->i_size = BLOCKSIZE;
		assert(pos.inod->i_blocks == INOBLK && fs->sb->s_free_blocks_count == before - 1);
		assert(ext_get16(root + 2) == 1 && !ext_get16(root + 6));
		inode_pos_finish(fs, &pos);
		put_nod(ni);
		finish_fs(fs);
		free_fs(fs);
		free_workblk(expected);
	}
	ext4_profile = 0;
	blocksize = saved_blocksize;
}

static long long
fixture_inode_seconds(uint32 low, uint32 extra)
{
	long long base = low & 0x80000000U ? (long long)low - 0x100000000LL : low;
	return base + (long long)(extra & 3) * 0x100000000LL;
}

static void
test_inode_timestamps(void)
{
	const long long seconds[] = {EXT4_TIME_MIN, -1, 0, 0x7fffffffLL,
		0x80000000LL, 0xffffffffLL, 0x100000000LL, 0x17fffffffLL,
		0x180000000LL, EXT4_TIME_MAX};
	superblock sb = {0};
	filesystem fs = {0};
	union { inode alignment; uint8 bytes[512]; } storage;
	uint8 *record = storage.bytes, original[256];
	inode *node = (inode *)record;
	unsigned i;
	fs.sb = &sb;
	sb.s_rev_level = 1;
	sb.s_inode_size = 256;
	memset(record, 0xa5, sizeof(storage));
	init_inode_record(&fs, node);
	for(i = 0; i < sizeof(seconds) / sizeof(seconds[0]); i++) {
		uint32 extra;
		node->i_mtime = inode_time(&fs, node, seconds[i], 999999999, EXTRA_OFFSET(i_mtime_extra));
		extra = ext_get32(record + EXTRA_OFFSET(i_mtime_extra));
		assert(extra >> 2 == 999999999);
		assert(fixture_inode_seconds(node->i_mtime, extra) == seconds[i]);
		memcpy(original, record, sizeof(original));
		swap_nod(node, 1);
		assert(!memcmp(record + 128, original + 128, 128));
		swap_nod(node, 0);
		assert(!memcmp(record, original, sizeof(original)));
	}
	for(i = 256; i < sizeof(storage); i++) assert(record[i] == 0xa5);
	fs.timestamp = 0x100000001LL;
	set_inode_times(&fs, node, EXT4_TIME_MIN, EXT4_TIME_MAX);
	assert(fixture_inode_seconds(node->i_ctime, ext_get32(record + 0x84)) == EXT4_TIME_MIN);
	assert(fixture_inode_seconds(node->i_mtime, ext_get32(record + 0x88)) == EXT4_TIME_MAX);
	assert(fixture_inode_seconds(ext_get32(record + 0x90), ext_get32(record + 0x94)) == fs.timestamp);
	normalize_time = 1;
	normalized_time = EXT4_TIME_MAX;
	set_inode_times(&fs, node, 0, 0);
	assert(node->i_ctime == 0x7fffffffU && ext_get32(record + 0x84) == 3);
	normalize_time = 0;
	normalized_time = 0;
	/* Legacy seconds still have their original uint32 byte encoding. */
	sb.s_inode_size = 128;
	assert(inode_time(&fs, node, 0xffffffffLL, 0, 0x88) == UINT32_MAX);
}

static void
test_superblock_timestamps(void)
{
	int swap;
	ext4_profile = 1;
	for(swap = 0; swap <= 1; swap++) {
		filesystem *fs = init_fs(256, 32, 0, 0, EXT4_TIME_MAX, 0, swap, "-", 0);
		superblock original = *fs->sb, disk;
		const uint8 *raw = (const uint8 *)&original;
		assert(original.s_wtime == 0x7fffffffU);
		assert(original.s_mkfs_time == 0x7fffffffU);
		assert(original.s_lastcheck == 0x7fffffffU);
		assert(raw[0x274] == 3 && raw[0x276] == 3 && raw[0x277] == 3);
		if(swap) {
			/* Exercise the swapping serializer, not raw finalization of this
			 * synthetic opposite-endian (noncanonical) inode table. */
			flush_fs_caches(fs);
			write_superblock(fs, SUPERBLOCK_OFFSET, 0);
		} else finish_fs(fs);
		assert(!memcmp(fs->sb, &original, sizeof(original)));
		assert(!fseeko(fs->f, SUPERBLOCK_OFFSET, SEEK_SET));
		assert(fread(&disk, sizeof(disk), 1, fs->f) == 1);
		assert(ext_get32((uint8 *)&disk + EXT4_SUPER_CHECKSUM) == crc32c(UINT32_MAX, (uint8 *)&disk, EXT4_SUPER_CHECKSUM));
		ext_put32((uint8 *)&disk + EXT4_SUPER_CHECKSUM, 0);
		if(swap) swap_sb(&disk);
		assert(!memcmp(&disk, &original, sizeof(disk)));
		free_fs(fs);
	}
	ext4_profile = 0;
}

static void
test_inode_stride(void)
{
	uint32 saved_blocksize = blocksize;
	int profile, swap;
	assert(sizeof(inode) == 128 && sizeof(inode_extra) == 32);
	assert(EXTRA_OFFSET(i_extra_isize) == 0x80);
	assert(EXTRA_OFFSET(i_ctime_extra) == 0x84);
	assert(EXTRA_OFFSET(i_crtime) == 0x90);
	assert(EXTRA_OFFSET(i_projid) == 0x9c);
	for(blocksize = 1024; blocksize <= 4096; blocksize *= 2)
	for(profile = 0; profile <= 1; profile++)
	for(swap = 0; swap <= 1; swap++) {
		filesystem *fs;
		nod_info *first_ni, *next_ni;
		inode *first, *next;
		unsigned stride = profile ? 256 : 128;
		ext4_profile = profile;
		fs = init_fs(256, 21, 0, 0, 0, 0, swap, "-", 0);
		assert(inode_record_size(fs) == stride);
		assert(fs->sb->s_inodes_per_group % 8 == 0);
		first = get_nod(fs, 11, &first_ni);
		next = get_nod(fs, 12, &next_ni);
		assert((uint8 *)next - (uint8 *)first == stride);
		next->i_uid = 0x1234;
		if(profile) {
			ext_put32((uint8 *)next + EXTRA_OFFSET(i_projid), 0x89abcdef);
			memset((uint8 *)first + sizeof(inode), 0xa5, stride - sizeof(inode));
		}
		init_inode_record(fs, first);
		assert(next->i_uid == 0x1234);
		if(profile) {
			assert(ext_get16((uint8 *)first + EXTRA_OFFSET(i_extra_isize)) == 32);
			assert(ext_get32((uint8 *)next + EXTRA_OFFSET(i_projid)) == 0x89abcdef);
			assert(((uint8 *)first)[255] == 0);
		}
		put_nod(first_ni);
		put_nod(next_ni);
		assert(!cache_flush(&fs->inodes));
		next = get_nod(fs, 12, &next_ni);
		assert(next->i_uid == 0x1234);
		if(profile)
			assert(ext_get32((uint8 *)next + EXTRA_OFFSET(i_projid)) == 0x89abcdef);
		put_nod(next_ni);
		if(swap && profile) flush_fs_caches(fs);
		else finish_fs(fs);
		free_fs(fs);
	}
	ext4_profile = 0;
	blocksize = saved_blocksize;
}

static void
test_extent_encoding(void)
{
	inode node = {0}, original;
	uint8 *root = (uint8 *)node.i_block;
	ext_init_inode(&node);
	ext_put16(root + 2, 2);
	ext_put32(root + 12, 0);
	ext_put16(root + 16, 32768);
	ext_put32(root + 20, 0x123400);
	ext_put32(root + 24, 32768);
	ext_put16(root + 28, 1);
	ext_put32(root + 32, 0x12b400);
	assert(ext_get16(root + 2) == 2);
	assert(root[0] == 0x0a && root[1] == 0xf3);
	assert(root[16] == 0 && root[17] == 0x80); /* initialized 32768 */
	assert(ext_get16(root + 28) == 1);
	assert(ext_get32(root + 24) == 32768);
	original = node;
	swap_nod(&node, 1);
	assert(!memcmp(node.i_block, original.i_block, sizeof(node.i_block)));
	assert(node.i_flags == swab32(EXT4_EXTENTS_FL));
	swap_nod(&node, 0);
	assert(!memcmp(&node, &original, sizeof(node)));
	/* Indirect words still use the legacy scalar conversion. */
	node.i_flags = 0;
	node.i_block[0] = 0x12345678;
	swap_nod(&node, 1);
	assert(node.i_block[0] == 0x78563412);
	swap_nod(&node, 0);
	assert(node.i_block[0] == 0x12345678);
}

static void
test_extent_length(void)
{
	inode node = {0};
	uint8 *root = (uint8 *)node.i_block;
	uint32 key = 0, i;
	ext_init_inode(&node);
	for(i = 0; i < 32769; i++)
		assert(!ext_append(NULL, 0, &node, root, i, 0x123400 + i, &key));
	assert(ext_get16(root + 2) == 2);
	assert(ext_get16(root + 16) == 32768);
	assert(ext_get32(root + 24) == 32768);
	assert(ext_get16(root + 28) == 1);
}

static void
test_extent_mutation(void)
{
	int swap;
	for(swap = 0; swap <= 1; swap++) {
		filesystem *fs;
		inode_pos pos;
		nod_info *ni;
		inode *node;
		uint32 nod, before, i, data_blocks, metadata;
		blockwalker bw;
		block data = get_workblk();
		ext4_profile = 1;
		fs = init_fs(4096, 32, 0, 0, 0, 0, swap, "-", 0);
		nod = mknod_fs(fs, EXT2_ROOT_INO, "extent", FM_IFREG | 0644, 0, 0, 0, 0, 0, 0);
		node = get_nod(fs, nod, &ni);
		node->i_file_acl = alloc_blk(fs, nod);
		node->i_blocks += INOBLK;
		before = fs->sb->s_free_blocks_count;
		put_nod(ni);
		inode_pos_init(fs, &pos, nod, INODE_POS_EXTEND, NULL);
		for(i = 0; i < 801; i++) {
			int32 create = 1;
			uint32 physical = walk_bw(fs, nod, &pos.bw, &create, i % 2 == 0);
			assert((physical == 0) == (i % 2 == 0));
		}
		pos.inod->i_size = 801 * BLOCKSIZE;
		assert(ext_get16((uint8 *)pos.inod->i_block + 6) == 2);
		data_blocks = 400;
		metadata = before - fs->sb->s_free_blocks_count - data_blocks;
		assert(metadata > 4);
		assert(pos.inod->i_blocks == (data_blocks + metadata + 1) * INOBLK);
		inode_pos_finish(fs, &pos);
		assert(!cache_flush(&fs->inodes));
		/* Cache eviction/reload must not reinterpret the extent payload. */
		init_bw(&bw);
		for(i = 0; i < 801; i++)
			assert((walk_bw(fs, nod, &bw, NULL, 0) == 0) == (i % 2 == 0));
		assert(walk_bw(fs, nod, &bw, NULL, 0) == WALK_END);
		inode_pos_init(fs, &pos, nod, INODE_POS_EXTEND, NULL);
		assert(pos.bw.logical == 801);
		memset(data, 0x45, BLOCKSIZE);
		extend_inode_blk(fs, &pos, data, 1);
		pos.inod->i_size += BLOCKSIZE;
		inode_pos_finish(fs, &pos);
		inode_pos_init(fs, &pos, nod, INODE_POS_TRUNCATE, NULL);
		assert(fs->sb->s_free_blocks_count == before);
		assert(pos.inod->i_blocks == INOBLK && !pos.inod->i_size);
		assert(ext_get16((uint8 *)pos.inod->i_block + 2) == 0);
		assert(ext_get16((uint8 *)pos.inod->i_block + 6) == 0);
		extend_inode_blk(fs, &pos, data, 1);
		pos.inod->i_size = BLOCKSIZE;
		assert(pos.inod->i_blocks == 2 * INOBLK);
		inode_pos_finish(fs, &pos);
		/* This mapping/accounting fixture uses an intentionally empty EA
		 * block; serialize its cache views without format finalization. */
		flush_fs_caches(fs);
		free_fs(fs);
		free_workblk(data);
	}
	ext4_profile = 0;
}

static ssize_t
fixture_readlink(const char *path, char *buffer, size_t capacity)
{
	if(replacement_link) {
		size_t length = MIN(strlen(replacement_link), capacity);
		memcpy(buffer, replacement_link, length);
		return length;
	}
	return readlink(path, buffer, capacity);
}

static void
test_changed_link(void)
{
	const char *targets[] = {"x", "a target longer than the original"};
	char directory[] = "test-links-XXXXXX";
	int cwd = open(".", O_RDONLY), i;
	assert(cwd >= 0 && mkdtemp(directory));
	assert(!chdir(directory));
	for(i = 0; i < 2; i++) {
		filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
		nod_info *ni;
		inode *node;
		assert(!symlink("original target", "link"));
		replacement_link = targets[i];
		add2fs_from_dir(fs, EXT2_ROOT_INO, 0, 0, 0, 0, NULL);
		node = get_nod(fs, find_dir(fs, EXT2_ROOT_INO, "link"), &ni);
		assert(node->i_size == strlen(targets[i]));
		assert(!memcmp(node->i_block, targets[i], node->i_size));
		put_nod(ni);
		finish_fs(fs);
		free_fs(fs);
		assert(!unlink("link"));
	}
	replacement_link = NULL;
	assert(!fchdir(cwd));
	close(cwd);
	assert(!rmdir(directory));
}

static void
test_xattr_swap(void)
{
	block data = get_workblk(), original = get_workblk();
	struct ext2_xattr_header *header = (void *)data;
	struct ext2_xattr_entry *acl = (void *)(header + 1);
	struct ext2_xattr_entry *user = acl + 1;
	header->h_magic = EXT2_XATTR_MAGIC;
	header->h_refcount = header->h_blocks = 1;
	acl->e_name_index = EXT2_XATTR_INDEX_POSIX_ACL_ACCESS;
	acl->e_value_offs = 0x300;
	acl->e_value_size = 0x12345678;
	user->e_name_index = EXT2_XATTR_INDEX_USER;
	user->e_name_len = 3;
	user->e_hash = 0xabcdef01;
	memcpy(user + 1, "key", 3);
	memcpy(original, data, BLOCKSIZE);
	swap_xattr(data);
	assert(acl->e_value_offs == swab16(0x300));
	assert(acl->e_value_size == swab32(0x12345678));
	assert(user->e_hash == swab32(0xabcdef01));
	swap_xattr(data);
	assert(!memcmp(data, original, BLOCKSIZE));
	free_workblk(original);
	free_workblk(data);
}

static void
test_finish_swap(void)
{
	int sparse;
	for(sparse = 0; sparse <= 1; sparse++) {
		filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 1, "-", 0);
		superblock original, disk;
		if(!sparse) fs->sb->s_feature_ro_compat = 0;
		original = *fs->sb;
		finish_fs(fs);
		assert(!memcmp(fs->sb, &original, sizeof(original)));
		assert(!fseeko(fs->f, SUPERBLOCK_OFFSET, SEEK_SET));
		assert(fread(&disk, sizeof(disk), 1, fs->f) == 1);
		swap_sb(&disk);
		assert(!memcmp(&disk, &original, sizeof(disk)));
		free_fs(fs);
	}
}

static void
bad_xattr(int truncated)
{
	block data = get_workblk();
	size_t offset;
	for(offset = sizeof(struct ext2_xattr_header); offset < BLOCKSIZE; offset += 16) {
		struct ext2_xattr_entry *entry = (void *)(data + offset);
		entry->e_name_index = 1;
	}
	if(truncated) {
		struct ext2_xattr_entry *entry = (void *)(data + 992);
		entry->e_name_len = 12; /* Next entry starts with only four bytes left. */
		data[1020] = 1;
	} else {
		struct ext2_xattr_entry *entry = (void *)(data + 1008);
		entry->e_name_len = 8; /* Fixed header fits, name does not. */
	}
	swap_xattr(data);
	abort();
}

static void
test_sparse_mutation(void)
{
	uint32 positions[] = {5, 15, 270, 65806};
	size_t i;
	for(i = 0; i < sizeof(positions) / sizeof(positions[0]); i++) {
		filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
		uint32 nod = mknod_fs(fs, EXT2_ROOT_INO, "sparse", FM_IFREG | 0644, 0, 0, 0, 0, 0, 0);
		inode_pos ipos;
		nod_info *ni;
		inode *node = get_nod(fs, nod, &ni);
		uint32 acl = alloc_blk(fs, nod), free_before;
		block data = get_workblk();
		node->i_file_acl = acl;
		node->i_blocks = INOBLK;
		node->i_size = positions[i] * BLOCKSIZE;
		free_before = fs->sb->s_free_blocks_count;
		memset(data, 'S', BLOCKSIZE);
		/* Append inside an absent subtree, after an entirely sparse file. */
		inode_pos_init(fs, &ipos, nod, INODE_POS_EXTEND, NULL);
		assert(ipos.bw.logical == positions[i]);
		extend_inode_blk(fs, &ipos, data, 1);
		node->i_size += BLOCKSIZE;
		inode_pos_finish(fs, &ipos);
		assert(node->i_blocks == (i + 2) * INOBLK);
		inode_pos_init(fs, &ipos, nod, INODE_POS_TRUNCATE, NULL);
		assert(node->i_size == 0 && node->i_blocks == INOBLK);
		assert(node->i_file_acl == acl);
		assert(fs->sb->s_free_blocks_count == free_before);
		/* A fresh append after truncation must not inherit stale pointers. */
		extend_inode_blk(fs, &ipos, data, 1);
		node->i_size = BLOCKSIZE;
		assert(node->i_blocks == 2 * INOBLK);
		inode_pos_finish(fs, &ipos);
		put_nod(ni);
		free_workblk(data);
		finish_fs(fs);
		free_fs(fs);
	}
}

static void
test_failed_bitmap_scan(void)
{
	filesystem *fs = init_fs(9000, 32, 0, 0, 0, 0, 0, "-", 0);
	gd_info *gi;
	blk_info *bi;
	groupdescriptor *gd = get_gd(fs, 0, &gi);
	memset(GRP_GET_GROUP_BBM(fs, gd, &bi), 0xff, BLOCKSIZE);
	GRP_PUT_GROUP_BBM(bi);
	gd->bg_free_blocks_count = 1; /* Force a failed scan before group 1 succeeds. */
	put_gd(gi);
	assert(GRP_GROUP_OF_BLOCK(fs, alloc_blk(fs, EXT2_ROOT_INO)) == 1);
	finish_fs(fs); /* A pinned bitmap would make this flush fail. */
	free_fs(fs);
}

int
main(int argc, char **argv)
{
	app_name = argv[0];
	blocksize = 1024;
	assert(parse_scaled_int("16777217") == 16777217);
	assert(parse_scaled_int("2147483647") == INT_MAX);
	if(argc > 1) {
		if(!strcmp(argv[1], "tar-overflow")) {
			const unsigned char field[12] = {0x80, 0, 1};
			tar_numeric_field_read(field, sizeof(field));
			abort();
		}
		if(!strcmp(argv[1], "tar-mode")) {
			checked_tar_number(0x10000 + 0644, UINT16_MAX, "mode");
			abort();
		}
		if(!strcmp(argv[1], "tar-checksum")) {
			checked_tar_number(0x100001234LL, INT_MAX, "checksum");
			abort();
		}
		if(!strcmp(argv[1], "directory-limit")) {
			assert(next_directory_size(UINT32_MAX - BLOCKSIZE) == UINT32_MAX);
			next_directory_size(UINT32_MAX - BLOCKSIZE + 1);
			abort();
		}
		if(!strcmp(argv[1], "link-limit")) {
			filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
			nod_info *ni;
			inode *node = get_nod(fs, EXT2_ROOT_INO, &ni);
			node->i_links_count = EXT2_LINK_MAX - 1;
			add2dir(fs, EXT2_ROOT_INO, EXT2_ROOT_INO, "last-link");
			assert(node->i_links_count == EXT2_LINK_MAX);
			put_nod(ni);
			add2dir(fs, EXT2_ROOT_INO, EXT2_ROOT_INO, "extra-link");
			abort();
		}
		if(!strcmp(argv[1], "double-free")) {
			filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
			uint32 bk = alloc_blk(fs, EXT2_ROOT_INO);
			free_blk(fs, bk);
			free_blk(fs, bk);
			abort();
		}
		if(!strcmp(argv[1], "inode-time-range")) {
			check_inode_seconds(EXT4_TIME_MAX + 1);
			abort();
		}
		if(!strcmp(argv[1], "inode-time-negative-range")) {
			check_inode_seconds(EXT4_TIME_MIN - 1);
			abort();
		}
		bad_xattr(!strcmp(argv[1], "truncated-xattr"));
	}
	test_xattr_swap();
	test_checksum_primitives();
	test_directory_tail_layout();
	{
		uint8 uuid[16];
		const uint8 expected[] = {0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
			0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
		parse_uuid("00112233-4455-6677-8899-AABBCCDDEEFF", uuid);
		assert(!memcmp(uuid, expected, sizeof(uuid)));
	}
	test_inode_stride();
	test_inode_timestamps();
	test_superblock_timestamps();
	test_extent_encoding();
	test_extent_length();
	test_extent_mutation();
	test_extent_deep_tree();
	test_finish_swap();
	test_changed_link();
	test_sparse_mutation();
	test_failed_bitmap_scan();
	{
		unsigned char positive[12] = {0x80, 0, 0, 0, 0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
		unsigned char negative[12] = {0xff, 0xff, 0xff, 0xff, 0x80, 0, 0, 0, 0, 0, 0, 0};
		assert(tar_numeric_field_read(positive, sizeof(positive)) == LLONG_MAX);
		assert(tar_numeric_field_read(negative, sizeof(negative)) == LLONG_MIN);
		memset(negative, 0xff, sizeof(negative));
		assert(tar_numeric_field_read(negative, sizeof(negative)) == -1);
		assert(tar_numeric_field_read((const unsigned char *)" 0000644", 8) == 0644);
	}
	{
		filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
		nod_info *ni;
		inode *node = get_nod(fs, EXT2_ROOT_INO, &ni);
		assert(cache_flush(&fs->inodes) != 0);
		assert(node->i_size == BLOCKSIZE);
		put_nod(ni);
		finish_fs(fs);
		free_fs(fs);
	}
	{
		filesystem fs = {0};
		struct hdlink_s links[] = {{10, 7, 11}, {20, (ino_t)0x100000007ULL, 12}};
		fs.hdlinks.hdl = links;
		fs.hdlinks.count = 2;
		assert(is_hardlink(&fs, 10, 7) == 0);
		assert(is_hardlink(&fs, 30, 7) == -1);
		assert(is_hardlink(&fs, 20, links[1].src_inode) == 1);
		if(sizeof(ino_t) > 4) assert(is_hardlink(&fs, 20, 7) == -1);
	}
	{
		filesystem *fs = init_fs(64, 32, 0, 0, 0, 0, 0, "-", 0);
		uint32 first = alloc_blk(fs, EXT2_ROOT_INO), i;
		for(i = 0; i < 16; i++) alloc_blk(fs, EXT2_ROOT_INO);
		free_blk(fs, first);
		assert(alloc_blk(fs, EXT2_ROOT_INO) == first);
		finish_fs(fs);
		free_fs(fs);
	}
	{
		unsigned long long pointers = ADDR_PER_BLOCK;
		unsigned long long max_data = 12 + pointers + pointers * pointers + pointers * pointers * pointers;
		long metadata = 3 + 2 * pointers + pointers * pointers;
		assert(calc_file_alloc_blocks(max_data * BLOCKSIZE) == (long)(max_data + metadata));
		assert(calc_file_alloc_blocks(max_data * BLOCKSIZE + 1) == -1);
		assert(calc_file_alloc_blocks(ULLONG_MAX) == -1);
		assert(calc_file_alloc_blocks(0xffffffffULL) == calc_file_alloc_blocks(0x100000000ULL));
		assert(calc_file_alloc_blocks(12 * BLOCKSIZE + 1) == 14);
	}
	return 0;
}
