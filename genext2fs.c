/* vi: set sw=8 ts=8: */
// genext2fs.c
//
// ext2 filesystem generator for embedded systems
// Copyright (C) 2000 Xavier Bestel <xav@bes.tel>
//
// Please direct support requests to https://github.com/bestouff/genext2fs/issues
//
// 'du' portions taken from coreutils/du.c in busybox:
//	Copyright (C) 1999,2000 by Lineo, inc. and John Beppu
//	Copyright (C) 1999,2000,2001 by John Beppu <beppu@codepoet.org>
//	Copyright (C) 2002  Edward Betts <edward@debian.org>
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; version
// 2 of the License.
//
// Changes:
// 	 3 Jun 2000	Initial release
// 	 6 Jun 2000	Bugfix: fs size multiple of 8
// 			Bugfix: fill blocks with inodes
// 	14 Jun 2000	Bugfix: bad chdir() with -d option
// 			Bugfix: removed size=8n constraint
// 			Changed -d file to -f file
// 			Added -e option
// 	22 Jun 2000	Changed types for 64bits archs
// 	24 Jun 2000	Added endianness swap
// 			Bugfix: bad dir name lookup
// 	03 Aug 2000	Bugfix: ind. blocks endian swap
// 	09 Aug 2000	Bugfix: symlinks endian swap
// 	01 Sep 2000	Bugfix: getopt returns int, not char	proski@gnu.org
// 	10 Sep 2000	Bugfix: device nodes endianness		xavier.gueguen@col.bsf.alcatel.fr
// 			Bugfix: getcwd values for Solaris	xavier.gueguen@col.bsf.alcatel.fr
// 			Bugfix: ANSI scanf for non-GNU C	xavier.gueguen@col.bsf.alcatel.fr
// 	28 Jun 2001	Bugfix: getcwd differs for Solaris/GNU	mike@sowbug.com
// 	 8 Mar 2002	Bugfix: endianness swap of x-indirects
// 	23 Mar 2002	Bugfix: test for IFCHR or IFBLK was flawed
// 	10 Oct 2002	Added comments,makefile targets,	vsundar@ixiacom.com    
// 			endianess swap assert check.  
// 			Copyright (C) 2002 Ixia communications
// 	12 Oct 2002	Added support for triple indirection	vsundar@ixiacom.com
// 			Copyright (C) 2002 Ixia communications
// 	14 Oct 2002	Added support for groups		vsundar@ixiacom.com
// 			Copyright (C) 2002 Ixia communications
// 	 5 Jan 2003	Bugfixes: reserved inodes should be set vsundar@usc.edu
// 			only in the first group; directory names
// 			need to be null padded at the end; and 
// 			number of blocks per group should be a 
// 			multiple of 8. Updated md5 values. 
// 	 6 Jan 2003	Erik Andersen <andersee@debian.org> added
// 			mkfs.jffs2 compatible device table support,
// 			along with -q, -P, -U


/*
 * Allow fseeko/off_t to be 64-bit offsets to allow filesystems and
 * individual files >2GB.
 */
#define _FILE_OFFSET_BITS 64

#include <config.h>
#include <stdio.h>

#if HAVE_SYS_TYPES_H
# include <sys/types.h>
#endif

#if MAJOR_IN_MKDEV
# include <sys/mkdev.h>
#elif MAJOR_IN_SYSMACROS
# include <sys/sysmacros.h>
#endif

#if HAVE_SYS_STAT_H
# include <sys/stat.h>
#endif

#if STDC_HEADERS
# include <stdlib.h>
# include <stddef.h>
#else
# if HAVE_STDLIB_H
#  include <stdlib.h>
# endif
# if HAVE_STDDEF_H
#  include <stddef.h>
# endif
#endif

#if HAVE_STRING_H
# if !STDC_HEADERS && HAVE_MEMORY_H
#  include <memory.h>
# endif
# include <string.h>
#endif

#if HAVE_STRINGS_H
# include <strings.h>
#endif

#if HAVE_INTTYPES_H
# include <inttypes.h>
#else
# if HAVE_STDINT_H
#  include <stdint.h>
# endif
#endif

#if HAVE_UNISTD_H
# include <unistd.h>
#endif

#if HAVE_DIRENT_H
# include <dirent.h>
#else
# define dirent direct
# if HAVE_SYS_NDIR_H
#  include <sys/ndir.h>
# endif
# if HAVE_SYS_DIR_H
#  include <sys/dir.h>
# endif
# if HAVE_NDIR_H
#  include <ndir.h>
# endif
#endif

#if HAVE_LIBGEN_H
# include <libgen.h>
#endif

#include <stdarg.h>
#include <assert.h>
#include <time.h>
#include <ctype.h>
#include <errno.h>

#if HAVE_FCNTL_H
# include <fcntl.h>
#endif

#if HAVE_GETOPT_H
# include <getopt.h>
#endif

#if HAVE_LIMITS_H
# include <limits.h>
#endif

#ifdef HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#include <locale.h>
#endif

#if HAVE_LLISTXATTR
#include <sys/xattr.h>
#endif

#include "cache.h"

#define MIN(a, b) ((a) > (b) ? (b) : (a))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

#define FSLAYER_DIR   0
#define FSLAYER_TABLE 1
#define FSLAYER_TAR   2

struct fslayer {
	int type;
	char * path;
};

#define TAR_BLOCKSIZE 512
#define TAR_FULLFILENAME (100 + 155 + 2)

struct tar_header {
	char filename[100];
	char filemode[8];
	char uid[8];
	char gid[8];
	char filesize[12];
	char mtime[12];
	char checksum[8];
	char filetype;
	char linkedname[100];
	char ustar[8];
	char owner[32];
	char group[32];
	char major[8];
	char minor[8];
	char prefix[155];
};

#define STATS_DIR_BUCKETS 1024
struct stats_dir {
	char *path;
	unsigned long blocks;
	unsigned int used;
	struct stats_dir *next;
};

struct stats {
	unsigned long nblocks;
	unsigned long ninodes;
	const char *path;
	struct stats_dir *dirs[STATS_DIR_BUCKETS];
};


// used types

typedef signed char int8;
typedef unsigned char uint8;
typedef signed short int16;
typedef unsigned short uint16;
typedef signed int int32;
typedef unsigned int uint32;

// block size

static uint32 blocksize = 1024;
static int normalize_time = 0;
static long long normalized_time;
static int force_uid = 0, force_gid = 0;
static uint32 fixed_uid, fixed_gid;

#define SUPERBLOCK_OFFSET	1024
#define SUPERBLOCK_SIZE		1024

#define BLOCKSIZE         blocksize
#define ADDR_PER_BLOCK    (BLOCKSIZE / sizeof(uint32))
#define BLOCKS_PER_GROUP  8192
#define INODES_PER_GROUP  8192
/* Percentage of blocks that are reserved.*/
#define RESERVED_BLOCKS       5/100
#define MAX_RESERVED_BLOCKS  25/100

/* The default value for s_creator_os. */
#if defined(__linux__)    &&    defined(EXT2_OS_LINUX)
#define CREATOR_OS EXT2_OS_LINUX
#define CREATOR_OS_NAME "linux"
#else
#if defined(__GNU__)     &&     defined(EXT2_OS_HURD)
#define CREATOR_OS EXT2_OS_HURD
#define CREATOR_OS_NAME "hurd"
#else
#if defined(__FreeBSD__) &&     defined(EXT2_OS_FREEBSD)
#define CREATOR_OS EXT2_OS_FREEBSD
#define CREATOR_OS_NAME "freebsd"
#else
#if defined(LITES)         &&   defined(EXT2_OS_LITES)
#define CREATOR_OS EXT2_OS_LITES
#define CREATOR_OS_NAME "lites"
#else
#define CREATOR_OS EXT2_OS_LINUX /* by default */
#define CREATOR_OS_NAME "linux"
#endif /* defined(LITES) && defined(EXT2_OS_LITES) */
#endif /* defined(__FreeBSD__) && defined(EXT2_OS_FREEBSD) */
#endif /* defined(__GNU__)     && defined(EXT2_OS_HURD) */
#endif /* defined(__linux__)   && defined(EXT2_OS_LINUX) */


// inode block size (why is it != BLOCKSIZE ?!?)
/* The field i_blocks in the ext2 inode stores the number of data blocks
   but in terms of 512 bytes. That is what INODE_BLOCKSIZE represents.
   INOBLK is the number of such blocks in an actual disk block            */

#define INODE_BLOCKSIZE   512
#define INOBLK            (BLOCKSIZE / INODE_BLOCKSIZE)

// reserved inodes

#define EXT2_BAD_INO         1     // Bad blocks inode
#define EXT2_ROOT_INO        2     // Root inode
#define EXT2_ACL_IDX_INO     3     // ACL inode
#define EXT2_ACL_DATA_INO    4     // ACL inode
#define EXT2_BOOT_LOADER_INO 5     // Boot loader inode
#define EXT2_UNDEL_DIR_INO   6     // Undelete directory inode
#define EXT2_RESIZE_INO      7     // Reserved group descriptors inode
#define EXT3_JOURNAL_INO     8     // Journal inode
#define EXT2_FIRST_INO       11    // First non reserved inode

// magic number for ext2

#define EXT2_MAGIC_NUMBER  0xEF53


// direct/indirect block addresses

#define EXT2_NDIR_BLOCKS   11                    // direct blocks
#define EXT2_LINK_MAX      32000
#define EXT2_IND_BLOCK     12                    // indirect block
#define EXT2_DIND_BLOCK    13                    // double indirect block
#define EXT2_TIND_BLOCK    14                    // triple indirect block
#define EXT2_INIT_BLOCK    0xFFFFFFFF            // just initialized (not really a block address)

// codes for operating systems

#define EXT2_OS_LINUX           0
#define EXT2_OS_HURD            1
#define EXT2_OS_MASIX           2
#define EXT2_OS_FREEBSD         3
#define EXT2_OS_LITES           4

// end of a block walk

#define WALK_END           0xFFFFFFFE

// file modes

#define FM_IFMT    0170000	// format mask
#define FM_IFSOCK  0140000	// socket
#define FM_IFLNK   0120000	// symbolic link
#define FM_IFREG   0100000	// regular file

#define FM_IFBLK   0060000	// block device
#define FM_IFDIR   0040000	// directory
#define FM_IFCHR   0020000	// character device
#define FM_IFIFO   0010000	// fifo

#define FM_IMASK   0007777	// *all* perms mask for everything below

#define FM_ISUID   0004000	// SUID
#define FM_ISGID   0002000	// SGID
#define FM_ISVTX   0001000	// sticky bit

#define FM_IRWXU   0000700	// entire "user" mask
#define FM_IRUSR   0000400	// read
#define FM_IWUSR   0000200	// write
#define FM_IXUSR   0000100	// execute

#define FM_IRWXG   0000070	// entire "group" mask
#define FM_IRGRP   0000040	// read
#define FM_IWGRP   0000020	// write
#define FM_IXGRP   0000010	// execute

#define FM_IRWXO   0000007	// entire "other" mask
#define FM_IROTH   0000004	// read
#define FM_IWOTH   0000002	// write
#define FM_IXOTH   0000001	// execute

/* Defines for accessing group details */

// Number of groups in the filesystem
#define GRP_NBGROUPS(fs) \
	(1 + ((fs)->sb->s_blocks_count - (fs)->sb->s_first_data_block - 1) / \
	 (fs)->sb->s_blocks_per_group)

// Get group block bitmap (bbm) given the group number
#define GRP_GET_GROUP_BBM(fs,grp,bi) (get_blk((fs),(grp)->bg_block_bitmap,(bi)))
#define GRP_PUT_GROUP_BBM(bi) ( put_blk((bi)) )

// Get group inode bitmap (ibm) given the group number
#define GRP_GET_GROUP_IBM(fs,grp,bi) (get_blk((fs), (grp)->bg_inode_bitmap,(bi)))
#define GRP_PUT_GROUP_IBM(bi) ( put_blk((bi)) )

// Given an inode number find the group it belongs to
#define GRP_GROUP_OF_INODE(fs,nod) ( ((nod)-1) / (fs)->sb->s_inodes_per_group)

//Given an inode number get the inode bitmap that covers it
#define GRP_GET_INODE_BITMAP(fs,nod,bi,gi)				\
	( GRP_GET_GROUP_IBM((fs),get_gd(fs,GRP_GROUP_OF_INODE((fs),(nod)),gi),bi) )
#define GRP_PUT_INODE_BITMAP(bi,gi)		\
	( GRP_PUT_GROUP_IBM((bi)),put_gd((gi)) )

//Given an inode number find its offset within the inode bitmap that covers it
#define GRP_IBM_OFFSET(fs,nod) \
	( (nod) - GRP_GROUP_OF_INODE((fs),(nod))*(fs)->sb->s_inodes_per_group )

// Given a block number find the group it belongs to
#define GRP_GROUP_OF_BLOCK(fs,blk) ( ((blk)-(fs)->sb->s_first_data_block) / (fs)->sb->s_blocks_per_group)
	
//Given a block number get/put the block bitmap that covers it
#define GRP_GET_BLOCK_BITMAP(fs,blk,bi,gi)				\
	( GRP_GET_GROUP_BBM((fs),get_gd(fs,GRP_GROUP_OF_BLOCK((fs),(blk)),(gi)),(bi)) )
#define GRP_PUT_BLOCK_BITMAP(bi,gi)		\
	( GRP_PUT_GROUP_BBM((bi)),put_gd((gi)) )

//Given a block number find its offset within the block bitmap that covers it
#define GRP_BBM_OFFSET(fs,blk) \
	( ((blk)-(fs)->sb->s_first_data_block) % (fs)->sb->s_blocks_per_group + 1 )

// Does this block group have a superblock+GDT backup?
// With sparse_super: group 0, 1, and powers of 3, 5, 7.
static inline int
group_has_super(uint32 group)
{
	uint32 g;
	if(group <= 1)
		return 1;
	for(g = 3; g <= group; g *= 3)
		if(g == group) return 1;
	for(g = 5; g <= group; g *= 5)
		if(g == group) return 1;
	for(g = 7; g <= group; g *= 7)
		if(g == group) return 1;
	return 0;
}


#if PREFER_PORTABLE_SNPRINTF
static inline int
portable_snprintf(char *str, size_t n, const char *fmt, ...)
{
	int ret;
	va_list ap;
	va_start(ap, fmt);
	ret = vsprintf(str, fmt, ap);
	va_end(ap);
	return ret;
}
# define SNPRINTF portable_snprintf
#else
# define SNPRINTF snprintf
#endif /* PREFER_PORTABLE_SNPRINTF */

#if !HAVE_GETLINE
// getline() replacement for Darwin and Solaris etc.
// This code uses backward seeks (unless rchunk is set to 1) which can't work
// on pipes etc. However, add2fs_from_file() only calls getline() for
// regular files, so a larger rchunk and backward seeks are okay.

ssize_t 
getdelim(char **lineptr, size_t *n, int delim, FILE *stream)
{
	char *p;                    // reads stored here
	size_t const rchunk = 512;  // number of bytes to read
	size_t const mchunk = 512;  // number of extra bytes to malloc
	size_t m = rchunk + 1;      // initial buffer size
	
	if (*lineptr) {
		if (*n < m) {
			*lineptr = (char*)realloc(*lineptr, m);
			if (!*lineptr) return -1;
			*n = m;
		}
	} else {
		*lineptr = (char*)malloc(m);
		if (!*lineptr) return -1;
		*n = m;
	}

	m = 0; // record length including seperator

	do {
		size_t i;     // number of bytes read etc
		size_t j = 0; // number of bytes searched

		p = *lineptr + m;

		i = fread(p, 1, rchunk, stream);
		if (i < rchunk && ferror(stream))
			return -1;
		while (j < i) {
			++j;
			if (*p++ == (char)delim) {
				*p = '\0';
				if (j != i) {
					if (fseek(stream, j - i, SEEK_CUR))
						return -1;
					if (feof(stream))
						clearerr(stream);
				}
				m += j;
				return m;
			}
		}

		m += j;
		if (feof(stream)) {
			if (m) {
				(*lineptr)[m] = '\0';
				return m;
			}
			if (!i) return -1;
		}

		// allocate space for next read plus possible null terminator
		i = ((m + (rchunk + 1 > mchunk ? rchunk + 1 : mchunk) +
		      mchunk - 1) / mchunk) * mchunk;
		if (i != *n) {
			*lineptr = (char*)realloc(*lineptr, i);
			if (!*lineptr) return -1;
			*n = i;
		}
	} while (1);
}
#define getline(a,b,c) getdelim(a,b,'\n',c)
#endif /* HAVE_GETLINE */

static void error_msg_and_die(const char *s, ...);

/* Parse the whole argument and check the scaled range before any conversion
 * to an integer. Double precision preserves every supported block count. */
static double
parse_scaled_number(const char *nptr, double maximum)
{
	double f, m = 1;
	char *suffixptr;

	errno = 0;
	f = strtod(nptr, &suffixptr);
	if(suffixptr == nptr || errno == ERANGE)
		error_msg_and_die("invalid number: %s", nptr);

	if (*suffixptr) {
		if (!strcmp(suffixptr, "Ki"))
			m = 1 << 10;
		else if (!strcmp(suffixptr, "Mi"))
			m = 1 << 20;
		else if (!strcmp(suffixptr, "Gi"))
			m = 1 << 30;
		else if (!strcmp(suffixptr, "k"))
			m = 1000;
		else if (!strcmp(suffixptr, "M"))
			m = 1000 * 1000;
		else if (!strcmp(suffixptr, "G"))
			m = 1000 * 1000 * 1000;
		else
			error_msg_and_die("invalid numeric suffix: %s", nptr);
	}
	/* The ordered comparisons also reject NaN and infinity. */
	if(!(f >= 0 && f <= maximum / m))
		error_msg_and_die("number out of range: %s", nptr);
	return f * m;
}

static int
parse_scaled_int(const char *text)
{
	double value = parse_scaled_number(text, INT_MAX);
	if(value != (int)value)
		error_msg_and_die("expected a whole number: %s", text);
	return (int)value;
}

// endianness swap

static inline uint16
swab16(uint16 val)
{
	return (val >> 8) | (val << 8);
}

static inline uint32
swab32(uint32 val)
{
	return ((val>>24) | ((val>>8)&0xFF00) |
			((val<<8)&0xFF0000) | (val<<24));
}

static inline int
is_blk_empty(uint8 *b)
{
	uint32 i;
	uint32 *v = (uint32 *) b;

	for(i = 0; i < BLOCKSIZE / 4; i++)
		if (*v++)
			return 0;
	return 1;
}

// on-disk structures
// this trick makes me declare things only once
// (once for the structures, once for the endianness swap)

#define superblock_decl \
	udecl32(s_inodes_count)        /* Count of inodes in the filesystem */ \
	udecl32(s_blocks_count)        /* Count of blocks in the filesystem */ \
	udecl32(s_r_blocks_count)      /* Count of the number of reserved blocks */ \
	udecl32(s_free_blocks_count)   /* Count of the number of free blocks */ \
	udecl32(s_free_inodes_count)   /* Count of the number of free inodes */ \
	udecl32(s_first_data_block)    /* The first block which contains data */ \
	udecl32(s_log_block_size)      /* Indicator of the block size */ \
	decl32(s_log_frag_size)        /* Indicator of the size of the fragments */ \
	udecl32(s_blocks_per_group)    /* Count of the number of blocks in each block group */ \
	udecl32(s_frags_per_group)     /* Count of the number of fragments in each block group */ \
	udecl32(s_inodes_per_group)    /* Count of the number of inodes in each block group */ \
	udecl32(s_mtime)               /* The time that the filesystem was last mounted */ \
	udecl32(s_wtime)               /* The time that the filesystem was last written to */ \
	udecl16(s_mnt_count)           /* The number of times the file system has been mounted */ \
	decl16(s_max_mnt_count)        /* The number of times the file system can be mounted */ \
	udecl16(s_magic)               /* Magic number indicating ex2fs */ \
	udecl16(s_state)               /* Flags indicating the current state of the filesystem */ \
	udecl16(s_errors)              /* Flags indicating the procedures for error reporting */ \
	udecl16(s_minor_rev_level)     /* The minor revision level of the filesystem */ \
	udecl32(s_lastcheck)           /* The time that the filesystem was last checked */ \
	udecl32(s_checkinterval)       /* The maximum time permissable between checks */ \
	udecl32(s_creator_os)          /* Indicator of which OS created the filesystem */ \
	udecl32(s_rev_level)           /* The revision level of the filesystem */ \
	udecl16(s_def_resuid)          /* The default uid for reserved blocks */ \
	udecl16(s_def_resgid)          /* The default gid for reserved blocks */ \
	/* rev 1 version fields start here */ \
	udecl32(s_first_ino) 		/* First non-reserved inode */	\
	udecl16(s_inode_size) 		/* size of inode structure */	\
	udecl16(s_block_group_nr) 	/* block group # of this superblock */ \
	udecl32(s_feature_compat) 	/* compatible feature set */	\
	udecl32(s_feature_incompat) 	/* incompatible feature set */	\
	udecl32(s_feature_ro_compat) 	/* readonly-compatible feature set */ \
	utdecl8(s_uuid,16)		/* 128-bit uuid for volume */	\
	utdecl8(s_volume_name,16) 	/* volume name */		\
	utdecl8(s_last_mounted,64) 	/* directory where last mounted */ \
	udecl32(s_algorithm_usage_bitmap) /* For compression */ \
	udecl8(s_prealloc_blocks) \
	udecl8(s_prealloc_dir_blocks) \
	udecl16(s_reserved_gdt_blocks) /* GDT blocks reserved per backup group */ \
	utdecl8(s_journal_uuid,16) \
	udecl32(s_journal_inum) \
	udecl32(s_journal_dev) \
	udecl32(s_last_orphan) \
	utdecl32(s_hash_seed,4) \
	udecl8(s_def_hash_version) \
	udecl8(s_jnl_backup_type) \
	udecl16(s_reserved_word_pad) \
	udecl32(s_default_mount_opts) \
	udecl32(s_first_meta_bg) \
	udecl32(s_mkfs_time) \
	utdecl32(s_jnl_blocks,17)       /* Backup of journal block pointers and size */

#define EXT2_GOOD_OLD_FIRST_INO	11
#define EXT2_GOOD_OLD_INODE_SIZE 128
#define EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER	0x0001
#define EXT2_FEATURE_RO_COMPAT_LARGE_FILE	0x0002
#define EXT2_FEATURE_COMPAT_EXT_ATTR		0x0008
#define EXT2_FEATURE_INCOMPAT_FILETYPE		0x0002
#define EXT4_FEATURE_INCOMPAT_EXTENTS             0x0040
#define EXT4_EXTENTS_FL                          0x00080000
#define EXT4_EXT_MAGIC                           0xf30a
#define EXT4_EXT_MAX_DEPTH                       5
#define EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE       0x0040
#define EXT4_INODE_SIZE                          256
#define EXT4_TIME_MIN                            (-2147483647LL - 1)
#define EXT4_TIME_MAX                            0x37fffffffLL
#define EXT4_FEATURE_RO_COMPAT_METADATA_CSUM     0x0400
#define EXT4_INODE_CHECKSUM_LO                   0x7c
#define EXT4_SUPER_CHECKSUM                      0x3fc
#define EXT4_DIR_TAIL_SIZE                       12
#define EXT4_FT_DIR_CSUM                         0xde

/* Creation policy only: mapping is always selected by the inode flag. */
static int ext4_profile;
static uint8 creation_uuid[16];
#define EXT3_FEATURE_COMPAT_HAS_JOURNAL		0x0004
#define EXT2_FEATURE_COMPAT_RESIZE_INODE		0x0010

// extended attributes on-disk structures

#define EXT2_XATTR_MAGIC	0xEA020000
#define EXT2_XATTR_PAD		4
#define EXT2_XATTR_ROUND	(EXT2_XATTR_PAD - 1)
#define EXT2_XATTR_LEN(name_len) \
	(((name_len) + EXT2_XATTR_ROUND + \
	sizeof(struct ext2_xattr_entry)) & ~EXT2_XATTR_ROUND)
#define EXT2_XATTR_SIZE(size) \
	(((size) + EXT2_XATTR_ROUND) & ~EXT2_XATTR_ROUND)
#define EXT2_XATTR_NEXT(entry) \
	((struct ext2_xattr_entry *)((uint8 *)(entry) + EXT2_XATTR_LEN((entry)->e_name_len)))

// xattr name index values
#define EXT2_XATTR_INDEX_USER			1
#define EXT2_XATTR_INDEX_POSIX_ACL_ACCESS	2
#define EXT2_XATTR_INDEX_POSIX_ACL_DEFAULT	3
#define EXT2_XATTR_INDEX_TRUSTED		4
#define EXT2_XATTR_INDEX_SECURITY		6

struct ext2_xattr_header {
	uint32 h_magic;
	uint32 h_refcount;
	uint32 h_blocks;
	uint32 h_hash;
	uint32 h_checksum;
	uint32 h_reserved[3];
};

struct ext2_xattr_entry {
	uint8  e_name_len;
	uint8  e_name_index;
	uint16 e_value_offs;
	uint32 e_value_block;
	uint32 e_value_size;
	uint32 e_hash;
	char   e_name[0];
};

#define groupdescriptor_decl \
	udecl32(bg_block_bitmap)       /* Block number of the block bitmap */ \
	udecl32(bg_inode_bitmap)       /* Block number of the inode bitmap */ \
	udecl32(bg_inode_table)        /* Block number of the inode table */ \
	udecl16(bg_free_blocks_count)  /* Free blocks in the group */ \
	udecl16(bg_free_inodes_count)  /* Free inodes in the group */ \
	udecl16(bg_used_dirs_count)    /* Number of directories in the group */ \
	udecl16(bg_flags) \
	udecl32(bg_exclude_bitmap_lo) \
	udecl16(bg_block_bitmap_csum_lo) \
	udecl16(bg_inode_bitmap_csum_lo) \
	udecl16(bg_itable_unused_lo) \
	udecl16(bg_checksum)

#define inode_decl \
	udecl16(i_mode)                /* Entry type and file mode */ \
	udecl16(i_uid)                 /* User id */ \
	udecl32(i_size)                /* File/dir size in bytes */ \
	udecl32(i_atime)               /* Last access time */ \
	udecl32(i_ctime)               /* Inode change time */ \
	udecl32(i_mtime)               /* Last modification time */ \
	udecl32(i_dtime)               /* Deletion time */ \
	udecl16(i_gid)                 /* Group id */ \
	udecl16(i_links_count)         /* Number of (hard) links to this inode */ \
	udecl32(i_blocks)              /* Number of blocks used (1 block = 512 bytes) */ \
	udecl32(i_flags)               /* ??? */ \
	udecl32(i_reserved1) \
	utdecl32(i_block,15)           /* Blocks table */ \
	udecl32(i_version)             /* ??? */ \
	udecl32(i_file_acl)            /* File access control list */ \
	udecl32(i_dir_acl)             /* Directory access control list */ \
	udecl32(i_faddr)               /* Fragment address */ \
	udecl8(i_frag)                 /* Fragments count*/ \
	udecl8(i_fsize)                /* Fragment size */ \
	udecl16(i_pad1) \
	udecl16(i_uid_high)            /* High 16 bits of user id */ \
	udecl16(i_gid_high)            /* High 16 bits of group id */

#define directory_decl \
	udecl32(d_inode)               /* Inode entry */ \
	udecl16(d_rec_len)             /* Total size on record */ \
	udecl8(d_name_len)             /* Size of entry name (at most 255) */ \
	udecl8(d_file_type)            /* Zero unless FILETYPE is enabled */

#define decl8(x) int8 x;
#define udecl8(x) uint8 x;
#define utdecl8(x,n) uint8 x[n];
#define decl16(x) int16 x;
#define udecl16(x) uint16 x;
#define decl32(x) int32 x;
#define udecl32(x) uint32 x;
#define utdecl32(x,n) uint32 x[n];

typedef struct
{
	superblock_decl
	uint32 s_reserved[172];       // Reserved
} superblock;

typedef struct
{
	groupdescriptor_decl
} groupdescriptor;

typedef struct
{
	inode_decl
	uint32 i_reserved2[1];
} inode;

/* Layout of the initialized extra area, following the fixed 128-byte prefix.
 * These fields remain little-endian in the backing record, not host scalars. */
typedef struct {
	uint16 i_extra_isize, i_checksum_hi;
	uint32 i_ctime_extra, i_mtime_extra, i_atime_extra;
	uint32 i_crtime, i_crtime_extra, i_version_hi, i_projid;
} inode_extra;

typedef struct
{
	directory_decl
} directory;

typedef struct {
	uint32 reserved_zero1;
	uint16 rec_len;
	uint8 reserved_zero2, file_type;
	uint32 checksum;
} directory_tail;

typedef uint8 *block;

/* JBD superblocks use big-endian words, unlike the ext2 metadata. */
typedef struct {
	uint32 magic, blocktype, header_sequence;
	uint32 blocksize, maxlen, first;
	uint32 sequence, start, error;
	uint32 feature_compat, feature_incompat, feature_ro_compat;
	uint8 uuid[16];
	uint32 nr_users;
	uint32 reserved[239];
} journal_superblock;

/* Logical position and allocated-block accounting are independent. */
typedef struct
{
	unsigned long long logical;
	uint32 bnum;
} blockwalker;

#define HDLINK_CNT   16
struct hdlink_s
{
	dev_t	src_device;
	ino_t	src_inode;
	uint32	dst_nod;
};

struct hdlinks_s
{
	int32 count;
	struct hdlink_s *hdl;
};

/* Filesystem structure that support groups */
typedef struct
{
	FILE *f;
	superblock *sb;
	int swapit;
	int32 hdlink_cnt;
	struct hdlinks_s hdlinks;

	int holes;
	long long timestamp; /* Selected creation time; also the ext4 birthtime. */

	listcache blks;
	listcache gds;
	listcache inodes;
	listcache blkmaps;

	uint32 *blk_alloc_hint;  // per-group byte offset hint for block bitmap scan
	uint32 *ino_alloc_hint;  // per-group byte offset hint for inode bitmap scan
} filesystem;

// now the endianness swap

#undef decl8
#undef udecl8
#undef utdecl8
#undef decl16
#undef udecl16
#undef decl32
#undef udecl32
#undef utdecl32

#define decl8(x)
#define udecl8(x)
#define utdecl8(x,n)
#define decl16(x) this->x = swab16(this->x);
#define udecl16(x) this->x = swab16(this->x);
#define decl32(x) this->x = swab32(this->x);
#define udecl32(x) this->x = swab32(this->x);
#define utdecl32(x,n) { int i; for(i=0; i<n; i++) this->x[i] = swab32(this->x[i]); }

static void
swap_sb(superblock *sb)
{
#define this sb
	superblock_decl
#undef this
}

static void
swap_gd(groupdescriptor *gd)
{
#define this gd
	groupdescriptor_decl
#undef this
}

static void
swap_nod(inode *nod, int to_disk)
{
	uint8 payload[sizeof(nod->i_block)];
	uint32 flags = to_disk ? nod->i_flags : swab32(nod->i_flags);
	if(flags & EXT4_EXTENTS_FL)
		memcpy(payload, nod->i_block, sizeof(payload));
#define this nod
	inode_decl
#undef this
	/* Extent roots mix 16- and 32-bit fields and stay disk-endian. */
	if(flags & EXT4_EXTENTS_FL)
		memcpy(nod->i_block, payload, sizeof(payload));
}

static void
swap_dir(directory *dir)
{
#define this dir
	directory_decl
#undef this
}

static void
swap_block(block b)
{
	uint32 i;
	uint32 *blk = (uint32*)b;
	for(i = 0; i < BLOCKSIZE/4; i++)
		blk[i] = swab32(blk[i]);
}

static void
swap_xattr(block b)
{
	struct ext2_xattr_header *hdr = (struct ext2_xattr_header *)b;
	size_t offset = sizeof(*hdr);

	hdr->h_magic = swab32(hdr->h_magic);
	hdr->h_refcount = swab32(hdr->h_refcount);
	hdr->h_blocks = swab32(hdr->h_blocks);
	hdr->h_hash = swab32(hdr->h_hash);
	hdr->h_checksum = swab32(hdr->h_checksum);

	while(offset <= BLOCKSIZE - sizeof(uint32)) {
		struct ext2_xattr_entry *entry;
		uint32 sentinel;
		size_t length;
		memcpy(&sentinel, b + offset, sizeof(sentinel));
		if(!sentinel) return;
		if(BLOCKSIZE - offset < sizeof(*entry))
			error_msg_and_die("truncated extended attribute entry");
		entry = (struct ext2_xattr_entry *)(b + offset);
		length = EXT2_XATTR_LEN(entry->e_name_len);
		if(length > BLOCKSIZE - offset)
			error_msg_and_die("extended attribute name exceeds block");
		entry->e_value_offs = swab16(entry->e_value_offs);
		entry->e_value_block = swab32(entry->e_value_block);
		entry->e_value_size = swab32(entry->e_value_size);
		entry->e_hash = swab32(entry->e_hash);
		offset += length;
	}
	error_msg_and_die("missing extended attribute terminator");
}

#undef decl8
#undef udecl8
#undef utdecl8
#undef decl16
#undef udecl16
#undef decl32
#undef udecl32
#undef utdecl32

static char * app_name;
static const char *const memory_exhausted = "memory exhausted";

// error (un)handling
static void
verror_msg(const char *s, va_list p)
{
	fflush(stdout);
	fprintf(stderr, "%s: ", app_name);
	vfprintf(stderr, s, p);
}
static void
error_msg(const char *s, ...)
{
	va_list p;
	va_start(p, s);
	verror_msg(s, p);
	va_end(p);
	putc('\n', stderr);
}

static void
error_msg_and_die(const char *s, ...)
{
	va_list p;
	va_start(p, s);
	verror_msg(s, p);
	va_end(p);
	putc('\n', stderr);
	exit(EXIT_FAILURE);
}

static void
vperror_msg(const char *s, va_list p)
{
	int err = errno;
	if (s == 0)
		s = "";
	verror_msg(s, p);
	if (*s)
		s = ": ";
	fprintf(stderr, "%s%s\n", s, strerror(err));
}

static void
perror_msg(const char *s, ...)
{
	va_list p;
	va_start(p, s);
	vperror_msg(s, p);
	va_end(p);
}

static void
perror_msg_and_die(const char *s, ...)
{
	va_list p;
	va_start(p, s);
	vperror_msg(s, p);
	va_end(p);
	exit(EXIT_FAILURE);
}

static FILE *
xfopen(const char *path, const char *mode)
{
	FILE *fp;
	if ((fp = fopen(path, mode)) == NULL)
		perror_msg_and_die("%s", path);
	return fp;
}

static char *
xstrdup(const char *s)
{
	char *t;

	if (s == NULL)
		return NULL;
	t = strdup(s);
	if (t == NULL)
		error_msg_and_die(memory_exhausted);
	return t;
}

static int
is_hardlink(filesystem *fs, dev_t device, ino_t inode)
{
	int i;

	for(i = 0; i < fs->hdlinks.count; i++) {
		if(fs->hdlinks.hdl[i].src_device == device &&
		   fs->hdlinks.hdl[i].src_inode == inode)
			return i;
	}
	return -1;
}

// printf helper macro
#define plural(a) (a), ((a) == 1) ? "" : "s"

// temporary working block
static inline uint8 *
get_workblk(void)
{
	unsigned char* b=calloc(1,BLOCKSIZE);
	if (!b)
		error_msg_and_die("get_workblk() failed, out of memory");
	return b;
}
static inline void
free_workblk(block b)
{
	free(b);
}

/* Rounds qty upto a multiple of siz. siz should be a power of 2 */
static inline uint32
rndup(uint32 qty, uint32 siz)
{
	return (qty + (siz - 1)) & ~(siz - 1);
}

// check if something is allocated in the bitmap
static inline uint32
allocated(block b, uint32 item)
{
	return b[(item-1) / 8] & (1 << ((item-1) % 8));
}

// Used by get_blk/put_blk to hold information about a block owned
// by the user.
typedef struct
{
	cache_link link;

	filesystem *fs;
	uint32 blk;
	uint8 *b;
	uint32 usecount;
} blk_info;

#define MAX_FREE_CACHE_BLOCKS 100

static uint32
blk_elem_val(cache_link *elem)
{
	blk_info *bi = container_of(elem, blk_info, link);
	return bi->blk;
}

static void
blk_freed(cache_link *elem)
{
	blk_info *bi = container_of(elem, blk_info, link);

	if (fseeko(bi->fs->f, ((off_t) bi->blk) * BLOCKSIZE, SEEK_SET))
		perror_msg_and_die("fseek");
	if (fwrite(bi->b, BLOCKSIZE, 1, bi->fs->f) != 1)
		perror_msg_and_die("get_blk: write");
	free(bi->b);
	free(bi);
}

// Return a given block from a filesystem.  Make sure to call
// put_blk when you are done with it.
static inline uint8 *
get_blk(filesystem *fs, uint32 blk, blk_info **rbi)
{
	cache_link *curr;
	blk_info *bi;

	if (blk >= fs->sb->s_blocks_count)
		error_msg_and_die("Internal error, block out of range");

	curr = cache_find(&fs->blks, blk);
	if (curr) {
		bi = container_of(curr, blk_info, link);
		bi->usecount++;
		goto out;
	}

	bi = malloc(sizeof(*bi));
	if (!bi)
		error_msg_and_die("get_blk: out of memory");
	bi->fs = fs;
	bi->blk = blk;
	bi->usecount = 1;
	bi->b = malloc(BLOCKSIZE);
	if (!bi->b)
		error_msg_and_die("get_blk: out of memory");
	cache_add(&fs->blks, &bi->link);
	if (fseeko(fs->f, ((off_t) blk) * BLOCKSIZE, SEEK_SET))
		perror_msg_and_die("fseek");
	if (fread(bi->b, BLOCKSIZE, 1, fs->f) != 1) {
		if (ferror(fs->f))
			perror_msg_and_die("fread");
		memset(bi->b, 0, BLOCKSIZE);
	}

out:
	*rbi = bi;
	return bi->b;
}

static inline void
put_blk(blk_info *bi)
{
	if (bi->usecount == 0)
		error_msg_and_die("Internal error: put_blk usecount zero");
	bi->usecount--;
	if (bi->usecount == 0)
		/* Free happens in the cache code */
		cache_item_set_unused(&bi->fs->blks, &bi->link);
}

typedef struct
{
	cache_link link;

	filesystem *fs;
	int gds;
	blk_info *bi;
	groupdescriptor *gd;
	uint32 usecount;
} gd_info;

#define MAX_FREE_CACHE_GDS 100

static uint32
gd_elem_val(cache_link *elem)
{
	gd_info *gi = container_of(elem, gd_info, link);
	return gi->gds;
}

static void
gd_freed(cache_link *elem)
{
	gd_info *gi = container_of(elem, gd_info, link);

	if (gi->fs->swapit)
		swap_gd(gi->gd);
	put_blk(gi->bi);
	free(gi);
}

#define GDS_START ((SUPERBLOCK_OFFSET + SUPERBLOCK_SIZE + BLOCKSIZE - 1) / BLOCKSIZE)
#define GDS_PER_BLOCK (BLOCKSIZE / sizeof(groupdescriptor))
// the group descriptors are aligned on the block size
static inline groupdescriptor *
get_gd(filesystem *fs, uint32 no, gd_info **rgi)
{
	uint32 gdblk;
	uint32 offset;
	gd_info *gi;
	cache_link *curr;

	if (no >= GRP_NBGROUPS(fs))
		error_msg_and_die("Internal error, group out of range");
	curr = cache_find(&fs->gds, no);
	if (curr) {
		gi = container_of(curr, gd_info, link);
		gi->usecount++;
		goto out;
	}

	gi = malloc(sizeof(*gi));
	if (!gi)
		error_msg_and_die("get_gd: out of memory");
	gi->fs = fs;
	gi->gds = no;
	gi->usecount = 1;
	gdblk = GDS_START + (no / GDS_PER_BLOCK);
	offset = no % GDS_PER_BLOCK;
	gi->gd = ((groupdescriptor *) get_blk(fs, gdblk, &gi->bi)) + offset;
	cache_add(&fs->gds, &gi->link);
	if (fs->swapit)
		swap_gd(gi->gd);
 out:
	*rgi = gi;

	return gi->gd;
}

static inline void
put_gd(gd_info *gi)
{
	if (gi->usecount == 0)
		error_msg_and_die("Internal error: put_gd usecount zero");

	gi->usecount--;
	if (gi->usecount == 0)
		/* Free happens in the cache code */
		cache_item_set_unused(&gi->fs->gds, &gi->link);
}

// Used by get_blkmap/put_blkmap to hold information about an block map
// owned by the user.
typedef struct
{
	cache_link link;

	filesystem *fs;
	uint32 blk;
	uint8 *b;
	blk_info *bi;
	uint32 usecount;
} blkmap_info;

#define MAX_FREE_CACHE_BLOCKMAPS 100

static uint32
blkmap_elem_val(cache_link *elem)
{
	blkmap_info *bmi = container_of(elem, blkmap_info, link);
	return bmi->blk;
}

static void
blkmap_freed(cache_link *elem)
{
	blkmap_info *bmi = container_of(elem, blkmap_info, link);

	if (bmi->fs->swapit)
		swap_block(bmi->b);
	put_blk(bmi->bi);
	free(bmi);
}

// Return a given block map from a filesystem.  Make sure to call
// put_blkmap when you are done with it.
static inline uint32 *
get_blkmap(filesystem *fs, uint32 blk, blkmap_info **rbmi)
{
	blkmap_info *bmi;
	cache_link *curr;

	curr = cache_find(&fs->blkmaps, blk);
	if (curr) {
		bmi = container_of(curr, blkmap_info, link);
		bmi->usecount++;
		goto out;
	}

	bmi = malloc(sizeof(*bmi));
	if (!bmi)
		error_msg_and_die("get_blkmap: out of memory");
	bmi->fs = fs;
	bmi->blk = blk;
	bmi->b = get_blk(fs, blk, &bmi->bi);
	bmi->usecount = 1;
	cache_add(&fs->blkmaps, &bmi->link);

	if (fs->swapit)
		swap_block(bmi->b);
 out:
	*rbmi = bmi;
	return (uint32 *) bmi->b;
}

static inline void
put_blkmap(blkmap_info *bmi)
{
	if (bmi->usecount == 0)
		error_msg_and_die("Internal error: put_blkmap usecount zero");

	bmi->usecount--;
	if (bmi->usecount == 0)
		/* Free happens in the cache code */
		cache_item_set_unused(&bmi->fs->blkmaps, &bmi->link);
}

// Used by get_nod/put_nod to hold information about an inode owned
// by the user.
typedef struct
{
	cache_link link;

	filesystem *fs;
	uint32 nod;
	uint8 *b;
	blk_info *bi;
	inode *itab;
	uint32 usecount;
} nod_info;

#define MAX_FREE_CACHE_INODES 100

static uint32
inode_elem_val(cache_link *elem)
{
	nod_info *ni = container_of(elem, nod_info, link);
	return ni->nod;
}

static void
inode_freed(cache_link *elem)
{
	nod_info *ni = container_of(elem, nod_info, link);

	if (ni->fs->swapit)
		swap_nod(ni->itab, 1);
	put_blk(ni->bi);
	free(ni);
}

static unsigned
inode_record_size(filesystem *fs)
{
	return fs->sb->s_rev_level ? fs->sb->s_inode_size : EXT2_GOOD_OLD_INODE_SIZE;
}

static unsigned
creation_inode_size(void)
{
	return ext4_profile ? EXT4_INODE_SIZE : EXT2_GOOD_OLD_INODE_SIZE;
}

#define INODES_PER_BLOCK(fs) (BLOCKSIZE / inode_record_size(fs))
#define EXTRA_OFFSET(field) (sizeof(inode) + offsetof(inode_extra, field))

// Return a given inode from a filesystem.  Make sure to call
// put_nod when you are done with it.
static inline inode *
get_nod(filesystem *fs, uint32 nod, nod_info **rni)
{
	uint32 grp, boffset, offset;
	cache_link *curr;
	groupdescriptor *gd;
	gd_info *gi;
	nod_info *ni;

	if (!nod || nod > fs->sb->s_inodes_count)
		error_msg_and_die("Internal error, inode out of range");
	curr = cache_find(&fs->inodes, nod);
	if (curr) {
		ni = container_of(curr, nod_info, link);
		ni->usecount++;
		goto out;
	}

	ni = malloc(sizeof(*ni));
	if (!ni)
		error_msg_and_die("get_nod: out of memory");
	ni->fs = fs;
	ni->nod = nod;
	ni->usecount = 1;
	cache_add(&fs->inodes, &ni->link);

	offset = GRP_IBM_OFFSET(fs,nod) - 1;
	boffset = offset / INODES_PER_BLOCK(fs);
	offset %= INODES_PER_BLOCK(fs);
	grp = GRP_GROUP_OF_INODE(fs,nod);
	gd = get_gd(fs, grp, &gi);
	if(gd->bg_inode_table >= fs->sb->s_blocks_count ||
	   boffset >= fs->sb->s_blocks_count - gd->bg_inode_table)
		error_msg_and_die("inode table out of range in group %u", grp);
	ni->b = get_blk(fs, gd->bg_inode_table + boffset, &ni->bi);
	ni->itab = (inode *)(ni->b + offset * inode_record_size(fs));
	if (fs->swapit)
		swap_nod(ni->itab, 0);
	put_gd(gi);
 out:
	*rni = ni;
	return ni->itab;
}

static inline void
put_nod(nod_info *ni)
{
	if (ni->usecount == 0)
		error_msg_and_die("Internal error: put_nod usecount zero");

	ni->usecount--;
	if (ni->usecount == 0)
		/* Free happens in the cache code */
		cache_item_set_unused(&ni->fs->inodes, &ni->link);
}

// Used to hold state information while walking a directory inode.
typedef struct
{
	directory d;
	filesystem *fs;
	uint32 nod;
	uint8 *last_d;
	uint8 *b;
	blk_info *bi;
	int need_flush;
} dirwalker;

static unsigned
directory_data_size(filesystem *fs)
{
	return BLOCKSIZE - (fs->sb->s_feature_ro_compat & EXT4_FEATURE_RO_COMPAT_METADATA_CSUM ? EXT4_DIR_TAIL_SIZE : 0);
}

static void
init_directory_tail(filesystem *fs, uint8 *buffer)
{
	if(directory_data_size(fs) != BLOCKSIZE) {
		uint8 *tail = buffer + directory_data_size(fs);
		memset(tail, 0, EXT4_DIR_TAIL_SIZE);
		tail[4] = EXT4_DIR_TAIL_SIZE; /* little-endian rec_len = 12 */
		tail[7] = EXT4_FT_DIR_CSUM;
	}
}

static void
init_empty_directory_block(filesystem *fs, uint8 *buffer)
{
	unsigned usable = directory_data_size(fs);
	memset(buffer, 0, BLOCKSIZE);
	((directory *)buffer)->d_rec_len = fs->swapit ? swab16(usable) : usable;
	init_directory_tail(fs, buffer);
}

// Check that the current directory entry fits in the block, has a valid
// record length and name length, so a corrupt -x image cannot make a walker
// read past the block or loop forever on d_rec_len == 0.
static inline void
check_dir_entry(const dirwalker *dw)
{
	uint32 off = (uint32)(dw->last_d - dw->b);
	unsigned usable = directory_data_size(dw->fs);
	if (off > usable - sizeof(directory) ||
	    dw->d.d_rec_len < sizeof(directory) ||
	    (dw->d.d_rec_len & 3) != 0 ||
	    dw->d.d_rec_len > usable - off ||
	    dw->d.d_name_len > dw->d.d_rec_len - sizeof(directory))
		error_msg_and_die("corrupt directory entry in block %u", dw->nod);
}

// Start a directory walk on the given inode.  You must pass in a
// dirwalker structure, then use that dirwalker for future operations.
// Call put_dir when you are done walking the directory.
// After put_dir, do not use the old pointer returned by get_dir or next_dir.
static inline directory *
get_dir(filesystem *fs, uint32 nod, dirwalker *dw)
{
	dw->fs = fs;
	dw->b = get_blk(fs, nod, &dw->bi);
	dw->nod = nod;
	dw->last_d = dw->b;
	dw->need_flush = 1;

	memcpy(&dw->d, dw->last_d, sizeof(directory));
	if (fs->swapit)
		swap_dir(&dw->d);
	check_dir_entry(dw);
	return &dw->d;
}

// Move to the next directory.
static inline directory *
next_dir(dirwalker *dw)
{
	uint8 *next_d;

	check_dir_entry(dw);
	next_d = dw->last_d + dw->d.d_rec_len;

	if (dw->need_flush) {
		if (dw->fs->swapit)
			swap_dir(&dw->d);
		memcpy(dw->last_d, &dw->d, sizeof(directory));
	}

	if (next_d - dw->b > directory_data_size(dw->fs) - sizeof(directory)) {
		// no more directories in block b
		dw->need_flush = 0;
		return NULL;
	}

	dw->last_d = next_d;
	memcpy(&dw->d, next_d, sizeof(directory));
	if (dw->fs->swapit)
		swap_dir(&dw->d);
	return &dw->d;
}

// Call then when you are done with the directory walk.
static inline void
put_dir(dirwalker *dw)
{
	if (dw->need_flush) {
		// walk ended before reaching the end of block b
		if (dw->fs->swapit)
			swap_dir(&dw->d);
		memcpy(dw->last_d, &dw->d, sizeof(directory));
	}

	if (dw->nod == 0)
		free_workblk(dw->b);
	else
		put_blk(dw->bi);
}

static uint8
inode_file_type(filesystem *fs, uint32 nod)
{
	nod_info *ni;
	uint16 mode;
	if(!nod || !(fs->sb->s_feature_incompat & EXT2_FEATURE_INCOMPAT_FILETYPE))
		return 0;
	mode = get_nod(fs, nod, &ni)->i_mode & FM_IFMT;
	put_nod(ni);
	switch(mode) {
	case FM_IFREG: return 1;
	case FM_IFDIR: return 2;
	case FM_IFCHR: return 3;
	case FM_IFBLK: return 4;
	case FM_IFIFO: return 5;
	case FM_IFSOCK: return 6;
	case FM_IFLNK: return 7;
	default: return 0;
	}
}

// Create a new directory block with the given inode as it's destination
// and append it to the current dirwalker.
static directory *
new_dir(filesystem *fs, uint32 dnod, const char *name, int nlen, dirwalker *dw)
{
	directory *d;

	dw->fs = fs;
	dw->b = get_workblk();
	dw->nod = 0;
	dw->last_d = dw->b;
	dw->need_flush = 1;
	d = &dw->d;
	d->d_inode = dnod;
	d->d_file_type = inode_file_type(fs, dnod);
	d->d_rec_len = directory_data_size(fs);
	init_directory_tail(fs, dw->b);
	d->d_name_len = nlen;
	strncpy(((char *) dw->last_d) + sizeof(directory), name, nlen);
	return d;
}

// Shrink the current directory entry, make a new one with the free
// space, and return the new directory entry (making it current).
static inline directory *
shrink_dir(dirwalker *dw, uint32 nod, const char *name, int nlen)
{
	int reclen, preclen;
	directory *d = &dw->d;

	reclen = d->d_rec_len;
	d->d_rec_len = sizeof(directory) + rndup(d->d_name_len, 4);
	preclen = d->d_rec_len;
	reclen -= preclen;
	if (dw->fs->swapit)
		swap_dir(&dw->d);
	memcpy(dw->last_d, &dw->d, sizeof(directory));

	dw->last_d = dw->last_d + preclen;
	d->d_rec_len = reclen;
	d->d_inode = nod;
	d->d_file_type = inode_file_type(dw->fs, nod);
	d->d_name_len = nlen;
	strncpy(((char *) dw->last_d) + sizeof(directory), name, nlen);

	return d;
}

// Return the current block the directory is walking
static inline uint8 *
dir_data(dirwalker *dw)
{
	return dw->b;
}

// Return the pointer to the name for the current directory
static inline char *
dir_name(dirwalker *dw)
{
	return ((char *) dw->last_d) + sizeof(directory);
}

// Set the name for the current directory.  Note that this doesn't
// verify that there is space for the directory name, you must do
// that yourself.
static void
dir_set_name(dirwalker *dw, const char *name, int nlen)
{
	dw->d.d_name_len = nlen;
	strncpy(((char *) dw->last_d) + sizeof(directory), name, nlen);
}

// allocate a given block/inode in the bitmap
// allocate first free if item == 0
// hint (if non-NULL) points to the byte offset to start scanning from,
// and is updated on success for amortized O(1) sequential allocation
static uint32
allocate(block b, uint32 item, uint32 *hint, uint32 limit)
{
	if(limit > BLOCKSIZE * 8 || item > limit)
		error_msg_and_die("bitmap allocation out of range");
	if(!item)
	{
		uint32 i;
		uint32 start = hint ? *hint : 0;
		for(i = start; i < (limit + 7) / 8; i++)
		{
			uint8 bits = b[i];
			if(bits != (uint8)-1)
			{
				item = i * 8 + __builtin_ctz(~bits) + 1;
				if(item > limit) return 0;
				break;
			}
		}
		if(!item)
			return 0;
		if(hint)
			*hint = i;
	}
	b[(item-1) / 8] |= (1 << ((item-1) % 8));
	return item;
}

static uint32
group_block_count(filesystem *fs, uint32 group)
{
	uint32 first = fs->sb->s_first_data_block + group * fs->sb->s_blocks_per_group;
	return MIN(fs->sb->s_blocks_per_group, fs->sb->s_blocks_count - first);
}

static uint32
group_inode_count(filesystem *fs, uint32 group)
{
	unsigned long long first = (unsigned long long)group * fs->sb->s_inodes_per_group;
	if(first >= fs->sb->s_inodes_count) return 0;
	return MIN(fs->sb->s_inodes_per_group, fs->sb->s_inodes_count - first);
}

// deallocate a given block/inode
static void
deallocate(block b, uint32 item)
{
	b[(item-1) / 8] &= ~(1 << ((item-1) % 8));
}

// allocate a block
static uint32
alloc_blk(filesystem *fs, uint32 nod)
{
	uint32 bk=0;
	uint32 grp,nbgroups;
	blk_info *bi;
	groupdescriptor *gd;
	gd_info *gi;

	grp = GRP_GROUP_OF_INODE(fs,nod);
	nbgroups = GRP_NBGROUPS(fs);
	gd = get_gd(fs, grp, &gi);
	if (gd->bg_free_blocks_count) {
		bk = allocate(GRP_GET_GROUP_BBM(fs, gd, &bi), 0,
			      &fs->blk_alloc_hint[grp], group_block_count(fs, grp));
		GRP_PUT_GROUP_BBM(bi);
	}
	put_gd(gi);
	if (!bk) {
		for (grp=0; grp<nbgroups && !bk; grp++) {
			gd = get_gd(fs, grp, &gi);
			if (gd->bg_free_blocks_count) {
				bk = allocate(GRP_GET_GROUP_BBM(fs, gd, &bi), 0,
					      &fs->blk_alloc_hint[grp], group_block_count(fs, grp));
				GRP_PUT_GROUP_BBM(bi);
			}
			put_gd(gi);
		}
		grp--;
	}
	if (!bk)
		error_msg_and_die("couldn't allocate a block (no free space)");
	gd = get_gd(fs, grp, &gi);
	if(!(gd->bg_free_blocks_count--))
		error_msg_and_die("group descr %d. free blocks count == 0 (corrupted fs?)",grp);
	put_gd(gi);
	if(!(fs->sb->s_free_blocks_count--))
		error_msg_and_die("superblock free blocks count == 0 (corrupted fs?)");
	bk = fs->sb->s_first_data_block + fs->sb->s_blocks_per_group*grp + (bk-1);
	/* A block reused from a starting image can still hold old data.
	 * Indirect blocks are only partially initialised by the block walker,
	 * so clear every freshly allocated block to avoid following stale
	 * pointers (data blocks are fully overwritten by extend_inode_blk). */
	{
		blk_info *bi;
		uint8 *block = get_blk(fs, bk, &bi);
		memset(block, 0, BLOCKSIZE);
		put_blk(bi);
	}
	return bk;
}

// free a block
static void
free_blk(filesystem *fs, uint32 bk)
{
	uint32 grp;
	block bitmap;
	blk_info *bi;
	gd_info *gi;
	groupdescriptor *gd;

	if (!bk)
		return; // holes have no block to free
	if (bk < fs->sb->s_first_data_block || bk >= fs->sb->s_blocks_count)
		error_msg_and_die("Internal error, block out of range");
	bk -= fs->sb->s_first_data_block;
	grp = bk / fs->sb->s_blocks_per_group;
	bk %= fs->sb->s_blocks_per_group;
	gd = get_gd(fs, grp, &gi);
	bitmap = GRP_GET_GROUP_BBM(fs, gd, &bi);
	if(!allocated(bitmap, bk + 1))
		error_msg_and_die("attempt to free an unallocated block in group %u", grp);
	deallocate(bitmap, bk + 1);
	if(fs->blk_alloc_hint[grp] > bk / 8)
		fs->blk_alloc_hint[grp] = bk / 8;
	GRP_PUT_GROUP_BBM(bi);
	gd->bg_free_blocks_count++;
	put_gd(gi);
	fs->sb->s_free_blocks_count++;
}

// allocate an inode
static uint32
alloc_nod(filesystem *fs)
{
	uint32 nod,best_group=0;
	uint32 grp,nbgroups,avefreei;
	blk_info *bi;
	gd_info *gi, *bestgi;
	groupdescriptor *gd, *bestgd;

	nbgroups = GRP_NBGROUPS(fs);

	/* Distribute inodes amongst all the blocks                           */
	/* For every block group with more than average number of free inodes */
	/* find the one with the most free blocks and allocate node there     */
	/* Idea from find_group_dir in fs/ext2/ialloc.c in 2.4.19 kernel      */
	/* We do it for all inodes.                                           */
	avefreei  =  fs->sb->s_free_inodes_count / nbgroups;
	bestgd = get_gd(fs, best_group, &bestgi);
	for(grp=0; grp<nbgroups; grp++) {
		gd = get_gd(fs, grp, &gi);
		if (gd->bg_free_inodes_count < avefreei ||
		    gd->bg_free_inodes_count == 0) {
			put_gd(gi);
			continue;
		}
		if (!best_group || gd->bg_free_blocks_count > bestgd->bg_free_blocks_count) {
			put_gd(bestgi);
			best_group = grp;
			bestgd = gd;
			bestgi = gi;
		} else
			put_gd(gi);
	}
	nod = allocate(GRP_GET_GROUP_IBM(fs, bestgd, &bi), 0,
		       &fs->ino_alloc_hint[best_group], group_inode_count(fs, best_group));
	GRP_PUT_GROUP_IBM(bi);
	if(!nod)
		error_msg_and_die("couldn't allocate an inode (no free inode)");
	if(!(bestgd->bg_free_inodes_count--))
		error_msg_and_die("group descr. free blocks count == 0 (corrupted fs?)");
	put_gd(bestgi);
	if(!(fs->sb->s_free_inodes_count--))
		error_msg_and_die("superblock free blocks count == 0 (corrupted fs?)");
	return fs->sb->s_inodes_per_group*best_group+nod;
}

// print a bitmap allocation
static void
print_bm(block b, uint32 max)
{
	uint32 i;
	printf("----+----1----+----2----+----3----+----4----+----5----+----6----+----7----+----8----+----9----+----0\n");
	for(i=1; i <= max; i++)
	{
		putchar(allocated(b, i) ? '*' : '.');
		if(!(i % 100))
			printf("\n");
	}
	if((i-1) % 100)
		printf("\n");
}

/* Extent headers, leaves and indices are all 12 bytes. Keep their mixed-width
 * payload raw little-endian, both in i_block and in the ordinary block cache.
 * No blkmap cache view may be taken of an external extent node. */
static uint16
ext_get16(const uint8 *p)
{
	return (uint16)p[0] | (uint16)p[1] << 8;
}

static uint32
ext_get32(const uint8 *p)
{
	return (uint32)ext_get16(p) | (uint32)ext_get16(p + 2) << 16;
}

static void
ext_put16(uint8 *p, uint16 value)
{
	p[0] = value;
	p[1] = value >> 8;
}

static void
ext_put32(uint8 *p, uint32 value)
{
	ext_put16(p, value);
	ext_put16(p + 2, value >> 16);
}

/* Reflected Castagnoli CRC, ext4's running-state convention: no final xor.
 * A small portable table avoids CPU-specific instructions and dependencies. */
static uint32
crc32c(uint32 crc, const uint8 *bytes, size_t length)
{
	static uint32 table[256];
	static int initialized;
	if(!initialized) {
		unsigned i, bit;
		for(i = 0; i < 256; i++) {
			uint32 value = i;
			for(bit = 0; bit < 8; bit++)
				value = (value >> 1) ^ (value & 1 ? 0x82f63b78U : 0);
			table[i] = value;
		}
		initialized = 1;
	}
	while(length--) crc = table[(crc ^ *bytes++) & 255] ^ (crc >> 8);
	return crc;
}

static uint32
crc32c_le32(uint32 crc, uint32 value)
{
	uint8 bytes[4];
	ext_put32(bytes, value);
	return crc32c(crc, bytes, sizeof(bytes));
}

static void
ext_header(uint8 *p, unsigned capacity, unsigned depth)
{
	memset(p, 0, 12);
	ext_put16(p, EXT4_EXT_MAGIC);
	ext_put16(p + 4, capacity);
	ext_put16(p + 6, depth);
}

static void
ext_init_inode(inode *node)
{
	node->i_flags |= EXT4_EXTENTS_FL;
	memset(node->i_block, 0, sizeof(node->i_block));
	ext_header((uint8 *)node->i_block, 4, 0);
}

static void
init_inode_record(filesystem *fs, inode *node)
{
	memset(node, 0, inode_record_size(fs));
	if(inode_record_size(fs) >= sizeof(inode) + sizeof(inode_extra))
		ext_put16((uint8 *)node + EXTRA_OFFSET(i_extra_isize), sizeof(inode_extra));
}

static void
check_inode_seconds(long long seconds)
{
	if(seconds < EXT4_TIME_MIN || seconds > EXT4_TIME_MAX)
		error_msg_and_die("inode timestamp %lld outside ext4 range %lld..%lld",
				  seconds, EXT4_TIME_MIN, EXT4_TIME_MAX);
}

/* Match population's effective times during seekable-input pre-counting.
 * Normalization replaces source values, so rejected source dates must not
 * prevent a valid -t import. No output has been opened in this pass. */
static void
check_source_times(long long ctime, long long mtime, long ctime_nsec, long mtime_nsec)
{
	if(!ext4_profile || normalize_time) return;
	check_inode_seconds(ctime);
	check_inode_seconds(mtime);
	if(ctime_nsec < 0 || ctime_nsec > 999999999 || mtime_nsec < 0 || mtime_nsec > 999999999)
		error_msg_and_die("invalid source timestamp nanoseconds");
}

/* Decode the low word as signed seconds before deriving the two epoch bits.
 * Avoid relying on implementation-defined unsigned-to-signed conversions. */
static uint32
inode_time(filesystem *fs, inode *node, long long seconds, long nanoseconds,
	   unsigned extra_offset)
{
	uint32 low = (uint32)seconds;
	if(inode_record_size(fs) > sizeof(inode)) {
		long long base = low >= 0x80000000U ? (long long)low - 0x100000000LL : low;
		uint32 epoch;
		check_inode_seconds(seconds);
		if(nanoseconds < 0 || nanoseconds > 999999999)
			error_msg_and_die("invalid inode timestamp nanoseconds %ld", nanoseconds);
		epoch = (seconds - base) / 0x100000000LL;
		ext_put32((uint8 *)node + extra_offset, (uint32)nanoseconds << 2 | epoch);
	}
	return low;
}

static void
set_inode_times(filesystem *fs, inode *node, long long ctime, long long mtime)
{
	if(normalize_time) ctime = mtime = normalized_time;
	node->i_atime = inode_time(fs, node, mtime, 0, EXTRA_OFFSET(i_atime_extra));
	node->i_ctime = inode_time(fs, node, ctime, 0, EXTRA_OFFSET(i_ctime_extra));
	node->i_mtime = inode_time(fs, node, mtime, 0, EXTRA_OFFSET(i_mtime_extra));
	if(inode_record_size(fs) > sizeof(inode)) {
		uint32 birth = inode_time(fs, node, fs->timestamp, 0, EXTRA_OFFSET(i_crtime_extra));
		ext_put32((uint8 *)node + EXTRA_OFFSET(i_crtime), birth);
	}
}

/* Seconds have already been encoded by mknod_fs. Preserve their epoch bits;
 * atime continues to mirror mtime rather than importing a new atime policy. */
static void
set_inode_nanos(filesystem *fs, uint32 nod, long ctime_nsec, long mtime_nsec)
{
	nod_info *ni;
	inode *node;
	unsigned offsets[] = {EXTRA_OFFSET(i_atime_extra), EXTRA_OFFSET(i_ctime_extra), EXTRA_OFFSET(i_mtime_extra)};
	long nanos[] = {mtime_nsec, ctime_nsec, mtime_nsec};
	unsigned i;
	if(normalize_time || inode_record_size(fs) == sizeof(inode)) return;
	node = get_nod(fs, nod, &ni);
	for(i = 0; i < 3; i++) {
		uint8 *p = (uint8 *)node + offsets[i];
		if(nanos[i] < 0 || nanos[i] > 999999999)
			error_msg_and_die("invalid inode timestamp nanoseconds %ld", nanos[i]);
		ext_put32(p, (uint32)nanos[i] << 2 | (ext_get32(p) & 3));
	}
	put_nod(ni);
}

static long
stat_mtime_nsec(const struct stat *st)
{
#if HAVE_STRUCT_STAT_ST_MTIM_TV_NSEC
	return st->st_mtim.tv_nsec;
#elif HAVE_STRUCT_STAT_ST_MTIMESPEC_TV_NSEC
	return st->st_mtimespec.tv_nsec;
#else
	return 0;
#endif
}

static void
ext_check(const uint8 *p)
{
	if(ext_get16(p) != EXT4_EXT_MAGIC ||
	   ext_get16(p + 2) > ext_get16(p + 4) ||
	   ext_get16(p + 6) > EXT4_EXT_MAX_DEPTH)
		error_msg_and_die("invalid internal extent tree");
}

static void
ext_index(uint8 *entry, uint32 logical, uint32 physical)
{
	memset(entry, 0, 12);
	ext_put32(entry, logical);
	ext_put32(entry + 4, physical);
}

static uint32
ext_alloc_node(filesystem *fs, uint32 nod, inode *node, unsigned depth)
{
	blk_info *bi;
	uint32 physical = alloc_blk(fs, nod);
	uint8 *p = get_blk(fs, physical, &bi);
	ext_header(p, (BLOCKSIZE - 12) / 12, depth);
	node->i_blocks += INOBLK;
	put_blk(bi);
	return physical;
}

/* Append a mapping on the right edge. A full node stays intact and returns a
 * new sibling with one entry; its caller adds the index or propagates a split.
 * This costs O(depth) cached block accesses, not a rebuild of existing runs. */
static uint32
ext_append(filesystem *fs, uint32 nod, inode *node, uint8 *p,
	   uint32 logical, uint32 physical, uint32 *split_key)
{
	unsigned entries, depth;
	uint32 sibling = 0, key = logical;
	uint8 entry[12] = {0};
	blk_info *bi;
	uint8 *child;
	ext_check(p);
	entries = ext_get16(p + 2);
	depth = ext_get16(p + 6);
	if(depth) {
		uint8 *last = p + 12 * entries;
		if(!entries) error_msg_and_die("empty internal extent index");
		child = get_blk(fs, ext_get32(last + 4), &bi);
		sibling = ext_append(fs, nod, node, child, logical, physical, &key);
		put_blk(bi);
		if(!sibling) return 0;
		ext_index(entry, key, sibling);
	} else {
		if(entries) {
			uint8 *last = p + 12 * entries;
			unsigned length = ext_get16(last + 4);
			if(logical < (unsigned long long)ext_get32(last) + length)
				error_msg_and_die("attempt to overwrite extent in inode %u", nod);
			/* 0x8000 is initialized length 32768, not unwritten. */
			if(length < 32768 && logical == ext_get32(last) + length &&
			   physical == ext_get32(last + 8) + length) {
				ext_put16(last + 4, length + 1);
				return 0;
			}
		}
		ext_put32(entry, logical);
		ext_put16(entry + 4, 1);
		ext_put32(entry + 8, physical);
	}
	if(entries < ext_get16(p + 4)) {
		memcpy(p + 12 * (entries + 1), entry, 12);
		ext_put16(p + 2, entries + 1);
		return 0;
	}
	sibling = ext_alloc_node(fs, nod, node, depth);
	child = get_blk(fs, sibling, &bi);
	memcpy(child + 12, entry, 12);
	ext_put16(child + 2, 1);
	put_blk(bi);
	*split_key = key;
	return sibling;
}

static uint32
ext_lookup(filesystem *fs, const uint8 *p, uint32 logical, uint32 *metadata)
{
	unsigned lo = 0, hi;
	const uint8 *entry;
	uint32 physical;
	blk_info *bi;
	ext_check(p);
	hi = ext_get16(p + 2);
	/* Upper bound finds the preceding run/index, including holes. */
	while(lo < hi) {
		unsigned mid = lo + (hi - lo) / 2;
		if(ext_get32(p + 12 * (mid + 1)) <= logical) lo = mid + 1;
		else hi = mid;
	}
	if(!lo) return 0;
	entry = p + 12 * lo;
	if(!ext_get16(p + 6)) {
		uint32 offset = logical - ext_get32(entry);
		return offset < ext_get16(entry + 4) ? ext_get32(entry + 8) + offset : 0;
	}
	if(logical == ext_get32(entry)) (*metadata)++;
	p = get_blk(fs, ext_get32(entry + 4), &bi);
	physical = ext_lookup(fs, p, logical, metadata);
	put_blk(bi);
	return physical;
}

/* Data are freed by the logical walker; release tree metadata afterwards so
 * no subsequent lookup can observe a freed/reallocated node. */
static void
ext_free_metadata(filesystem *fs, const uint8 *p)
{
	unsigned i;
	if(!ext_get16(p + 6)) return;
	for(i = 0; i < ext_get16(p + 2); i++) {
		uint32 physical = ext_get32(p + 12 * (i + 1) + 4);
		blk_info *bi;
		const uint8 *child = get_blk(fs, physical, &bi);
		ext_free_metadata(fs, child);
		put_blk(bi);
		free_blk(fs, physical);
	}
}

static uint32
walk_extents(filesystem *fs, uint32 nod, inode *node, blockwalker *bw,
	     int32 *create, uint32 hole)
{
	uint8 *root = (uint8 *)node->i_block;
	unsigned long long size = node->i_size;
	uint32 physical = 0;
	uint32 before = node->i_blocks, acl_blocks = node->i_file_acl ? INOBLK : 0;
	int extend = create && *create > 0;
	int reduce = create && *create < 0;
	if((node->i_mode & FM_IFMT) == FM_IFREG)
		size |= (unsigned long long)node->i_dir_acl << 32;
	if(before < acl_blocks || (before - acl_blocks) % INOBLK)
		error_msg_and_die("invalid block count in inode %u", nod);
	if(!extend && bw->logical >= size / BLOCKSIZE + (size % BLOCKSIZE != 0)) {
		if(bw->bnum != (before - acl_blocks) / INOBLK)
			error_msg_and_die("extent block count does not match size in inode %u", nod);
		if(reduce) ext_free_metadata(fs, root);
		return WALK_END;
	}
	if(bw->logical > UINT32_MAX)
		error_msg_and_die("extent logical block exceeds 32-bit limit in inode %u", nod);
	if(extend && !hole) {
		uint32 sibling, key;
		unsigned depth = ext_get16(root + 6);
		/* One data block, up to six split siblings and a copied root. */
		if(node->i_blocks > UINT32_MAX - 8 * INOBLK)
			error_msg_and_die("too many blocks in inode %u", nod);
		physical = alloc_blk(fs, nod);
		node->i_blocks += INOBLK;
		sibling = ext_append(fs, nod, node, root, bw->logical, physical, &key);
		if(sibling) {
			uint32 left;
			uint8 *p;
			blk_info *bi;
			if(depth == EXT4_EXT_MAX_DEPTH)
				error_msg_and_die("extent tree exceeds maximum depth 5 in inode %u", nod);
			left = ext_alloc_node(fs, nod, node, depth);
			p = get_blk(fs, left, &bi);
			memcpy(p, root, sizeof(node->i_block));
			ext_put16(p + 4, (BLOCKSIZE - 12) / 12);
			put_blk(bi);
			key = ext_get32(root + 12);
			memset(root, 0, sizeof(node->i_block));
			ext_header(root, 4, depth + 1);
			ext_put16(root + 2, 2);
			ext_index(root + 12, key, left);
			p = get_blk(fs, sibling, &bi);
			ext_index(root + 24, ext_get32(p + 12), sibling);
			put_blk(bi);
		}
	} else if(!extend) {
		physical = ext_lookup(fs, root, bw->logical, &bw->bnum);
		if(reduce) free_blk(fs, physical);
	}
	if(extend) bw->bnum += (node->i_blocks - before) / INOBLK;
	else if(physical) bw->bnum++;
	bw->logical++;
	if(extend) (*create)--;
	return physical;
}

// initalize a blockwalker (iterator for blocks list)
static inline void
init_bw(blockwalker *bw)
{
	bw->bnum = 0;
	bw->logical = 0;
}

/* Return one logical data block, including zero for a hole. Appends use the
 * caller's position; reads and truncation stop at the inode's logical size.
 * During truncation, freed metadata remains readable until the walk ends. */
static uint32
walk_bw(filesystem *fs, uint32 nod, blockwalker *bw, int32 *create, uint32 hole)
{
	unsigned long long size, offset = bw->logical, span = 1;
	uint32 acl_blocks, data_blocks, *bkref;
	uint32 bk = 0;
	blkmap_info *maps[3];
	unsigned int depth, level, nmaps = 0;
	int extend = create && *create > 0;
	int reduce = create && *create < 0;
	inode *inod;
	nod_info *ni;

	inod = get_nod(fs, nod, &ni);
	if(inod->i_flags & EXT4_EXTENTS_FL) {
		bk = walk_extents(fs, nod, inod, bw, create, hole);
		put_nod(ni);
		return bk;
	}
	acl_blocks = inod->i_file_acl ? INOBLK : 0;
	if(inod->i_blocks < acl_blocks || (inod->i_blocks - acl_blocks) % INOBLK)
		error_msg_and_die("invalid block count in inode %u", nod);
	data_blocks = (inod->i_blocks - acl_blocks) / INOBLK;
	size = inod->i_size;
	if((inod->i_mode & FM_IFMT) == FM_IFREG)
		size |= (unsigned long long)inod->i_dir_acl << 32;
	if((inod->i_mode & FM_IFMT) == FM_IFLNK && !data_blocks)
		size = 0; /* Inline symlink, including one with external attributes. */
	if(!extend && bw->logical >= size / BLOCKSIZE + (size % BLOCKSIZE != 0)) {
		if(bw->bnum != data_blocks)
			error_msg_and_die("block count does not match size in inode %u", nod);
		put_nod(ni);
		return WALK_END;
	}
	if(extend && inod->i_blocks > UINT32_MAX - 4 * INOBLK)
		error_msg_and_die("too many blocks in inode %u", nod);

	if(offset < EXT2_IND_BLOCK) {
		depth = 0;
		bkref = &inod->i_block[offset];
	} else {
		offset -= EXT2_IND_BLOCK;
		for(depth = 1; depth <= 3; depth++) {
			span *= ADDR_PER_BLOCK;
			if(offset < span) break;
			offset -= span;
		}
		if(depth > 3)
			error_msg_and_die("file too big");
		bkref = &inod->i_block[EXT2_IND_BLOCK + depth - 1];
	}
	for(level = depth; level; level--) {
		uint32 *map;
		if(!*bkref && extend) {
			*bkref = alloc_blk(fs, nod);
			inod->i_blocks += INOBLK;
			/* Appending within a previously absent sparse subtree. */
			if(offset != 0) bw->bnum++;
		}
		if(!*bkref) goto out; /* The remaining subtree consists of holes. */
		if(offset == 0) {
			bw->bnum++;
			if(reduce) free_blk(fs, *bkref);
		}
		map = get_blkmap(fs, *bkref, &maps[nmaps++]);
		span /= ADDR_PER_BLOCK;
		bkref = &map[offset / span];
		offset %= span;
	}
	if(extend) {
		if(*bkref)
			error_msg_and_die("attempt to overwrite block in inode %u", nod);
		*bkref = hole ? 0 : alloc_blk(fs, nod);
		if(*bkref) inod->i_blocks += INOBLK;
	}
	bk = *bkref;
	if(bk) {
		blk_info *bi;
		gd_info *gi;
		uint8 *bitmap;
		bw->bnum++;
		if(reduce) free_blk(fs, bk);
		bitmap = GRP_GET_BLOCK_BITMAP(fs, bk, &bi, &gi);
		if(!reduce && !allocated(bitmap, GRP_BBM_OFFSET(fs, bk)))
			error_msg_and_die("block %u of inode %u is unallocated", bk, nod);
		GRP_PUT_BLOCK_BITMAP(bi, gi);
	}
out:
	while(nmaps) put_blkmap(maps[--nmaps]);
	bw->logical++;
	if(extend) (*create)--;
	put_nod(ni);
	return bk;
}

typedef struct
{
	blockwalker bw;
	uint32 nod;
	nod_info *ni;
	inode *inod;
} inode_pos;
#define INODE_POS_TRUNCATE 0
#define INODE_POS_EXTEND 1

// Call this to set up an ipos structure for future use with
// extend_inode_blk to append blocks to the given inode.  If
// op is INODE_POS_TRUNCATE, the inode is truncated to zero size.
// If op is INODE_POS_EXTEND, the position is moved to the end
// of the inode's data blocks.
// Call inode_pos_finish when done with the inode_pos structure.
static void
inode_pos_init(filesystem *fs, inode_pos *ipos, uint32 nod, int op,
	       blockwalker *endbw)
{
	blockwalker lbw;

	init_bw(&ipos->bw);
	ipos->nod = nod;
	ipos->inod = get_nod(fs, nod, &ipos->ni);
	if (op == INODE_POS_TRUNCATE) {
		int32 create = -1;
		while(walk_bw(fs, nod, &ipos->bw, &create, 0) != WALK_END)
			/*nop*/;
		ipos->inod->i_blocks = ipos->inod->i_file_acl ? INOBLK : 0;
		ipos->inod->i_size = 0;
		ipos->inod->i_dir_acl = 0;
		memset(ipos->inod->i_block, 0, sizeof(ipos->inod->i_block));
		if(ipos->inod->i_flags & EXT4_EXTENTS_FL)
			ext_init_inode(ipos->inod);
	}

	if (endbw)
		ipos->bw = *endbw;
	else {
		/* Seek to the end */
		init_bw(&ipos->bw);
		lbw = ipos->bw;
		while(walk_bw(fs, nod, &ipos->bw, 0, 0) != WALK_END)
			lbw = ipos->bw;
		ipos->bw = lbw;
	}
}

// Clean up the inode_pos structure.
static void
inode_pos_finish(filesystem *fs, inode_pos *ipos)
{
	fs = fs; // unused
	put_nod(ipos->ni);
}

// add blocks to an inode (file/dir/etc...) at the given position.
// This will only work when appending to the end of an inode.
static void
extend_inode_blk(filesystem *fs, inode_pos *ipos, block b, int amount)
{
	uint32 bk;
	uint32 pos;

	if (amount < 0)
		error_msg_and_die("extend_inode_blk: Got negative amount");

	for (pos = 0; amount; pos += BLOCKSIZE)
	{
		int hole = (fs->holes && is_blk_empty(b + pos));

		bk = walk_bw(fs, ipos->nod, &ipos->bw, &amount, hole);
		if (bk == WALK_END)
			error_msg_and_die("extend_inode_blk: extend failed");
		if (!hole) {
			blk_info *bi;
			uint8 *block = get_blk(fs, bk, &bi);
			memcpy(block, b + pos, BLOCKSIZE);
			put_blk(bi);
		}
	}
}

// link an entry (inode #) to a directory
static uint32
next_directory_size(uint32 size)
{
	if(size > UINT32_MAX - BLOCKSIZE)
		error_msg_and_die("directory size exceeds ext2 limit");
	return size + BLOCKSIZE;
}

static void
add2dir(filesystem *fs, uint32 dnod, uint32 nod, const char* name)
{
	blockwalker bw, lbw;
	uint32 bk;
	directory *d;
	dirwalker dw;
	uint32 reclen, nlen, new_size;
	inode *node;
	inode *pnode;
	nod_info *dni, *ni;
	inode_pos ipos;

	pnode = get_nod(fs, dnod, &dni);
	if((pnode->i_mode & FM_IFMT) != FM_IFDIR)
		error_msg_and_die("can't add '%s' to a non-directory", name);
	if(!*name)
		error_msg_and_die("can't create an inode with an empty name");
	if(strchr(name, '/'))
		error_msg_and_die("bad name '%s' (contains a slash)", name);
	nlen = strlen(name);
	reclen = sizeof(directory) + rndup(nlen, 4);
	if(nlen > 255 || reclen > directory_data_size(fs))
		error_msg_and_die("bad name '%s' (too long)", name);
	node = get_nod(fs, nod, &ni);
	if(node->i_links_count >= EXT2_LINK_MAX)
		error_msg_and_die("too many links to inode %u", nod);
	put_nod(ni);
	init_bw(&bw);
	lbw = bw;
	while((bk = walk_bw(fs, dnod, &bw, 0, 0)) != WALK_END) // for all blocks in dir
	{
		// for all dir entries in block
		for(d = get_dir(fs, bk, &dw); d; d = next_dir(&dw))
		{
			// if empty dir entry, large enough, use it
			if((!d->d_inode) && (d->d_rec_len >= reclen))
			{
				d->d_inode = nod;
				d->d_file_type = inode_file_type(fs, nod);
				node = get_nod(fs, nod, &ni);
				dir_set_name(&dw, name, nlen);
				put_dir(&dw);
				node->i_links_count++;
				put_nod(ni);
				goto out;
			}
			// if entry with enough room (last one?), shrink it & use it
			if(d->d_rec_len >= (sizeof(directory) + rndup(d->d_name_len, 4) + reclen))
			{
				d = shrink_dir(&dw, nod, name, nlen);
				put_dir(&dw);
				node = get_nod(fs, nod, &ni);
				node->i_links_count++;
				put_nod(ni);
				goto out;
			}
		}
		put_dir(&dw);
		lbw = bw;
	}
	// we found no free entry in the directory, so we add a block
	new_size = next_directory_size(pnode->i_size);
	node = get_nod(fs, nod, &ni);
	d = new_dir(fs, nod, name, nlen, &dw);
	node->i_links_count++;
	put_nod(ni);
	next_dir(&dw); // Force the data into the buffer

	inode_pos_init(fs, &ipos, dnod, INODE_POS_EXTEND, &lbw);
	extend_inode_blk(fs, &ipos, dir_data(&dw), 1);
	inode_pos_finish(fs, &ipos);

	put_dir(&dw);
	pnode->i_size = new_size;
out:
	put_nod(dni);
}

/* Convert existing entries as well as enabling typed entries for new files. */
static void
enable_filetype(filesystem *fs)
{
	uint32 nod;
	if(fs->sb->s_feature_incompat & EXT2_FEATURE_INCOMPAT_FILETYPE) return;
	fs->sb->s_feature_incompat |= EXT2_FEATURE_INCOMPAT_FILETYPE;
	for(nod = EXT2_ROOT_INO; nod <= fs->sb->s_inodes_count; nod++) {
		blk_info *bi;
		gd_info *gi;
		nod_info *ni;
		inode *node;
		uint32 blocks;
		blockwalker bw;
		int in_use = allocated(GRP_GET_INODE_BITMAP(fs, nod, &bi, &gi), GRP_IBM_OFFSET(fs, nod));
		GRP_PUT_INODE_BITMAP(bi, gi);
		if(!in_use) continue;
		node = get_nod(fs, nod, &ni);
		blocks = (node->i_mode & FM_IFMT) == FM_IFDIR ? node->i_size / BLOCKSIZE : 0;
		put_nod(ni);
		init_bw(&bw);
		while(blocks--) {
			uint32 bk = walk_bw(fs, nod, &bw, NULL, 0);
			dirwalker dw;
			directory *entry;
			if(!bk || bk == WALK_END) error_msg_and_die("invalid directory inode %u", nod);
			for(entry = get_dir(fs, bk, &dw); entry; entry = next_dir(&dw))
				entry->d_file_type = inode_file_type(fs, entry->d_inode);
			put_dir(&dw);
		}
	}
}

// find an entry in a directory
static uint32
find_dir(filesystem *fs, uint32 nod, const char * name)
{
	blockwalker bw;
	uint32 bk;
	int nlen = strlen(name);
	init_bw(&bw);
	while((bk = walk_bw(fs, nod, &bw, 0, 0)) != WALK_END)
	{
		directory *d;
		dirwalker dw;
		for (d = get_dir(fs, bk, &dw); d; d=next_dir(&dw))
			if(d->d_inode && (nlen == d->d_name_len) && !strncmp(dir_name(&dw), name, nlen)) {
				uint32 result = d->d_inode;
				put_dir(&dw);
				return result;
			}
		put_dir(&dw);
	}
	return 0;
}

// find the inode of a full path
static uint32
find_path(filesystem *fs, uint32 nod, const char * name)
{
	char *p, *n, *n2 = xstrdup(name);
	n = n2;
	while(*n == '/')
	{
		nod = EXT2_ROOT_INO;
		n++;
	}
	while(*n)
	{
		if((p = strchr(n, '/')))
			(*p) = 0;
		if(!(nod = find_dir(fs, nod, n)))
			break;
		if(p)
		{
			n = p + 1;
			while(*n == '/') n++;	/* collapse repeated slashes */
		}
		else
			break;
	}
	free(n2);
	return nod;
}

static void
set_inode_owner(inode *node, uint32 uid, uint32 gid)
{
	if(force_uid) uid = fixed_uid;
	if(force_gid) gid = fixed_gid;
	node->i_uid = uid;
	node->i_uid_high = uid >> 16;
	node->i_gid = gid;
	node->i_gid_high = gid >> 16;
}

// chmod an inode
void
chmod_fs(filesystem *fs, uint32 nod, uint16 mode, uint32 uid, uint32 gid)
{
	inode *node;
	nod_info *ni;
	node = get_nod(fs, nod, &ni);
	node->i_mode = (node->i_mode & ~FM_IMASK) | (mode & FM_IMASK);
	set_inode_owner(node, uid, gid);
	if(normalize_time)
		set_inode_times(fs, node, normalized_time, normalized_time);
	put_nod(ni);
}

// create a simple inode
static uint32
mknod_fs(filesystem *fs, uint32 parent_nod, const char *name, uint16 mode, uint32 uid, uint32 gid, uint32 major, uint32 minor, long long ctime, long long mtime)
{
	uint32 nod;
	inode *node;
	nod_info *ni;
	gd_info *gi;

	nod = alloc_nod(fs);
	node = get_nod(fs, nod, &ni);
	/* alloc_nod() can hand out an inode that was used in a starting
	 * image; clear it so stale i_links_count/i_size/i_block[]/i_blocks/
	 * i_dtime/i_flags/i_file_acl are not inherited. */
	init_inode_record(fs, node);
	node->i_mode = mode;
	if((fs->sb->s_feature_incompat & EXT4_FEATURE_INCOMPAT_EXTENTS) &&
	   ((mode & FM_IFMT) == FM_IFREG || (mode & FM_IFMT) == FM_IFDIR))
		ext_init_inode(node);
	add2dir(fs, parent_nod, nod, name);
	switch(mode & FM_IFMT)
	{
	case FM_IFLNK:
		mode = FM_IFLNK | FM_IRWXU | FM_IRWXG | FM_IRWXO;
		break;
	case FM_IFBLK:
	case FM_IFCHR:
		/* i_block[0] uses the old 8-bit major/minor encoding; reject
		 * larger values instead of silently truncating them. */
		if (major > 255 || minor > 255)
			error_msg_and_die("device %s has major/minor %u:%u, maximum is 255:255",
					  name, major, minor);
		if (fs->swapit) {
			((uint8*)node->i_block)[3] = minor;
			((uint8*)node->i_block)[2] = major;
		} else {
			((uint8*)node->i_block)[0] = minor;
			((uint8*)node->i_block)[1] = major;
		}
		break;
	case FM_IFDIR:
		add2dir(fs, nod, nod, ".");
		add2dir(fs, nod, parent_nod, "..");
		get_gd(fs,GRP_GROUP_OF_INODE(fs,nod),&gi)->bg_used_dirs_count++;
		put_gd(gi);
		break;
	}
	set_inode_owner(node, uid, gid);
	set_inode_times(fs, node, ctime, mtime);
	put_nod(ni);
	return nod;
}

// make a full-fledged directory (i.e. with "." & "..")
static inline uint32
mkdir_fs(filesystem *fs, uint32 parent_nod, const char *name, uint32 mode,
	uid_t uid, gid_t gid, long long ctime, long long mtime)
{
	return mknod_fs(fs, parent_nod, name, mode|FM_IFDIR, uid, gid, 0, 0, ctime, mtime);
}

// mkdir -p: create all intermediate directories along a path
static uint32
mkdirp_fs(filesystem *fs, uint32 root_nod, const char *path, long long fs_timestamp)
{
	char *p, *n, *n2 = xstrdup(path);
	uint32 nod = root_nod;
	n = n2;
	while(*n == '/')
	{
		nod = EXT2_ROOT_INO;
		n++;
	}
	while(*n)
	{
		if((p = strchr(n, '/')))
			(*p) = 0;
		uint32 child = find_dir(fs, nod, n);
		if(!child)
			child = mkdir_fs(fs, nod, n, FM_IRWXU | FM_IRGRP | FM_IXGRP | FM_IROTH | FM_IXOTH,
					 0, 0, fs_timestamp, fs_timestamp);
		nod = child;
		if(p)
		{
			n = p + 1;
			while(*n == '/') n++;	/* collapse repeated slashes */
		}
		else
			break;
	}
	free(n2);
	return nod;
}

// byte swapping for symlinks
static inline void
swab32_into(uint32 *dst, uint8 *src, size_t n)
{
	size_t i;
	for(i = 0; i < n; i++) {
		uint32 tmp_buf;
		memcpy(&tmp_buf, src + i * sizeof(uint32) / sizeof(uint8), sizeof(uint32) / sizeof(uint8));
		dst[i] = swab32(tmp_buf);
	}
}

// make a symlink
static uint32
mklink_fs(filesystem *fs, uint32 parent_nod, const char *name, size_t size, const uint8 *b, uid_t uid, gid_t gid, long long ctime, long long mtime)
{
	uint32 nod = mknod_fs(fs, parent_nod, name, FM_IFLNK | FM_IRWXU | FM_IRWXG | FM_IRWXO, uid, gid, 0, 0, ctime, mtime);
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);
	inode_pos ipos;

	/* A slow symlink target and its terminator must fit in one block,
	 * so the target length is limited to BLOCKSIZE - 1. */
	if(size >= BLOCKSIZE)
		error_msg_and_die("symlink target '%s' too long (%zu bytes, maximum %d)", name, size, BLOCKSIZE - 1);

	inode_pos_init(fs, &ipos, nod, INODE_POS_TRUNCATE, NULL);
	node->i_size = size;

	if (size < sizeof(node->i_block)) {
		uint8 target[sizeof(node->i_block)] = {0};
		memcpy(target, b, size);
		if (fs->swapit)
			swab32_into(node->i_block, target, EXT2_TIND_BLOCK + 1);
		else
			memcpy(node->i_block, target, sizeof(target));
	} else {
		uint8 *buffer = get_workblk();
		size_t offset = 0;
		/* Callers provide only size bytes, not a block-padded buffer. */
		while(offset < size) {
			size_t bytes = MIN(size - offset, BLOCKSIZE);
			memset(buffer, 0, BLOCKSIZE);
			memcpy(buffer, b + offset, bytes);
			extend_inode_blk(fs, &ipos, buffer, 1);
			offset += bytes;
		}
		free_workblk(buffer);
	}

	inode_pos_finish(fs, &ipos);
	put_nod(ni);
	return nod;
}

static void
fs_upgrade_rev1(filesystem *fs)
{
	if(fs->sb->s_rev_level) return;
	fs->sb->s_rev_level = 1;
	fs->sb->s_first_ino = EXT2_GOOD_OLD_FIRST_INO;
	fs->sb->s_inode_size = EXT2_GOOD_OLD_INODE_SIZE;
}

// extended attribute support

struct xattr_item {
	const char *name;
	const void *value;
	uint32 value_len;
};

// Compare xattr items for sorting: by (name_index, name_len, name)
static int
xattr_item_cmp(const void *a, const void *b)
{
	const struct xattr_item *ia = a;
	const struct xattr_item *ib = b;
	uint8 idx_a, idx_b;
	const char *suffix_a, *suffix_b;
	uint8 len_a, len_b;
	int r;

	// Parse name index for a
	if (strncmp(ia->name, "user.", 5) == 0)
		{ idx_a = EXT2_XATTR_INDEX_USER; suffix_a = ia->name + 5; }
	else if (strcmp(ia->name, "system.posix_acl_access") == 0)
		{ idx_a = EXT2_XATTR_INDEX_POSIX_ACL_ACCESS; suffix_a = ""; }
	else if (strcmp(ia->name, "system.posix_acl_default") == 0)
		{ idx_a = EXT2_XATTR_INDEX_POSIX_ACL_DEFAULT; suffix_a = ""; }
	else if (strncmp(ia->name, "trusted.", 8) == 0)
		{ idx_a = EXT2_XATTR_INDEX_TRUSTED; suffix_a = ia->name + 8; }
	else if (strncmp(ia->name, "security.", 9) == 0)
		{ idx_a = EXT2_XATTR_INDEX_SECURITY; suffix_a = ia->name + 9; }
	else
		{ idx_a = 0; suffix_a = ia->name; }

	// Parse name index for b
	if (strncmp(ib->name, "user.", 5) == 0)
		{ idx_b = EXT2_XATTR_INDEX_USER; suffix_b = ib->name + 5; }
	else if (strcmp(ib->name, "system.posix_acl_access") == 0)
		{ idx_b = EXT2_XATTR_INDEX_POSIX_ACL_ACCESS; suffix_b = ""; }
	else if (strcmp(ib->name, "system.posix_acl_default") == 0)
		{ idx_b = EXT2_XATTR_INDEX_POSIX_ACL_DEFAULT; suffix_b = ""; }
	else if (strncmp(ib->name, "trusted.", 8) == 0)
		{ idx_b = EXT2_XATTR_INDEX_TRUSTED; suffix_b = ib->name + 8; }
	else if (strncmp(ib->name, "security.", 9) == 0)
		{ idx_b = EXT2_XATTR_INDEX_SECURITY; suffix_b = ib->name + 9; }
	else
		{ idx_b = 0; suffix_b = ib->name; }

	if (idx_a != idx_b)
		return (int)idx_a - (int)idx_b;
	len_a = strlen(suffix_a);
	len_b = strlen(suffix_b);
	if (len_a != len_b)
		return (int)len_a - (int)len_b;
	r = memcmp(suffix_a, suffix_b, len_a);
	return r;
}

// Parse an xattr full name into name_index and suffix.
// Returns 0 on success, -1 if the prefix is not recognized.
static int
xattr_parse_name(const char *full_name, uint8 *name_index, const char **suffix)
{
	if (strncmp(full_name, "user.", 5) == 0)
		{ *name_index = EXT2_XATTR_INDEX_USER; *suffix = full_name + 5; }
	else if (strcmp(full_name, "system.posix_acl_access") == 0)
		{ *name_index = EXT2_XATTR_INDEX_POSIX_ACL_ACCESS; *suffix = ""; }
	else if (strcmp(full_name, "system.posix_acl_default") == 0)
		{ *name_index = EXT2_XATTR_INDEX_POSIX_ACL_DEFAULT; *suffix = ""; }
	else if (strncmp(full_name, "trusted.", 8) == 0)
		{ *name_index = EXT2_XATTR_INDEX_TRUSTED; *suffix = full_name + 8; }
	else if (strncmp(full_name, "security.", 9) == 0)
		{ *name_index = EXT2_XATTR_INDEX_SECURITY; *suffix = full_name + 9; }
	else
		return -1;
	return 0;
}

#define XATTR_NAME_HASH_SHIFT 5
#define XATTR_VALUE_HASH_SHIFT 16
#define XATTR_BLOCK_HASH_SHIFT 16

// Compute the hash of a single xattr entry (matching kernel algorithm).
// The block must be in host byte order, and values are raw bytes
// treated as little-endian uint32 words.
static uint32
xattr_entry_hash(struct ext2_xattr_header *hdr, struct ext2_xattr_entry *entry)
{
	uint32 hash = 0;
	char *name = entry->e_name;
	int n;

	for (n = 0; n < entry->e_name_len; n++) {
		hash = (hash << XATTR_NAME_HASH_SHIFT) ^
		       (hash >> (8*sizeof(hash) - XATTR_NAME_HASH_SHIFT)) ^
		       (uint8)*name++;
	}

	if (entry->e_value_block == 0 && entry->e_value_size != 0) {
		uint8 *value = (uint8 *)hdr + entry->e_value_offs;
		int val_words = (entry->e_value_size + EXT2_XATTR_ROUND)
				>> 2; // EXT2_XATTR_PAD_BITS = 2
		for (n = 0; n < val_words; n++) {
			// read as little-endian uint32 (matching kernel)
			uint32 w = (uint32)value[0]
				| ((uint32)value[1] << 8)
				| ((uint32)value[2] << 16)
				| ((uint32)value[3] << 24);
			hash = (hash << XATTR_VALUE_HASH_SHIFT) ^
			       (hash >> (8*sizeof(hash) - XATTR_VALUE_HASH_SHIFT)) ^
			       w;
			value += 4;
		}
	}
	return hash;
}

// Compute the block-level hash from all entry hashes.
static uint32
xattr_block_hash(struct ext2_xattr_header *hdr)
{
	struct ext2_xattr_entry *entry = (struct ext2_xattr_entry *)(hdr + 1);
	uint32 hash = 0;

	while (*(uint32 *)entry != 0) { // not IS_LAST_ENTRY sentinel
		if (entry->e_hash == 0) {
			hash = 0;
			break;
		}
		hash = (hash << XATTR_BLOCK_HASH_SHIFT) ^
		       (hash >> (8*sizeof(hash) - XATTR_BLOCK_HASH_SHIFT)) ^
		       entry->e_hash;
		entry = EXT2_XATTR_NEXT(entry);
	}
	return hash;
}

#undef XATTR_NAME_HASH_SHIFT
#undef XATTR_VALUE_HASH_SHIFT
#undef XATTR_BLOCK_HASH_SHIFT

// Set extended attributes on an inode.
// items: array of xattr name/value pairs, count: number of items.
// The inode must already exist. Allocates one block for the xattr data.
static void
set_xattrs(filesystem *fs, uint32 nod, struct xattr_item *items, int count)
{
	uint32 blk;
	uint8 *b;
	blk_info *bi;
	inode *node;
	nod_info *ni;
	struct ext2_xattr_header *hdr;
	struct ext2_xattr_entry *entry;
	uint32 value_offset; // offset from start of block, grows downward
	int i;

	if (count == 0)
		return;

	// Sort items by (name_index, name_len, name)
	qsort(items, count, sizeof(struct xattr_item), xattr_item_cmp);

	// Allocate a block for xattrs
	blk = alloc_blk(fs, nod);
	b = get_blk(fs, blk, &bi);
	memset(b, 0, BLOCKSIZE);

	// Fill header
	hdr = (struct ext2_xattr_header *)b;
	hdr->h_magic = EXT2_XATTR_MAGIC;
	hdr->h_refcount = 1;
	hdr->h_blocks = 1;
	hdr->h_hash = 0;

	// Entries grow forward from after header, values grow backward from end
	entry = (struct ext2_xattr_entry *)(hdr + 1);
	value_offset = BLOCKSIZE;

	for (i = 0; i < count; i++) {
		uint8 name_index;
		const char *suffix;
		uint8 name_len;
		uint32 val_size;

		if (xattr_parse_name(items[i].name, &name_index, &suffix) < 0) {
			error_msg("unsupported xattr prefix: %s (skipping)", items[i].name);
			continue;
		}
		val_size = items[i].value_len;

		/* e_name_len is a uint8; reject longer suffixes instead of
		 * silently truncating them modulo 256. */
		if (strlen(suffix) > 255) {
			error_msg("xattr name too long, skipping %s", items[i].name);
			continue;
		}
		name_len = strlen(suffix);
		/* A value must fit inside the xattr block. Rejecting oversized
		 * values also keeps the EXT2_XATTR_SIZE rounding from wrapping
		 * uint32 arithmetic and bypassing the bounds check below. */
		if (val_size > BLOCKSIZE) {
			error_msg("xattr value too large, skipping %s", items[i].name);
			continue;
		}

		// Values grow backward from the end of the block. A value larger
		// than the remaining space would wrap the unsigned value_offset
		// and copy out of bounds, so reject it before subtracting.
		if (EXT2_XATTR_SIZE(val_size) > value_offset) {
			error_msg("xattr block full, skipping %s", items[i].name);
			continue;
		}
		value_offset -= EXT2_XATTR_SIZE(val_size);
		if ((uint8 *)entry + EXT2_XATTR_LEN(name_len) + 4 > b + value_offset) {
			error_msg("xattr block full, skipping %s", items[i].name);
			value_offset += EXT2_XATTR_SIZE(val_size);
			continue;
		}

		entry->e_name_len = name_len;
		entry->e_name_index = name_index;
		entry->e_value_offs = value_offset;
		entry->e_value_block = 0;
		entry->e_value_size = val_size;
		entry->e_hash = 0;
		memcpy(entry->e_name, suffix, name_len);

		// Write value at the end of block
		memcpy(b + value_offset, items[i].value, val_size);

		// Compute per-entry hash
		entry->e_hash = xattr_entry_hash(hdr, entry);

		entry = EXT2_XATTR_NEXT(entry);
	}

	// Compute block hash from all entry hashes
	hdr->h_hash = xattr_block_hash(hdr);

	if (fs->swapit)
		swap_xattr(b);
	put_blk(bi);

	// Set i_file_acl on the inode
	node = get_nod(fs, nod, &ni);
	node->i_file_acl = blk;
	node->i_blocks += INOBLK;
	put_nod(ni);

	// Set the compat feature flag
	fs->sb->s_feature_compat |= EXT2_FEATURE_COMPAT_EXT_ATTR;
}

#define COPY_BLOCKS 16
#define CB_SIZE (COPY_BLOCKS * BLOCKSIZE)

typedef off_t (*file_read_cb)(filesystem *fs, inode_pos *ipos, off_t size, void *data);

off_t fh_read(filesystem *fs, inode_pos *ipos, off_t size, void *data)
{
	size_t readbytes;
	off_t remaining_size = size;
	int fullsize;

	uint8 * b = malloc(CB_SIZE);
	if (!b)
		error_msg_and_die("mkfile_fs: out of memory");

	readbytes = fread(b, 1, MIN(remaining_size, CB_SIZE), (FILE *)data);
	while (readbytes) {
		remaining_size -= readbytes;
		fullsize = rndup(readbytes, BLOCKSIZE);
		// Fill to end of block with zeros.
		memset(b + readbytes, 0, fullsize - readbytes);
		extend_inode_blk(fs, ipos, b, fullsize / BLOCKSIZE);
		readbytes = fread(b, 1, MIN(remaining_size, CB_SIZE), (FILE *)data);
	}
	if (ferror((FILE *)data))
		perror_msg_and_die("fh_read: read failed");
	if (remaining_size)
		error_msg_and_die("unexpected EOF while reading file");

	free(b);

	return size;
}

#ifdef HAVE_LIBARCHIVE
off_t la_read(filesystem *fs, inode_pos *ipos, off_t s /* ignored */, void *data)
{
	la_ssize_t readbytes;
	off_t actual_size = 0;
	int fullsize;

	uint8 * b = malloc(CB_SIZE);
	if (!b)
		error_msg_and_die("mkfile_fs: out of memory");

	readbytes = archive_read_data((struct archive *)data, b, CB_SIZE);
	while (readbytes > 0) {
		actual_size += readbytes;
		fullsize = rndup((uint32)readbytes, BLOCKSIZE);
		// Fill to end of block with zeros.
		memset(b + readbytes, 0, fullsize - readbytes);
		extend_inode_blk(fs, ipos, b, fullsize / BLOCKSIZE);
		readbytes = archive_read_data((struct archive *)data, b, CB_SIZE);
	}
	if (readbytes < 0)
		error_msg_and_die("archive_read_data(): %s",
			archive_error_string((struct archive *)data));

	free(b);

	return actual_size;


}
#endif

// make a file from a FILE*
static uint32
mkfile_fs(filesystem *fs, uint32 parent_nod, const char *name, uint32 mode, file_read_cb read_cb, void *data, off_t size, uid_t uid, gid_t gid, long long ctime, long long mtime)
{
	uint32 nod = mknod_fs(fs, parent_nod, name, mode|FM_IFREG, uid, gid, 0, 0, ctime, mtime);
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);
	off_t actual_size;
	inode_pos ipos;

	inode_pos_init(fs, &ipos, nod, INODE_POS_TRUNCATE, NULL);

	actual_size = read_cb(fs, &ipos, size, data);

	if (actual_size > 0x7fffffff) {
		if (fs->sb->s_rev_level < 1)
			fs_upgrade_rev1(fs);
		fs->sb->s_feature_ro_compat |= EXT2_FEATURE_RO_COMPAT_LARGE_FILE;
	}
	node->i_dir_acl = actual_size >> 32;
	node->i_size = actual_size;
	inode_pos_finish(fs, &ipos);
	put_nod(ni);
	return nod;
}

// retrieves a mode info from a struct stat
static uint32
get_mode(struct stat *st)
{
	uint32 mode = 0;

	if(st->st_mode & S_IRUSR)
		mode |= FM_IRUSR;
	if(st->st_mode & S_IWUSR)
		mode |= FM_IWUSR;
	if(st->st_mode & S_IXUSR)
		mode |= FM_IXUSR;
	if(st->st_mode & S_IRGRP)
		mode |= FM_IRGRP;
	if(st->st_mode & S_IWGRP)
		mode |= FM_IWGRP;
	if(st->st_mode & S_IXGRP)
		mode |= FM_IXGRP;
	if(st->st_mode & S_IROTH)
		mode |= FM_IROTH;
	if(st->st_mode & S_IWOTH)
		mode |= FM_IWOTH;
	if(st->st_mode & S_IXOTH)
		mode |= FM_IXOTH;
	if(st->st_mode & S_ISUID)
		mode |= FM_ISUID;
	if(st->st_mode & S_ISGID)
		mode |= FM_ISGID;
	if(st->st_mode & S_ISVTX)
		mode |= FM_ISVTX;
	return mode;
}

#if !defined(HAVE_LIBARCHIVE) || defined(GENEXT2FS_INTERNAL_TEST)
#define OCTAL_READ(field) tar_numeric_field_read((const unsigned char*)field, sizeof field)

static long long
tar_numeric_field_read(const unsigned char *field, size_t size)
{
	size_t i;
	unsigned long long res = 0;
	if(!size) error_msg_and_die("empty tar numeric field");
	if(field[0] & 0x80) {
		int negative = (field[0] & 0x40) != 0;
		/* Accumulate the complement for negative base-256 numbers. This
		 * validates sign extension without ever shifting away high bits. */
		res = (negative ? (unsigned char)~field[0] : field[0]) & 0x7f;
		for(i = 1; i < size; i++) {
			unsigned int byte = negative ? (unsigned char)~field[i] : field[i];
			if(res > ((unsigned long long)LLONG_MAX - byte) / 256)
				error_msg_and_die("tar numeric field out of range");
			res = res * 256 + byte;
		}
		return negative ? -1 - (long long)res : (long long)res;
	}
	for(i = 0; i < size && field[i] == ' '; i++) {}
	for(; i < size && field[i] >= '0' && field[i] <= '7'; i++) {
		unsigned int digit = field[i] - '0';
		if(res > ((unsigned long long)LLONG_MAX - digit) / 8)
			error_msg_and_die("tar numeric field out of range");
		res = res * 8 + digit;
	}
	for(; i < size; i++)
		if(field[i] != 0 && field[i] != ' ')
			error_msg_and_die("invalid tar numeric field");
	return res;
}
#endif

static uint32
checked_tar_number(long long value, uint32 maximum, const char *field)
{
	if(value < 0 || (unsigned long long)value > maximum)
		error_msg_and_die("tar %s out of range", field);
	return value;
}

int is_zero(char *block, size_t size)
{
	size_t i;
	for(i = 0; i < size; i++)
		if(block[i])
			return 0;
	return 1;
}

// Calculate total blocks needed on disk for a file of given size,
// including indirect, double-indirect and triple-indirect blocks.
static long
calc_file_alloc_blocks(unsigned long long size)
{
	const unsigned long long double_blocks = (unsigned long long)ADDR_PER_BLOCK * ADDR_PER_BLOCK;
	unsigned long long file_blocks = size / BLOCKSIZE + (size % BLOCKSIZE != 0);
	unsigned long long final_file_blocks;
	if(ext4_profile) {
		unsigned long long runs = file_blocks, metadata = 0;
		unsigned capacity = (BLOCKSIZE - 12) / 12;
		/* Worst case: one initialized extent per logical block (holes and
		 * group metadata can split every run). Splits leave one short left
		 * node at each level, hence the extra node in this recurrence.
		 * Also budget classic mapping for slow symlinks and the journal. */
		if(file_blocks > UINT32_MAX) return -1;
		while(runs > 4) {
			runs = (runs + capacity - 1) / capacity + 1;
			metadata += runs;
		}
		if(file_blocks > EXT2_IND_BLOCK) {
			unsigned long long indirect = (file_blocks + ADDR_PER_BLOCK - 1) / ADDR_PER_BLOCK;
			metadata += indirect;
			while(indirect > 1) {
				indirect = (indirect + ADDR_PER_BLOCK - 1) / ADDR_PER_BLOCK;
				metadata += indirect;
			}
		}
		if(file_blocks + metadata > LONG_MAX) return -1;
		return file_blocks + metadata;
	}
	if(file_blocks > EXT2_IND_BLOCK + ADDR_PER_BLOCK + double_blocks + double_blocks * ADDR_PER_BLOCK)
		return -1;

	/* Total file data blocks:
	 *  - direct blocks:         EXT2_NDIR_BLOCKS
	 *  - 1st indirect blocks: + ADDR_PER_BLOCK
	 *  - 2nd indirect blocks: + ADDR_PER_BLOCK*ADDR_PER_BLOCK
	 *  - 3rd indirect blocks: + ADDR_PER_BLOCK*ADDR_PER_BLOCK*ADDR_PER_BLOCK
	 *
	 * Total blocks allocated on disk:
	 *  - direct blocks:         EXT2_NDIR_BLOCKS
	 *  - 1st indirect blocks: + (1 + ADDR_PER_BLOCK)
	 *  - 2nd indirect blocks: + (1 + ADDR_PER_BLOCK + ADDR_PER_BLOCK*ADDR_PER_BLOCK)
	 *  - 3rd indirect blocks: + (1 + ADDR_PER_BLOCK + ADDR_PER_BLOCK*ADDR_PER_BLOCK + ADDR_PER_BLOCK*ADDR_PER_BLOCK*ADDR_PER_BLOCK)
	 */

	if(file_blocks <= EXT2_IND_BLOCK)
		return file_blocks;

	// All direct blocks used
	file_blocks -= EXT2_IND_BLOCK;
	final_file_blocks = EXT2_IND_BLOCK;

	// Need 1st indirection
	if(file_blocks <= ADDR_PER_BLOCK)
	{
		// +1 indirect block
		final_file_blocks += 1 + file_blocks;
		return final_file_blocks;
	}

	// All 1st indirect blocks used
	file_blocks -= ADDR_PER_BLOCK;
	final_file_blocks += 1 + ADDR_PER_BLOCK;

	// Need 2nd indirection
	if(file_blocks <= double_blocks)
	{
		long indirect_blocks = 1 + (file_blocks + ADDR_PER_BLOCK - 1) / ADDR_PER_BLOCK;
		final_file_blocks += file_blocks + indirect_blocks;
		return final_file_blocks;
	}

	// All 2nd indirect blocks used
	file_blocks -= double_blocks;
	final_file_blocks += 1 + ADDR_PER_BLOCK + double_blocks;

	// Need 3rd indirection
	if((file_blocks + double_blocks - 1) / double_blocks <= ADDR_PER_BLOCK)
	{
		long indirect_blocks = 1 + (file_blocks + double_blocks - 1) / double_blocks
		                         + (file_blocks + ADDR_PER_BLOCK - 1) / ADDR_PER_BLOCK;
		final_file_blocks += file_blocks + indirect_blocks;
		return final_file_blocks;
	}

	return -1;
}

/* Canonical image paths let different layers share directory accounting. */
static char *
stats_path(const char *base, const char *path)
{
	size_t len = strlen(base) + strlen(path) + 2;
	char *full = malloc(len), *src, *dst;
	if(!full)
		error_msg_and_die("out of memory counting directories");
	SNPRINTF(full, len, "%s/%s", path[0] == '/' ? "" : base, path);
	src = dst = full;
	while(*src) {
		char *part;
		size_t n;
		while(*src == '/') src++;
		part = src;
		while(*src && *src != '/') src++;
		n = src - part;
		if(!n || (n == 1 && part[0] == '.')) continue;
		if(n == 2 && !strncmp(part, "..", 2)) {
			while(dst > full && *--dst != '/') {}
			continue;
		}
		*dst++ = '/';
		memmove(dst, part, n);
		dst += n;
	}
	if(dst == full) *dst++ = '/';
	*dst = 0;
	return full;
}

static struct stats_dir *
stats_directory(struct stats *stats, const char *path)
{
	unsigned int hash = 5381;
	const unsigned char *p;
	struct stats_dir *dir;
	for(p = (const unsigned char *)path; *p; p++) hash = hash * 33 + *p;
	hash %= STATS_DIR_BUCKETS;
	for(dir = stats->dirs[hash]; dir; dir = dir->next)
		if(!strcmp(dir->path, path)) return dir;
	dir = calloc(1, sizeof(*dir));
	if(!dir) error_msg_and_die("out of memory counting directories");
	dir->path = xstrdup(path);
	dir->blocks = 1;
	dir->used = 24; /* . and .. */
	dir->next = stats->dirs[hash];
	stats->dirs[hash] = dir;
	return dir;
}

static void
stats_entry(struct stats *stats, const char *path, int is_dir)
{
	char *full = stats_path(stats->path, path);
	char *name = strrchr(full, '/');
	unsigned int reclen;
	struct stats_dir *parent;
	if(is_dir) stats_directory(stats, full);
	if(!name[1]) { free(full); return; }
	if(strlen(name + 1) > 255)
		error_msg_and_die("bad name '%s' (too long)", name + 1);
	reclen = sizeof(directory) + rndup(strlen(name + 1), 4);
	*name = 0;
	parent = stats_directory(stats, *full ? full : "/");
	/* Sequential packing is an upper bound on add2dir's first-fit packing.
	 * Duplicate entries may overestimate, but cannot make the image too small. */
	if(parent->used + reclen > BLOCKSIZE - (ext4_profile ? EXT4_DIR_TAIL_SIZE : 0)) {
		parent->blocks++;
		parent->used = 0;
	}
	parent->used += reclen;
	free(full);
}

static void
stats_finish(struct stats *stats)
{
	unsigned int i;
	for(i = 0; i < STATS_DIR_BUCKETS; i++) {
		struct stats_dir *dir = stats->dirs[i];
		while(dir) {
			struct stats_dir *next = dir->next;
			long blocks = calc_file_alloc_blocks((unsigned long long)dir->blocks * BLOCKSIZE);
			if(blocks < 0) error_msg_and_die("directory too large: %s", dir->path);
			stats->nblocks += blocks;
			free(dir->path);
			free(dir);
			dir = next;
		}
		stats->dirs[i] = NULL;
	}
}

#ifndef HAVE_LIBARCHIVE
/* Select seeking only for regular files, before attempting any seek. A failed
 * seek on a pipe must never become the starting point for a read fallback. */
static void
tar_skip(FILE *fh, unsigned long long bytes, off_t file_size)
{
	if(file_size >= 0) {
		off_t position = ftello(fh);
		if(position < 0)
			perror_msg_and_die("tar input position");
		if(position > file_size || bytes > (unsigned long long)(file_size - position))
			error_msg_and_die("truncated tar entry");
		if(fseeko(fh, (off_t)bytes, SEEK_CUR))
			perror_msg_and_die("skipping tar entry");
	} else {
		char discard[8192];
		while(bytes) {
			size_t amount = MIN(bytes, sizeof(discard));
			if(fread(discard, 1, amount, fh) != amount)
				error_msg_and_die("cannot read skipped tar entry");
			bytes -= amount;
		}
	}
}
#endif

static void
add2fs_from_tarball(filesystem *fs, uint32 this_nod, FILE * fh, int squash_uids, int squash_perms, int copy_xattrs, long long fs_timestamp, struct stats *stats)
{
#ifndef HAVE_LIBARCHIVE
	uint32 nod, hlnod, oldnod;
	uint32 uid, gid, mode, major, minor;
	long long ctime, mtime;
	char buffer[TAR_BLOCKSIZE];
	char pathbuf[TAR_FULLFILENAME], *path, *path2 = NULL, *dir, *name;
	char type;
	struct tar_header *tarhead = (void*)buffer;
	size_t filesize, padding;
	int nbnull = 0;
	int i, checksum, signed_checksum, unsigned_checksum;
	int has_longname = 0;
	char *longname = NULL;
	int has_longlink = 0, use_longlink;
	char *longlink = NULL;
	struct stat input_stat;
	off_t input_size;

	size_t readbytes;
	if(fstat(fileno(fh), &input_stat))
		perror_msg_and_die("tar input status");
	input_size = S_ISREG(input_stat.st_mode) ? input_stat.st_size : -1;
	while(1)
	{
		if (path2) {
			free(path2);
			path2 = NULL;
		}
		readbytes = fread(buffer, 1, TAR_BLOCKSIZE, fh);
		if (!readbytes)
			break;
		if (readbytes != TAR_BLOCKSIZE)
			error_msg_and_die("tarball has wrong size");
		if (is_zero(buffer, sizeof buffer))
		{
			if (nbnull++)
				break;
			continue;
		} else
			nbnull = 0;
		if (memcmp(tarhead->ustar, "ustar\00000", 8) && strcmp(tarhead->ustar, "ustar  "))
			error_msg_and_die("not a tarball");
		signed_checksum = unsigned_checksum = 0;
		checksum = checked_tar_number(OCTAL_READ(tarhead->checksum), INT_MAX, "checksum");
		memset(tarhead->checksum, ' ', sizeof tarhead->checksum);
		for(i = 0; i < TAR_BLOCKSIZE; i++)
		{
			signed_checksum += (signed char)buffer[i];
			unsigned_checksum += (unsigned char)buffer[i];
		}
		if(checksum != signed_checksum && checksum != unsigned_checksum)
			error_msg_and_die("tarball corrupted");
		{
			long long raw_size = OCTAL_READ(tarhead->filesize);
			if (raw_size < 0 || (unsigned long long)raw_size > (unsigned long long)SIZE_MAX)
				error_msg_and_die("tarball entry has an invalid size");
			filesize = (size_t)raw_size;
			padding = (TAR_BLOCKSIZE - filesize % TAR_BLOCKSIZE) % TAR_BLOCKSIZE;
		}
		mtime = OCTAL_READ(tarhead->mtime);
		if(ext4_profile) {
			if(!normalize_time) check_inode_seconds(mtime);
		}
		else mtime = checked_tar_number(mtime, UINT32_MAX, "mtime");
		ctime = fs_timestamp;
		uid = checked_tar_number(OCTAL_READ(tarhead->uid), UINT32_MAX, "uid");
		gid = checked_tar_number(OCTAL_READ(tarhead->gid), UINT32_MAX, "gid");
		mode = checked_tar_number(OCTAL_READ(tarhead->filemode), UINT16_MAX, "mode") & FM_IMASK;
		major = checked_tar_number(OCTAL_READ(tarhead->major), UINT32_MAX, "major");
		minor = checked_tar_number(OCTAL_READ(tarhead->minor), UINT32_MAX, "minor");
		type = tarhead->filetype;
		if (squash_uids)
			uid = gid = 0;
		if (squash_perms)
			mode &= ~(FM_IRWXG | FM_IRWXO);
		/* GNU long names and link targets are needed by both passes. */
		if(type == 'L' || type == 'K') {
			char **text = type == 'L' ? &longname : &longlink;
			if(filesize == SIZE_MAX)
				error_msg_and_die("tar name too large");
			free(*text);
			*text = calloc(1, filesize + 1);
			if(!*text) error_msg_and_die("out of memory reading tar name");
			if(fread(*text, 1, filesize, fh) != filesize)
				error_msg_and_die("truncated tar name");
			tar_skip(fh, padding, input_size);
			if(type == 'L') has_longname = 1;
			else has_longlink = 1;
			continue;
		}
		if(has_longname)
		{
			path = longname;
			has_longname = 0;
		} else {
			size_t plen = strnlen(tarhead->prefix, sizeof tarhead->prefix);
			size_t flen = strnlen(tarhead->filename, sizeof tarhead->filename);
			if (plen) {
				memcpy(pathbuf, tarhead->prefix, plen);
				pathbuf[plen++] = '/';
			}
			memcpy(pathbuf + plen, tarhead->filename, flen);
			pathbuf[plen + flen] = '\0';
			path = pathbuf;
		}
		use_longlink = has_longlink;
		has_longlink = 0;
		if (stats)
		{
			stats_entry(stats, path, type == '5');
			switch (type)
			{
				case '5':
					stats->ninodes++;
					break;
				case '2':
				{
					size_t linksize = use_longlink ? strlen(longlink) :
						strnlen(tarhead->linkedname, sizeof(tarhead->linkedname));
					if(linksize >= 4 * (EXT2_TIND_BLOCK+1))
						stats->nblocks += calc_file_alloc_blocks(linksize);
					stats->ninodes++;
					break;
				}
				case '0':
				case 0:
				case '7':
				{
					long total_blocks = calc_file_alloc_blocks(filesize);
					if(total_blocks == -1)
						error_msg_and_die("%s: file too large", path);
					stats->nblocks += total_blocks;
				}
				case '1':
				case '6':
				case '3':
				case '4':
					stats->ninodes++;
					break;
				default:
					break;
			}
			tar_skip(fh, (unsigned long long)filesize + padding, input_size);
		} else {
			if (fs && strcmp(path, "/") == 0) {
				// if the entry modifies the root node, don't call
				// basename and dirname but chmod the root node
				// directly
				tar_skip(fh, (unsigned long long)filesize + padding, input_size);
				if (type != '5') {
					error_msg("tarball entry \"%s\" skipped: root node must be a directory", path);
					continue;
				}
				mode |= FM_IFDIR;
				chmod_fs(fs, this_nod, mode, uid, gid);
				continue;
			}
			path2 = strdup(path);
			name = basename(path);
			dir = dirname(path2);
			if((!strcmp(name, ".")) || (!strcmp(name, "..")))
			{
				error_msg("tarball entry %s skipped", path);
				tar_skip(fh, (unsigned long long)filesize + padding, input_size);
				continue;
			}
			if(fs)
			{
				if(!(nod = find_path(fs, this_nod, dir)))
				{
					error_msg("tarball entry %s skipped: can't find directory '%s' to create '%s''", path, dir, name);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					continue;
				}
			}
			else
				nod = 0;
			/* Only directories update an existing entry; other types
			 * would create a second directory entry with the same name,
			 * which e2fsck reports as a duplicate. Skip them instead. */
			if(fs && type != '5' && find_dir(fs, nod, name))
			{
				error_msg("tarball entry %s skipped: duplicate entry", path);
				tar_skip(fh, (unsigned long long)filesize + padding, input_size);
				continue;
			}
			switch (type)
			{
				case '5':
					if((oldnod = find_path(fs, nod, name)))
						chmod_fs(fs, nod = oldnod, mode, uid, gid);
					else
						nod = mkdir_fs(fs, nod, name, mode, uid, gid, ctime, mtime);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				case '0':
				case 0:
				case '7':
					nod = mkfile_fs(fs, nod, name, mode, fh_read, fh, filesize, uid, gid, ctime, mtime);
					tar_skip(fh, padding, input_size);
					break;
				case '1':
				{
					/* linkedname is a fixed-width field and is not
					 * necessarily NUL-terminated; bound the copy. */
					char target[sizeof(tarhead->linkedname) + 1];
					const char *linktarget = longlink;
					if(!use_longlink) {
						size_t tlen = strnlen(tarhead->linkedname, sizeof(tarhead->linkedname));
						memcpy(target, tarhead->linkedname, tlen);
						target[tlen] = '\0';
						linktarget = target;
					}
					if(!(hlnod = find_path(fs, this_nod, linktarget)))
					{
						error_msg("tarball entry %s skipped: can't find hardlink destination '%s' to create '%s''", path, linktarget, name);
						tar_skip(fh, (unsigned long long)filesize + padding, input_size);
						continue;
					}
					add2dir(fs, nod, hlnod, name);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				}
				case '2':
					if(use_longlink)
						mklink_fs(fs, nod, name, strlen(longlink), (uint8*)longlink, uid, gid, ctime, mtime);
					else
						mklink_fs(fs, nod, name, strnlen(tarhead->linkedname, sizeof(tarhead->linkedname)), (uint8*)tarhead->linkedname, uid, gid, ctime, mtime);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				case '6':
					nod = mknod_fs(fs, nod, name, mode|FM_IFIFO, uid, gid, 0, 0, ctime, mtime);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				case '3':
					nod = mknod_fs(fs, nod, name, mode|FM_IFCHR, uid, gid, major, minor, ctime, mtime);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				case '4':
					nod = mknod_fs(fs, nod, name, mode|FM_IFBLK, uid, gid, major, minor, ctime, mtime);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					break;
				default:
					error_msg("tarball entry %s skipped: bad type '%c' for entry '%s'", path, type, name);
					tar_skip(fh, (unsigned long long)filesize + padding, input_size);
					continue;
			}
		}
	}
	if (path2)
		free(path2);
	if (nbnull != 2)
		error_msg_and_die("tarball has wrong size");
	if(longname)
		free(longname);
	if(longlink)
		free(longlink);
#else
	int r;
	uint32 nod, lnknod, existing_nod;
	struct archive *a;
	struct archive_entry *entry;
	char *path2, *path3, *dir, *name, *lnk;
	unsigned long long filesize;
	uint32 uid, gid, mode;
	long long ctime, mtime;
	locale_t archive_locale;
	locale_t old_locale;
	/*
	 * Enable system locale - change from the standard (C) to system locale.
	 * This allows libarchive (in case it is activated) to handle filenames.
	 * We only change LC_CTYPE since libarchive only needs the charset set.
	 * We don't use LC_ALL because it causes problems on some systems.
	 * We restore the original LC_CTYPE after extraction to avoid side effects.
	 * We use uselocale instead of setlocale to avoid setting LC_CTYPE globally.
	 * See on libarchive Website for a more complete description of the issue:
	 *  https://github.com/libarchive/libarchive/issues/587
	 *  https://github.com/libarchive/libarchive/wiki/Filenames
	 *  https://github.com/sbabic/swupdate/blob/master/handlers/archive_handler.c#L94
	 */
	archive_locale = newlocale(LC_CTYPE_MASK, "", (locale_t)0);
	old_locale = uselocale(archive_locale);
	a = archive_read_new();
	if (a == NULL)
		error_msg_and_die("Couldn't create archive reader.");
	if (archive_read_support_filter_all(a) != ARCHIVE_OK)
		error_msg_and_die("Couldn't enable decompression");
	/* Other format bidders may seek, which breaks tar input from a pipe
	 * with affected libarchive versions (libarchive issue #3780). */
	if (archive_read_support_format_tar(a) != ARCHIVE_OK)
		error_msg_and_die("Couldn't enable read formats");

	if ((r = archive_read_open_FILE(a, fh)))
		error_msg_and_die("archive_read_open_FILE(): %s", archive_error_string(a));

	for (;;) {
		r = archive_read_next_header(a, &entry);
		if (r == ARCHIVE_EOF)
			break;
		if (r != ARCHIVE_OK)
			error_msg_and_die("archive_read_next_header(): %s",
			    archive_error_string(a));
		mode = archive_entry_mode(entry);
		if (stats)
		{
			check_source_times(archive_entry_ctime(entry), archive_entry_mtime(entry),
				archive_entry_ctime_nsec(entry), archive_entry_mtime_nsec(entry));
			stats_entry(stats, archive_entry_pathname(entry), (mode & S_IFMT) == S_IFDIR);
			// depending on the archive, the entry size might not
			// be set in the first place in which case the
			// estimate might be totally off
			filesize = archive_entry_size(entry);
			switch(mode & S_IFMT)
			{
				case S_IFLNK:
					filesize = strlen(archive_entry_symlink(entry));
					if(filesize >= 4 * (EXT2_TIND_BLOCK+1))
						stats->nblocks += calc_file_alloc_blocks(filesize);
					stats->ninodes++;
					if(archive_entry_xattr_count(entry) > 0)
						stats->nblocks++;
					break;
				case S_IFREG:
				{
					long total_blocks = calc_file_alloc_blocks(filesize);
					if(total_blocks == -1)
						error_msg_and_die("file too large");
					stats->nblocks += total_blocks;
				}
				case S_IFCHR:
				case S_IFBLK:
				case S_IFIFO:
				case S_IFSOCK:
					stats->ninodes++;
					if(archive_entry_xattr_count(entry) > 0)
						stats->nblocks++;
					break;
				case S_IFDIR:
					stats->ninodes++;
					if(archive_entry_xattr_count(entry) > 0)
						stats->nblocks++;
					break;
				default:
					break;
			}
			continue;
		}
		path2 = strdup(archive_entry_pathname(entry));
		path3 = strdup(archive_entry_pathname(entry));
		name = basename(path2);
		dir = dirname(path3);
		if(!(nod = find_path(fs, this_nod, dir)))
		{
			error_msg("can't find directory '%s' to create '%s''", dir, name);
			free(path2);
			free(path3);
			continue;
		}
		uid = checked_tar_number(archive_entry_uid(entry), UINT32_MAX, "uid");
		gid = checked_tar_number(archive_entry_gid(entry), UINT32_MAX, "gid");
		if (squash_uids)
			uid = gid = 0;
		if (squash_perms)
			mode &= ~(FM_IRWXG | FM_IRWXO);
		if((existing_nod = find_dir(fs, nod, name)))
			chmod_fs(fs, existing_nod, mode, uid, gid);
			// FIXME: if the entry is a regular file, update
			// content
		else {
			uint32 entry_nod = 0;
			ctime = archive_entry_ctime(entry);
			mtime = archive_entry_mtime(entry);
			switch(mode & S_IFMT)
			{
#if HAVE_STRUCT_STAT_ST_RDEV
				case S_IFCHR:
					entry_nod = mknod_fs(fs, nod, name, mode|FM_IFCHR, uid, gid, major(archive_entry_rdev(entry)), minor(archive_entry_rdev(entry)), ctime, mtime);
					break;
				case S_IFBLK:
					entry_nod = mknod_fs(fs, nod, name, mode|FM_IFBLK, uid, gid, major(archive_entry_rdev(entry)), minor(archive_entry_rdev(entry)), ctime, mtime);
					break;
#endif
				case S_IFIFO:
					entry_nod = mknod_fs(fs, nod, name, mode|FM_IFIFO, uid, gid, 0, 0, ctime, mtime);
					break;
				case S_IFSOCK:
					entry_nod = mknod_fs(fs, nod, name, mode|FM_IFSOCK, uid, gid, 0, 0, ctime, mtime);
					break;
				case S_IFLNK:
					lnk = xstrdup(archive_entry_symlink(entry));
					entry_nod = mklink_fs(fs, nod, name, strlen(lnk), (uint8*)lnk, uid, gid, ctime, mtime);
					free(lnk);
					break;
				case S_IFREG:
					// we pass a filesize of zero because
					// libarchive will take care of it for
					// us and the archive does not
					// necessarily contain the file size
					// in the first place
					entry_nod = mkfile_fs(fs, nod, name, mode, la_read, a, 0, uid, gid, ctime, mtime);
					break;
				case S_IFDIR:
					entry_nod = mkdir_fs(fs, nod, name, mode, uid, gid, ctime, mtime);
					break;
				default:
					// probably a hardlink
					if (archive_entry_hardlink(entry) != NULL) {
						if(!(lnknod = find_path(fs, this_nod, archive_entry_hardlink(entry))))
							error_msg_and_die("path %s not found in filesystem", archive_entry_hardlink(entry));
						add2dir(fs, nod, lnknod, name);
					} else {
						error_msg("ignoring entry %s with mode %d", archive_entry_pathname(entry), mode & S_IFMT);
					}
			}
			if(entry_nod)
				set_inode_nanos(fs, entry_nod, archive_entry_ctime_nsec(entry), archive_entry_mtime_nsec(entry));
			// set extended attributes from the archive entry
			if (entry_nod && copy_xattrs && archive_entry_xattr_count(entry) > 0) {
				int xcount = archive_entry_xattr_count(entry);
				struct xattr_item *xitems = calloc(xcount, sizeof(struct xattr_item));
				int xi = 0;
				if (!xitems)
					error_msg_and_die(memory_exhausted);
				archive_entry_xattr_reset(entry);
				while (xi < xcount) {
					const char *xname;
					const void *xvalue;
					size_t xvalue_len;
					if (archive_entry_xattr_next(entry, &xname, &xvalue, &xvalue_len) != ARCHIVE_OK)
						break;
					if (xvalue_len > UINT32_MAX) {
						error_msg("xattr value too large, skipping %s", xname);
						continue;
					}
					xitems[xi].name = xname;
					xitems[xi].value = xvalue;
					xitems[xi].value_len = (uint32)xvalue_len;
					xi++;
				}
				if (xi > 0)
					set_xattrs(fs, entry_nod, xitems, xi);
				free(xitems);
			}
		}
		free(path2);
		free(path3);
	}
	archive_read_close(a);
	archive_read_free(a);
	uselocale(old_locale);
	freelocale(archive_locale);
#endif
}

// add or fixup entries to the filesystem from a text file
/*  device table entries take the form of:
    <path>	<type> <mode>	<uid>	<gid>	<major>	<minor>	<start>	<inc>	<count>
    /dev/mem     c    640       0       0         1       1       0     0         -

    type can be one of: 
	f	A regular file
	d	Directory
	c	Character special device file
	b	Block special device file
	p	Fifo (named pipe)
	l	Symbolic link

    I don't bother with hard links (special cases of regular files),
    or sockets.

    Regular files must exist in the target root directory.  If a char,
    block, fifo, or directory does not exist, it will be created.
*/

static char *
parse_device_number(char *text, unsigned long *value, int base,
		     const char *field, int lineno, int *present)
{
	char *end;
	unsigned long result;

	while (isspace((unsigned char)*text))
		text++;
	if (!*text || (*text == '-' && (!text[1] || isspace((unsigned char)text[1])))) {
		*present = 0;
		return text;
	}
	if (!isdigit((unsigned char)*text))
		error_msg_and_die("device table line %d: invalid %s", lineno, field);
	errno = 0;
	result = strtoul(text, &end, base);
	if (errno == ERANGE || result > UINT32_MAX ||
	    (*end && !isspace((unsigned char)*end)))
		error_msg_and_die("device table line %d: invalid %s", lineno, field);
	*value = result;
	*present = 1;
	return end;
}

static void
add2fs_from_file(filesystem *fs, uint32 this_nod, FILE * fh, long long fs_timestamp, struct stats *stats)
{
	unsigned long mode, uid, gid, major, minor;
	unsigned long start, increment, count;
	uint32 nod;
	long long ctime, mtime;
	char *c, type, *path = NULL, *path2 = NULL, *dir, *name, *line = NULL;
	size_t len = 0;
	struct stat st;
	int nbargs, path_end, root_entry, lineno = 0;
	nod_info *ni;
	inode *pnode;

	if(fstat(fileno(fh), &st))
		perror_msg_and_die("device table status");
	ctime = fs_timestamp;
	mtime = st.st_mtime;
	while(getline(&line, &len, fh) >= 0)
	{
		mode = uid = gid = major = minor = 0;
		start = 0; increment = 1; count = 0;
		lineno++;
		if (path) {
			free(path);
			path = NULL;
		}
		if (path2) {
			free(path2);
			path2 = NULL;
		}
		/* A hash within the pathname is literal; comments may precede
		 * the pathname or follow it. %n includes any leading whitespace. */
		path = malloc(512);
		if(!path) error_msg_and_die(memory_exhausted);
		nbargs = sscanf(line, "%511s%n", path, &path_end);
		if(nbargs < 1 || path[0] == '#')
			continue;
		if((c = strchr(line + path_end, '#')))
			*c = 0;
		{
			char *p = line + path_end;
			unsigned long *fields[] = {&mode, &uid, &gid, &major, &minor,
						   &start, &increment, &count};
			const char *names[] = {"mode", "uid", "gid", "major", "minor",
					       "start", "increment", "count"};
			int bases[] = {8, 10, 10, 10, 10, 10, 10, 10};
			int field, present = 0, bad_format = 1;
			while (isspace((unsigned char)*p))
				p++;
			if (*p) {
				type = *p++;
				p = parse_device_number(p, fields[0], bases[0],
							names[0], lineno, &present);
				bad_format = !present;
				for (field = 1; field < 8 && !bad_format; field++) {
					p = parse_device_number(p, fields[field], bases[field],
								names[field], lineno, &present);
					if (!present)
						break;
				}
			}
			if (bad_format) {
				error_msg("device table line %d skipped: bad format for entry '%s'", lineno, path);
				continue;
			}
		}
		mode &= FM_IMASK;
		root_entry = !strcmp(path, "/");
		if (fs && root_entry) {
			// if the entry modifies the root node, don't call
			// basename and dirname but chmod the root node
			// directly
			if (type != 'd') {
				error_msg("device table line %d skipped: root node must be a directory", lineno);
				continue;
			}
			mode |= FM_IFDIR;
			chmod_fs(fs, this_nod, mode, uid, gid);
			continue;
		}
		path2 = strdup(path);
		name = basename(path);
		dir = dirname(path2);
		if((!strcmp(name, ".")) || (!strcmp(name, "..")))
		{
			error_msg("device table line %d skipped", lineno);
			continue;
		}
		if(fs)
		{
			if(!(nod = find_path(fs, this_nod, dir)))
			{
				error_msg("device table line %d skipped: can't find directory '%s' to create '%s''", lineno, dir, name);
				continue;
			}
			pnode = get_nod(fs, nod, &ni);
			if((pnode->i_mode & FM_IFMT) != FM_IFDIR)
			{
				error_msg("device table line %d skipped: parent '%s' is not a directory so won't create '%s'", lineno, dir, name);
				put_nod(ni);
				continue;
			}
			put_nod(ni);
		}
		else
			nod = 0;
		switch (type)
		{
			case 'd':
				mode |= FM_IFDIR;
				break;
			case 'f':
				mode |= FM_IFREG;
				break;
			case 'l':
				mode |= FM_IFLNK;
				break;
			case 'p':
				mode |= FM_IFIFO;
				break;
			case 's':
				mode |= FM_IFSOCK;
				break;
			case 'c':
				mode |= FM_IFCHR;
				break;
			case 'b':
				mode |= FM_IFBLK;
				break;
			default:
				error_msg("device table line %d skipped: bad type '%c' for entry '%s'", lineno, type, name);
				continue;
		}
		if(stats) {
			/* Only effective, potentially creating entries use spec mtime.
			 * Keep existing counting (including root entries) unchanged.
			 * Directory packing stats do not reliably identify all existing
			 * nodes, so other chmod-only cases remain conservative. */
			if(!root_entry && (!count || start < count))
				check_source_times(ctime, mtime, 0, stat_mtime_nsec(&st));
			if(count > 0) {
				if(count > start) {
					unsigned long i;
					size_t size = strlen(path) + 32;
					char *numbered = malloc(size);
					if(!numbered) error_msg_and_die("out of memory counting devices");
					for(i = start; i < count; i++) {
						SNPRINTF(numbered, size, "%s%lu", path, i);
						stats_entry(stats, numbered, type == 'd');
					}
					free(numbered);
					stats->ninodes += count - start;
				}
			} else {
				stats_entry(stats, path, type == 'd');
				stats->ninodes++;
			}
		} else {
			if(count > 0)
			{
				char *dname;
				unsigned long i;
				size_t len;
				/* %lu needs up to 20 digits plus the NUL. */
				len = strlen(name) + 20 + 1;
				dname = malloc(len);
				if(!dname)
					error_msg_and_die("out of memory creating device names");
				for(i = start; i < count; i++)
				{
					uint32 oldnod;
					SNPRINTF(dname, len, "%s%lu", name, i);
					oldnod = find_dir(fs, nod, dname);
					if(oldnod)
						chmod_fs(fs, oldnod, mode, uid, gid);
					else {
						uint32 created = mknod_fs(fs, nod, dname, mode, uid, gid, major, minor + (i - start) * increment, ctime, mtime);
						set_inode_nanos(fs, created, 0, stat_mtime_nsec(&st));
					}
				}
				free(dname);
			}
			else
			{
				uint32 oldnod = find_dir(fs, nod, name);
				if(oldnod)
					chmod_fs(fs, oldnod, mode, uid, gid);
				else {
					uint32 created = mknod_fs(fs, nod, name, mode, uid, gid, major, minor, ctime, mtime);
					set_inode_nanos(fs, created, 0, stat_mtime_nsec(&st));
				}
			}
		}
	}
	if(!feof(fh))
		perror_msg_and_die("reading device table");
	if (line)
		free(line);
	if (path) 
		free(path);
	if (path2)
		free(path2);
}

// adds a tree of entries to the filesystem from current dir
static void
add2fs_from_dir(filesystem *fs, uint32 this_nod, int squash_uids, int squash_perms, int copy_xattrs, long long fs_timestamp, struct stats *stats)
{
	uint32 nod;
	uint32 uid, gid, mode;
	long long ctime, mtime;
	const char *name;
	FILE *fh;
	struct dirent **dents = NULL;
	struct stat st;
	char *lnk;
	uint32 save_nod;
	int numdirs, i;
	off_t filesize;

	if((numdirs = scandir(".", &dents, NULL, alphasort)) == -1)
		perror_msg_and_die(".");
	for (i = 0; i < numdirs; ++i)
	{
		struct dirent *dent = dents[i];
		if((!strcmp(dent->d_name, ".")) || (!strcmp(dent->d_name, ".."))) {
			free(dent);
			continue;
		}
		nod = 0;
		if(lstat(dent->d_name, &st) < 0) {
			perror_msg("lstat: %s", dent->d_name);
			free(dent);
			continue;
		}
		uid = st.st_uid;
		gid = st.st_gid;
		ctime = fs_timestamp;
		mtime = st.st_mtime;
		name = dent->d_name;
		mode = get_mode(&st);
		if(squash_uids)
			uid = gid = 0;
		if(squash_perms)
			mode &= ~(FM_IRWXG | FM_IRWXO);
		if(stats) {
			check_source_times(ctime, mtime, 0, stat_mtime_nsec(&st));
			stats_entry(stats, name, S_ISDIR(st.st_mode));
			switch(st.st_mode & S_IFMT)
			{
				case S_IFLNK:
					if(st.st_size >= 4 * (EXT2_TIND_BLOCK+1))
						stats->nblocks += (st.st_size + BLOCKSIZE - 1) / BLOCKSIZE;
					stats->ninodes++;
#if HAVE_LLISTXATTR
					if(copy_xattrs && llistxattr(dent->d_name, NULL, 0) > 0)
						stats->nblocks++;
#endif
					break;
				case S_IFREG:
				{
					int total_blocks = calc_file_alloc_blocks(st.st_size);
					if(total_blocks == -1)
						error_msg_and_die("%s: file too large", dent->d_name);
					stats->nblocks += total_blocks;
					// Fall through
				}
				case S_IFCHR:
				case S_IFBLK:
				case S_IFIFO:
				case S_IFSOCK:
					stats->ninodes++;
#if HAVE_LLISTXATTR
					if(copy_xattrs && llistxattr(dent->d_name, NULL, 0) > 0)
						stats->nblocks++;
#endif
					break;
				case S_IFDIR:
				{
					const char *parent_path = stats->path;
					char *child_path = stats_path(parent_path, name);
					stats->ninodes++;
#if HAVE_LLISTXATTR
					if(copy_xattrs && llistxattr(dent->d_name, NULL, 0) > 0)
						stats->nblocks++;
#endif
					if(chdir(dent->d_name) < 0)
						perror_msg_and_die("%s", dent->d_name);
					stats->path = child_path;
					add2fs_from_dir(fs, this_nod, squash_uids, squash_perms, copy_xattrs, fs_timestamp, stats);
					stats->path = parent_path;
					free(child_path);
					if (chdir("..") == -1)
						perror_msg_and_die("..");

					break;
				}
				default:
					break;
			}
		}
		else
		{
			if((nod = find_dir(fs, this_nod, name)))
			{
				error_msg("ignoring duplicate entry %s", name);
				if(S_ISDIR(st.st_mode)) {
					if(chdir(dent->d_name) < 0)
						perror_msg_and_die("%s", name);
					add2fs_from_dir(fs, nod, squash_uids, squash_perms, copy_xattrs, fs_timestamp, stats);
					if (chdir("..") == -1)
						perror_msg_and_die("..");
				}
				free(dent);
				continue;
			}
			save_nod = 0;
			/* Check for hardlinks */
			if (!S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) && st.st_nlink > 1) {
				int32 hdlink = is_hardlink(fs, st.st_dev, st.st_ino);
				if (hdlink >= 0) {
					add2dir(fs, this_nod, fs->hdlinks.hdl[hdlink].dst_nod, name);
					free(dent);
					continue;
				} else {
					save_nod = 1;
				}
			}
			switch(st.st_mode & S_IFMT)
			{
#if HAVE_STRUCT_STAT_ST_RDEV
				case S_IFCHR:
					nod = mknod_fs(fs, this_nod, name, mode|FM_IFCHR, uid, gid, major(st.st_rdev), minor(st.st_rdev), ctime, mtime);
					break;
				case S_IFBLK:
					nod = mknod_fs(fs, this_nod, name, mode|FM_IFBLK, uid, gid, major(st.st_rdev), minor(st.st_rdev), ctime, mtime);
					break;
#endif
				case S_IFIFO:
					nod = mknod_fs(fs, this_nod, name, mode|FM_IFIFO, uid, gid, 0, 0, ctime, mtime);
					break;
				case S_IFSOCK:
					nod = mknod_fs(fs, this_nod, name, mode|FM_IFSOCK, uid, gid, 0, 0, ctime, mtime);
					break;
				case S_IFLNK:
				{
					ssize_t length;
					/* Read the maximum representable target, plus one byte
					 * to detect truncation if the link grew after lstat. */
					lnk = malloc(BLOCKSIZE);
					if (lnk == NULL)
						error_msg_and_die(memory_exhausted);
					length = readlink(dent->d_name, lnk, BLOCKSIZE);
					if(length < 0)
						perror_msg_and_die("readlink: %s", dent->d_name);
					nod = mklink_fs(fs, this_nod, name, length, (uint8*)lnk, uid, gid, ctime, mtime);
					free(lnk);
					break;
				}
				case S_IFREG:
					fh = fopen(dent->d_name, "rb");
					if (!fh) {
						perror_msg("Unable to open file %s", dent->d_name);
						break;
					}
					if (fseeko(fh, 0, SEEK_END) != 0 || (filesize = ftello(fh)) < 0)
						perror_msg_and_die("Unable to size file %s", dent->d_name);
					rewind(fh);
					nod = mkfile_fs(fs, this_nod, name, mode, fh_read, fh, filesize, uid, gid, ctime, mtime);
					fclose(fh);
					break;
				case S_IFDIR:
					nod = mkdir_fs(fs, this_nod, name, mode, uid, gid, ctime, mtime);
					if(chdir(dent->d_name) < 0)
						perror_msg_and_die("%s", name);
					add2fs_from_dir(fs, nod, squash_uids, squash_perms, copy_xattrs, fs_timestamp, stats);
					if (chdir("..") == -1)
						perror_msg_and_die("..");
					break;
				default:
					error_msg("ignoring entry %s", name);
			}
			if(nod) set_inode_nanos(fs, nod, 0, stat_mtime_nsec(&st));
			if (save_nod && nod) {
				if (fs->hdlinks.count == fs->hdlink_cnt) {
					if ((fs->hdlinks.hdl =
						 realloc (fs->hdlinks.hdl, (fs->hdlink_cnt + HDLINK_CNT) *
								  sizeof (struct hdlink_s))) == NULL) {
						error_msg_and_die("Not enough memory");
					}
					fs->hdlink_cnt += HDLINK_CNT;
				}
				fs->hdlinks.hdl[fs->hdlinks.count].src_device = st.st_dev;
				fs->hdlinks.hdl[fs->hdlinks.count].src_inode = st.st_ino;
				fs->hdlinks.hdl[fs->hdlinks.count].dst_nod = nod;
				fs->hdlinks.count++;
			}
#if HAVE_LLISTXATTR
			// read and set xattrs from host file
			if (copy_xattrs && nod) {
				ssize_t xlist_size = llistxattr(dent->d_name, NULL, 0);
				if (xlist_size > 0) {
					char *xlist = malloc(xlist_size);
					if (!xlist)
						error_msg_and_die(memory_exhausted);
					xlist_size = llistxattr(dent->d_name, xlist, xlist_size);
					if (xlist_size > 0) {
						int xcount = 0;
						char *p;
						struct xattr_item *xitems;
						int xi;

						// count xattrs
						for (p = xlist; p < xlist + xlist_size; p += strlen(p) + 1)
							xcount++;
						xitems = calloc(xcount, sizeof(struct xattr_item));
						if (!xitems)
							error_msg_and_die(memory_exhausted);

						// read each xattr value
						xi = 0;
						for (p = xlist; p < xlist + xlist_size; p += strlen(p) + 1) {
							ssize_t val_size = lgetxattr(dent->d_name, p, NULL, 0);
							if (val_size < 0)
								continue;
							xitems[xi].name = p;
							if (val_size > 0) {
								void *val = malloc(val_size);
								if (!val)
									error_msg_and_die(memory_exhausted);
								if (lgetxattr(dent->d_name, p, val, val_size) != val_size) {
									free(val);
									continue;
								}
								xitems[xi].value = val;
							} else {
								xitems[xi].value = NULL;
							}
							xitems[xi].value_len = val_size;
							xi++;
						}
						if (xi > 0)
							set_xattrs(fs, nod, xitems, xi);
						{ int j; for (j = 0; j < xi; j++)
							free((void *)xitems[j].value); }
						free(xitems);
					}
					free(xlist);
				}
			}
#endif
		}
		free(dent);
	}
	free(dents);
}

// Copy size blocks from src to dst, putting holes in the output
// file (if possible) if the input block is all zeros.
static void
copy_file(filesystem *fs, FILE *dst, FILE *src, size_t size)
{
	uint8 *b;

	b = malloc(BLOCKSIZE);
	if (!b)
		error_msg_and_die("copy_file: out of memory");
	if (fseek(src, 0, SEEK_SET))
		perror_msg_and_die("fseek");
	if ((dst != stdout) && ftruncate(fileno(dst), 0))
		perror_msg_and_die("copy_file: ftruncate");
	while (size > 0) {
		if (fread(b, BLOCKSIZE, 1, src) != 1)
			perror_msg_and_die("copy failed on read");
		if ((dst != stdout) && fs->holes && is_blk_empty(b)) {
			/* Empty block, just skip it */
			if (fseek(dst, BLOCKSIZE, SEEK_CUR))
				perror_msg_and_die("fseek");
		} else {
			if (fwrite(b, BLOCKSIZE, 1, dst) != 1)
				perror_msg_and_die("copy failed on write");
		}
		size--;
	}
	free(b);
}

// Allocate a new filesystem structure, allocate internal memory,
// and initialize the contents.
static filesystem *
alloc_fs(int swapit, char *fname, uint32 nbblocks, FILE *srcfile)
{
	filesystem *fs;
	struct stat srcstat, dststat;

	fs = malloc(sizeof(*fs));
	if (!fs)
		error_msg_and_die("not enough memory for filesystem");
	memset(fs, 0, sizeof(*fs));
	fs->swapit = swapit;
	cache_init(&fs->blks, MAX_FREE_CACHE_BLOCKS, blk_elem_val, blk_freed);
	cache_init(&fs->gds, MAX_FREE_CACHE_GDS, gd_elem_val, gd_freed);
	cache_init(&fs->blkmaps, MAX_FREE_CACHE_BLOCKMAPS,
		   blkmap_elem_val, blkmap_freed);
	cache_init(&fs->inodes, MAX_FREE_CACHE_INODES,
		   inode_elem_val, inode_freed);
	fs->hdlink_cnt = HDLINK_CNT;
	fs->hdlinks.hdl = calloc(sizeof(struct hdlink_s), fs->hdlink_cnt);
	if (!fs->hdlinks.hdl)
		error_msg_and_die("Not enough memory");
	fs->hdlinks.count = 0 ;

	if (strcmp(fname, "-") == 0) {
		fs->f = tmpfile();
		/* Updating a starting image to stdout still needs the input
		 * image copied into the temporary file. */
		if (fs->f && srcfile)
			copy_file(fs, fs->f, srcfile, nbblocks);
	} else if (srcfile) {
		if (fstat(fileno(srcfile), &srcstat))
			perror_msg_and_die("fstat srcfile");
		if (stat(fname, &dststat) == 0
		    && srcstat.st_ino == dststat.st_ino
		    && srcstat.st_dev == dststat.st_dev)
		  {
			// source and destination are the same file, don't
			// truncate or copy, just use the file.
			fs->f = fopen(fname, "r+b");
		} else {
			fs->f = fopen(fname, "w+b");
			if (fs->f)
				copy_file(fs, fs->f, srcfile, nbblocks);
		}
	} else
		fs->f = fopen(fname, "w+b");
	if (!fs->f)
		perror_msg_and_die("opening %s", fname);
	return fs;
}

/* Make sure the output file is the right size */
static void
set_file_size(filesystem *fs)
{
	if (ftruncate(fileno(fs->f),
		      ((off_t) fs->sb->s_blocks_count) * BLOCKSIZE))
		perror_msg_and_die("set_file_size: ftruncate");
}

static uint32
default_journal_blocks(unsigned long blocks)
{
	if(blocks < 32768) return 1024;
	if(blocks < 256 * 1024) return 4096;
	if(blocks < 512 * 1024) return 8192;
	if(blocks < 1024 * 1024) return 16384;
	return 32768;
}

static void
create_journal(filesystem *fs, uint32 blocks, long long timestamp)
{
	uint8 *buffer = get_workblk();
	journal_superblock *journal = (journal_superblock *)buffer;
	inode_pos ipos;
	nod_info *ni;
	inode *node;
	uint32 i;
	int holes = fs->holes;

	/* Journal blocks must be allocated even with -z. */
	fs->holes = 0;
	memset(buffer, 0, BLOCKSIZE);
#define JOURNAL_WORD(value) (fs->swapit ? (uint32)(value) : swab32(value))
	journal->magic = JOURNAL_WORD(0xc03b3998U);
	journal->blocktype = JOURNAL_WORD(4); /* JBD superblock version 2 */
	journal->blocksize = JOURNAL_WORD(BLOCKSIZE);
	journal->maxlen = JOURNAL_WORD(blocks);
	journal->first = JOURNAL_WORD(1);
	journal->sequence = JOURNAL_WORD(1);
	journal->nr_users = JOURNAL_WORD(1);
#undef JOURNAL_WORD
	memcpy(journal->uuid, fs->sb->s_uuid, sizeof(journal->uuid));
	inode_pos_init(fs, &ipos, EXT3_JOURNAL_INO, INODE_POS_EXTEND, NULL);
	extend_inode_blk(fs, &ipos, buffer, 1);
	memset(buffer, 0, BLOCKSIZE);
	for(i = 1; i < blocks; i++)
		extend_inode_blk(fs, &ipos, buffer, 1);
	inode_pos_finish(fs, &ipos);
	free_workblk(buffer);
	fs->holes = holes;

	node = get_nod(fs, EXT3_JOURNAL_INO, &ni);
	node->i_size = blocks * BLOCKSIZE;
	node->i_mode = FM_IFREG | 0600;
	node->i_links_count = 1;
	set_inode_times(fs, node, timestamp, timestamp);
	memcpy(fs->sb->s_jnl_blocks, node->i_block, sizeof(node->i_block));
	fs->sb->s_jnl_blocks[16] = node->i_size;
	put_nod(ni);
	fs->sb->s_journal_inum = EXT3_JOURNAL_INO;
	fs->sb->s_jnl_backup_type = 1;
	fs->sb->s_mkfs_time = timestamp;
	fs->sb->s_feature_compat |= EXT3_FEATURE_COMPAT_HAS_JOURNAL;
}

static void
create_resize_inode(filesystem *fs, long long timestamp)
{
	uint32 groups = GRP_NBGROUPS(fs);
	uint32 gdsz = rndup(groups * sizeof(groupdescriptor), BLOCKSIZE) / BLOCKSIZE;
	uint32 indirect = alloc_blk(fs, EXT2_RESIZE_INO);
	uint32 i, group, allocated_blocks = 1;
	blkmap_info *dmi;
	uint32 *dindir = get_blkmap(fs, indirect, &dmi);
	nod_info *ni;
	inode *node;
	unsigned long long size;

	memset(dindir, 0, BLOCKSIZE);
	for(i = 0; i < fs->sb->s_reserved_gdt_blocks; i++) {
		uint32 primary = fs->sb->s_first_data_block + 1 + gdsz + i;
		uint32 backup_index = 0;
		blkmap_info *bmi;
		uint32 *backups = get_blkmap(fs, primary, &bmi);
		memset(backups, 0, BLOCKSIZE);
		/* GDT growth rotates through the double-indirect block. */
		dindir[(gdsz + i) % ADDR_PER_BLOCK] = primary;
		allocated_blocks++;
		for(group = 1; group < groups; group++) {
			if(!group_has_super(group)) continue;
			if(backup_index == ADDR_PER_BLOCK)
				error_msg_and_die("too many GDT backups for the resize inode");
			backups[backup_index++] = primary + group * fs->sb->s_blocks_per_group;
			allocated_blocks++;
		}
		put_blkmap(bmi);
	}
	put_blkmap(dmi);

	node = get_nod(fs, EXT2_RESIZE_INO, &ni);
	node->i_mode = FM_IFREG | 0600;
	node->i_links_count = 1;
	node->i_block[EXT2_DIND_BLOCK] = indirect;
	node->i_blocks = allocated_blocks * INOBLK;
	/* The sparse inode covers the entire double-indirect address range. */
	size = ((unsigned long long)ADDR_PER_BLOCK * ADDR_PER_BLOCK +
		ADDR_PER_BLOCK + EXT2_IND_BLOCK) * BLOCKSIZE;
	node->i_size = size;
	node->i_dir_acl = size >> 32;
	if(size > 0x7fffffffU)
		fs->sb->s_feature_ro_compat |= EXT2_FEATURE_RO_COMPAT_LARGE_FILE;
	set_inode_times(fs, node, timestamp, timestamp);
	put_nod(ni);
	fs->sb->s_feature_compat |= EXT2_FEATURE_COMPAT_RESIZE_INODE;
}

struct fs_geometry {
	uint32 groups, blocks_per_group, inodes_per_group;
	uint32 gdt_blocks, inode_table_blocks, free_blocks;
};

/* Test a group size without allocating or writing an image. All intermediate
 * arithmetic is wide; narrowing happens only after the bitmap bounds checks. */
static int
try_geometry(uint32 blocks, uint32 inodes, uint32 bpg, uint32 reserved_gdt,
	     struct fs_geometry *geometry)
{
	unsigned long long first = BLOCKSIZE == 1024;
	unsigned long long groups = (blocks - first + bpg - 1) / bpg;
	unsigned long long ipg = (inodes + groups - 1) / groups;
	unsigned long long gdt, table, overhead, last;
	uint32 group;

	/* Inode bitmap lengths are whole bytes, even with four 256-byte
	 * records per 1 KiB block. Also retain whole inode-table blocks. */
	{
		unsigned alignment = MAX(8, BLOCKSIZE / creation_inode_size());
		ipg = (ipg + alignment - 1) / alignment * alignment;
	}
	if(ipg < 16) ipg = 16;
	if(ipg > 8 * BLOCKSIZE || ipg * groups > UINT32_MAX)
		return 0;
	gdt = (groups * sizeof(groupdescriptor) + BLOCKSIZE - 1) / BLOCKSIZE;
	table = ipg * creation_inode_size() / BLOCKSIZE;
	overhead = 2 + table + 1 + gdt + reserved_gdt;
	if(overhead > bpg)
		return 0;
	last = blocks - first - (groups - 1) * bpg;
	if(last < 2 + table + (group_has_super(groups - 1) ? 1 + gdt + reserved_gdt : 0))
		return 0;
	overhead = first + groups * (2 + table);
	for(group = 0; group < groups; group++)
		if(group_has_super(group)) overhead += 1 + gdt + reserved_gdt;
	if(overhead >= blocks)
		return 0;
	geometry->groups = groups;
	geometry->blocks_per_group = bpg;
	geometry->inodes_per_group = ipg;
	geometry->gdt_blocks = gdt;
	geometry->inode_table_blocks = table;
	geometry->free_blocks = blocks - overhead;
	return 1;
}

static struct fs_geometry
calculate_geometry(uint32 blocks, uint32 inodes, uint32 reserved_gdt)
{
	struct fs_geometry geometry;
	unsigned long long usable = blocks - (BLOCKSIZE == 1024);
	unsigned long long groups = (usable + BLOCKS_PER_GROUP - 1) / BLOCKS_PER_GROUP;
	unsigned long long inode_groups = ((unsigned long long)inodes + INODES_PER_GROUP - 1) / INODES_PER_GROUP;
	uint32 preferred, distance, capacity = 8 * BLOCKSIZE;

	if(groups < inode_groups) groups = inode_groups;
	preferred = ((usable + groups - 1) / groups + 7) / 8 * 8;
	/* Keep established layouts when they fit. Nearby sizes can avoid a short
	 * last group; recompute every dependent value for each candidate. */
	if(try_geometry(blocks, inodes, preferred, reserved_gdt, &geometry))
		return geometry;
	for(distance = 8; distance < capacity; distance += 8) {
		if(preferred + distance <= capacity &&
		   try_geometry(blocks, inodes, preferred + distance, reserved_gdt, &geometry))
			return geometry;
		if(distance < preferred &&
		   try_geometry(blocks, inodes, preferred - distance, reserved_gdt, &geometry))
			return geometry;
	}
	error_msg_and_die("too much metadata: use fewer inodes or more blocks");
	return geometry; /* error_msg_and_die does not return. */
}

// initialize an empty filesystem
static filesystem *
init_fs(int nbblocks, int nbinodes, int nbresrvd, int holes,
	long long fs_timestamp, uint32 creator_os, int swapit, char *fname, uint32 resize_blocks)
{
	uint32 i;
	filesystem *fs;
	dirwalker dw;
	uint32 nod, first_block;
	uint32 nbgroups,nbinodes_per_group,free_blocks,
		nbblocks_per_group;
	uint32 gdsz,itblsz;
	uint32 j;
	uint8 *bbm,*ibm;
	inode *itab0;
	blk_info *bi;
	nod_info *ni;
	groupdescriptor *gd;
	gd_info *gi;
	inode_pos ipos;
	struct fs_geometry geometry;
	
	if(nbresrvd < 0)
		error_msg_and_die("reserved blocks value is invalid. Note: options have changed, see --help or the man page.");
	if(nbinodes < EXT2_FIRST_INO - 1 + (nbresrvd ? 1 : 0))
		error_msg_and_die("too few inodes. Note: options have changed, see --help or the man page.");
	if(nbblocks < 8)
		error_msg_and_die("too few blocks. Note: options have changed, see --help or the man page.");

	/* On filesystems with 1k block size, the bootloader area uses a full
	 * block. For 2048 and up, the superblock can be fitted into block 0.
	 */
	first_block = (BLOCKSIZE == 1024);

	geometry = calculate_geometry(nbblocks, nbinodes, resize_blocks);
	nbgroups = geometry.groups;
	nbblocks_per_group = geometry.blocks_per_group;
	nbinodes_per_group = geometry.inodes_per_group;
	gdsz = geometry.gdt_blocks;
	itblsz = geometry.inode_table_blocks;
	free_blocks = geometry.free_blocks;

	fs = alloc_fs(swapit, fname, nbblocks, NULL);
	fs->timestamp = fs_timestamp;
	fs->sb = calloc(1, SUPERBLOCK_SIZE);
	if (!fs->sb)
		error_msg_and_die("error allocating header memory");

	// allocation hint arrays for O(1) amortized block/inode allocation
	fs->blk_alloc_hint = calloc(nbgroups, sizeof(uint32));
	fs->ino_alloc_hint = calloc(nbgroups, sizeof(uint32));
	if (!fs->blk_alloc_hint || !fs->ino_alloc_hint)
		error_msg_and_die("error allocating allocation hint arrays");

	// create the superblock for an empty filesystem
	fs->sb->s_inodes_count = nbinodes_per_group * nbgroups;
	fs->sb->s_blocks_count = nbblocks;
	fs->sb->s_r_blocks_count = nbresrvd;
	fs->sb->s_free_blocks_count = free_blocks;
	fs->sb->s_free_inodes_count = fs->sb->s_inodes_count - EXT2_FIRST_INO + 1;
	fs->sb->s_first_data_block = first_block;
	fs->sb->s_log_block_size = BLOCKSIZE >> 11;
	fs->sb->s_log_frag_size = BLOCKSIZE >> 11;
	fs->sb->s_blocks_per_group = nbblocks_per_group;
	fs->sb->s_frags_per_group = nbblocks_per_group;
	fs->sb->s_inodes_per_group = nbinodes_per_group;
	fs->sb->s_wtime = fs_timestamp;
	fs->sb->s_magic = EXT2_MAGIC_NUMBER;
	fs->sb->s_lastcheck = fs_timestamp;
	if(ext4_profile) {
		/* ext4 superblock high timestamp bytes, kernel super.html offsets. */
		uint8 *raw = (uint8 *)fs->sb;
		if(fs_timestamp < 0 || fs_timestamp > EXT4_TIME_MAX)
			error_msg_and_die("filesystem timestamp outside supported ext4 range");
		fs->sb->s_mkfs_time = fs_timestamp;
		raw[0x274] = (unsigned long long)fs_timestamp >> 32; /* wtime_hi */
		raw[0x276] = (unsigned long long)fs_timestamp >> 32; /* mkfs_time_hi */
		raw[0x277] = (unsigned long long)fs_timestamp >> 32; /* lastcheck_hi */
	}
	fs->sb->s_creator_os = creator_os;
	memcpy(fs->sb->s_uuid, creation_uuid, sizeof(creation_uuid));

	// set rev1 fields for sparse_super support
	fs->sb->s_rev_level = 1;
	fs->sb->s_first_ino = EXT2_GOOD_OLD_FIRST_INO;
	fs->sb->s_inode_size = creation_inode_size();
	fs->sb->s_feature_ro_compat = EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER;
	if(ext4_profile) {
		fs->sb->s_feature_ro_compat |= EXT4_FEATURE_RO_COMPAT_EXTRA_ISIZE | EXT4_FEATURE_RO_COMPAT_METADATA_CSUM;
		ext_put16((uint8 *)fs->sb + 0x15c, sizeof(inode_extra));
		ext_put16((uint8 *)fs->sb + 0x15e, sizeof(inode_extra));
		((uint8 *)fs->sb)[0x175] = 1; /* CRC32c */
	}
	fs->sb->s_reserved_gdt_blocks = resize_blocks;

	set_file_size(fs);

	// set up groupdescriptors
	for(i = 0; i < nbgroups; i++)
	{
		uint32 group_start = first_block + i * nbblocks_per_group;
		uint32 has_super = group_has_super(i);
		uint32 grp_overhead = 2 /*bbm,ibm*/ + itblsz;
		uint32 bbmpos, ibmpos, itblpos;
		uint32 free_blocks_per_group;

		if(has_super)
		{
			bbmpos = group_start + 1 + gdsz + resize_blocks;
			grp_overhead += 1 + gdsz + resize_blocks;
		}
		else
			bbmpos = group_start;
		ibmpos = bbmpos + 1;
		itblpos = ibmpos + 1;
		free_blocks_per_group = nbblocks_per_group - grp_overhead;

		gd = get_gd(fs, i, &gi);

		if(free_blocks > free_blocks_per_group) {
			gd->bg_free_blocks_count = free_blocks_per_group;
			free_blocks -= free_blocks_per_group;
		} else {
			gd->bg_free_blocks_count = free_blocks;
			free_blocks = 0; // this is the last block group
		}
		if(i)
			gd->bg_free_inodes_count = nbinodes_per_group;
		else
			gd->bg_free_inodes_count = nbinodes_per_group -
							EXT2_FIRST_INO + 2;
		gd->bg_used_dirs_count = 0;
		gd->bg_block_bitmap = bbmpos;
		gd->bg_inode_bitmap = ibmpos;
		gd->bg_inode_table = itblpos;
		put_gd(gi);
	}

	/* Mark non-filesystem blocks and inodes as allocated */
	/* Mark system blocks and inodes as allocated         */
	for(i = 0; i<nbgroups;i++) {
		uint32 grp_overhead = 2 + itblsz;
		if(group_has_super(i))
			grp_overhead += 1 + gdsz + resize_blocks;

		/* Block bitmap */
		gd = get_gd(fs, i, &gi);
		bbm = GRP_GET_GROUP_BBM(fs, gd, &bi);
		//non-filesystem blocks
		for(j = gd->bg_free_blocks_count
		        + grp_overhead + 1; j <= BLOCKSIZE * 8; j++)
			allocate(bbm, j, NULL, BLOCKSIZE * 8);
		//system blocks
		for(j = 1; j <= grp_overhead; j++)
			allocate(bbm, j, NULL, BLOCKSIZE * 8);
		GRP_PUT_GROUP_BBM(bi);

		/* Inode bitmap */
		ibm = GRP_GET_GROUP_IBM(fs, gd, &bi);
		//non-filesystem inodes
		for(j = fs->sb->s_inodes_per_group+1; j <= BLOCKSIZE * 8; j++)
			allocate(ibm, j, NULL, BLOCKSIZE * 8);

		//system inodes
		if(i == 0)
			for(j = 1; j < EXT2_FIRST_INO; j++)
				allocate(ibm, j, NULL, BLOCKSIZE * 8);
		GRP_PUT_GROUP_IBM(bi);
		put_gd(gi);
	}

	/* Reserved records are allocated in the bitmap too. Initialize their
	 * complete chosen stride, including the extra-size policy. */
	if(ext4_profile) {
		for(nod = 1; nod < EXT2_FIRST_INO; nod++) {
			inode *node = get_nod(fs, nod, &ni);
			init_inode_record(fs, node);
			put_nod(ni);
		}
	}

	// make root inode and directory
	/* We have groups now. Add the root filesystem in group 0 */
	/* Also increment the directory count for group 0 */
	gd = get_gd(fs, 0, &gi);
	gd->bg_free_inodes_count--;
	gd->bg_used_dirs_count = 1;
	put_gd(gi);
	itab0 = get_nod(fs, EXT2_ROOT_INO, &ni);
	itab0->i_mode = FM_IFDIR | FM_IRWXU | FM_IRGRP | FM_IROTH | FM_IXGRP | FM_IXOTH;
	if(ext4_profile) {
		fs->sb->s_feature_incompat |= EXT4_FEATURE_INCOMPAT_EXTENTS | EXT2_FEATURE_INCOMPAT_FILETYPE;
		ext_init_inode(itab0);
	}
	set_inode_owner(itab0, 0, 0);
	set_inode_times(fs, itab0, fs_timestamp, fs_timestamp);
	itab0->i_size = 0;
	itab0->i_links_count = 2;
	put_nod(ni);

	new_dir(fs, EXT2_ROOT_INO, ".", 1, &dw);
	shrink_dir(&dw, EXT2_ROOT_INO, "..", 2);
	next_dir(&dw); // Force the data into the buffer
	inode_pos_init(fs, &ipos, EXT2_ROOT_INO, INODE_POS_EXTEND, NULL);
	extend_inode_blk(fs, &ipos, dir_data(&dw), 1);
	ipos.inod->i_size = BLOCKSIZE;
	inode_pos_finish(fs, &ipos);
	put_dir(&dw);

	// make lost+found directory
	if(fs->sb->s_r_blocks_count)
	{
		inode *node;
		uint8 *b;

		nod = mkdir_fs(fs, EXT2_ROOT_INO, "lost+found", FM_IRWXU,
			       0, 0, fs_timestamp, fs_timestamp);
		b = get_workblk();
		init_empty_directory_block(fs, b);
		inode_pos_init(fs, &ipos, nod, INODE_POS_EXTEND, NULL);
		// It is always 16 blocks to start out with
		for(i = 1; i < 16; i++)
			extend_inode_blk(fs, &ipos, b, 1);
		inode_pos_finish(fs, &ipos);
		free_workblk(b);
		node = get_nod(fs, nod, &ni);
		node->i_size = 16 * BLOCKSIZE;
		put_nod(ni);
	}

	// administrative info
	fs->sb->s_state = 1;
	fs->sb->s_max_mnt_count = 20;

	// options for me
	fs->holes = holes;
	if(resize_blocks)
		create_resize_inode(fs, fs_timestamp);
	
	return fs;
}

// loads a filesystem from disk
static filesystem *
load_fs(FILE *fh, int swapit, char *fname)
{
	off_t fssize;
	filesystem *fs;
	superblock sb;

	if((fseek(fh, 0, SEEK_END) < 0) || ((fssize = ftello(fh)) == -1))
		perror_msg_and_die("input filesystem image");
	if(fseek(fh, SUPERBLOCK_OFFSET, SEEK_SET) ||
	   fread(&sb, SUPERBLOCK_SIZE, 1, fh) != 1)
		error_msg_and_die("cannot read starting image superblock");
	if(swapit) swap_sb(&sb);
	if(sb.s_magic != EXT2_MAGIC_NUMBER || sb.s_log_block_size > 2)
		error_msg_and_die("not a supported ext2 filesystem");
	if(sb.s_feature_incompat & EXT4_FEATURE_INCOMPAT_EXTENTS)
		error_msg_and_die("ext4 starting images are not supported");
	/* The starting image, not the command-line default, defines its layout. */
	blocksize = 1024U << sb.s_log_block_size;
	rewind(fh);
	if ((fssize % BLOCKSIZE) != 0)
		error_msg_and_die("Input file not a multiple of block size");
	fssize /= BLOCKSIZE;
	if(fssize < 16) // totally arbitrary
		error_msg_and_die("too small filesystem");
	fs = alloc_fs(swapit, fname, fssize, fh);

	/* Keep a host-endian copy of the validated superblock. */
	fs->sb = malloc(SUPERBLOCK_SIZE);
	if (!fs->sb)
		error_msg_and_die("error allocating header memory");
	memcpy(fs->sb, &sb, SUPERBLOCK_SIZE);

	if((fs->sb->s_rev_level > 1) || (fs->sb->s_magic != EXT2_MAGIC_NUMBER))
		error_msg_and_die("not a suitable ext2 filesystem");
	if (fs->sb->s_rev_level > 0) {
		if (fs->sb->s_first_ino != EXT2_GOOD_OLD_FIRST_INO)
			error_msg_and_die("First inode incompatible");
		if (fs->sb->s_inode_size != EXT2_GOOD_OLD_INODE_SIZE)
			error_msg_and_die("inode size incompatible");
		if (fs->sb->s_feature_compat
		    & ~(EXT2_FEATURE_COMPAT_EXT_ATTR | EXT3_FEATURE_COMPAT_HAS_JOURNAL |
			EXT2_FEATURE_COMPAT_RESIZE_INODE))
			error_msg_and_die("Unsupported compat features");
		if (fs->sb->s_feature_incompat & ~EXT2_FEATURE_INCOMPAT_FILETYPE)
			error_msg_and_die("Unsupported incompat features");
		if (fs->sb->s_feature_ro_compat
		    & ~(EXT2_FEATURE_RO_COMPAT_LARGE_FILE
			| EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER))
			error_msg_and_die("Unsupported ro compat features");
	}

	/* Validate geometry so later block/inode lookups cannot divide by
	 * zero, allocate absurd hint arrays, or read past the input file. */
	if (fs->sb->s_blocks_per_group == 0 ||
	    fs->sb->s_blocks_per_group > 8 * BLOCKSIZE)
		error_msg_and_die("invalid blocks per group in starting image");
	if (fs->sb->s_inodes_per_group == 0 ||
	    fs->sb->s_inodes_per_group > 8 * BLOCKSIZE)
		error_msg_and_die("invalid inodes per group in starting image");
	if (fs->sb->s_first_data_block != (BLOCKSIZE == 1024) ||
	    fs->sb->s_blocks_count <= fs->sb->s_first_data_block)
		error_msg_and_die("invalid block count in starting image");
	if ((unsigned long long)fs->sb->s_blocks_count > (unsigned long long)fssize)
		error_msg_and_die("starting image smaller than its block count");
	if (fs->sb->s_inodes_count == 0 ||
	    GRP_GROUP_OF_INODE(fs, fs->sb->s_inodes_count) >= GRP_NBGROUPS(fs))
		error_msg_and_die("invalid inode count in starting image");

	set_file_size(fs);

	// allocation hint arrays for O(1) amortized block/inode allocation
	{
		uint32 nbgroups = GRP_NBGROUPS(fs);
		uint32 group, table_blocks = (fs->sb->s_inodes_per_group + INODES_PER_BLOCK(fs) - 1) / INODES_PER_BLOCK(fs);
		uint32 gdt_blocks = (nbgroups - 1) / GDS_PER_BLOCK + 1;
		if(gdt_blocks > fs->sb->s_blocks_count - GDS_START)
			error_msg_and_die("group descriptor table exceeds starting image");
		for(group = 0; group < nbgroups; group++) {
			gd_info *gi;
			groupdescriptor *gd = get_gd(fs, group, &gi);
			uint32 first = fs->sb->s_first_data_block + group * fs->sb->s_blocks_per_group;
			uint32 end = first + group_block_count(fs, group);
			uint32 table = gd->bg_inode_table;
			if(gd->bg_block_bitmap < first || gd->bg_block_bitmap >= end ||
			   gd->bg_inode_bitmap < first || gd->bg_inode_bitmap >= end ||
			   table < first || table >= end || table_blocks > end - table)
				error_msg_and_die("metadata out of range in group %u", group);
			if(gd->bg_block_bitmap == gd->bg_inode_bitmap ||
			   (gd->bg_block_bitmap >= table && gd->bg_block_bitmap - table < table_blocks) ||
			   (gd->bg_inode_bitmap >= table && gd->bg_inode_bitmap - table < table_blocks))
				error_msg_and_die("overlapping metadata in group %u", group);
			if((!(fs->sb->s_feature_ro_compat & EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER) ||
			    group_has_super(group)) &&
			   (1ULL + gdt_blocks + fs->sb->s_reserved_gdt_blocks > end - first))
				error_msg_and_die("superblock backup exceeds group %u", group);
			put_gd(gi);
		}
		fs->blk_alloc_hint = calloc(nbgroups, sizeof(uint32));
		fs->ino_alloc_hint = calloc(nbgroups, sizeof(uint32));
		if (!fs->blk_alloc_hint || !fs->ino_alloc_hint)
			error_msg_and_die("error allocating allocation hint arrays");
	}

	return fs;
}

static void
free_fs(filesystem *fs)
{
	free(fs->hdlinks.hdl);
	free(fs->blk_alloc_hint);
	free(fs->ino_alloc_hint);
	fclose(fs->f);
	free(fs->sb);
	free(fs);
}

// just walk through blocks list
static void
flist_blocks(filesystem *fs, uint32 nod, FILE *fh)
{
	blockwalker bw;
	uint32 bk;
	init_bw(&bw);
	while((bk = walk_bw(fs, nod, &bw, 0, 0)) != WALK_END)
		fprintf(fh, " %u", bk);
	fprintf(fh, "\n");
}

// walk through blocks list
static void
list_blocks(filesystem *fs, uint32 nod)
{
	uint32 bn = 0;
	blockwalker bw;
	uint32 bk;
	init_bw(&bw);
	printf("blocks in inode %u:", nod);
	while((bk = walk_bw(fs, nod, &bw, 0, 0)) != WALK_END)
		printf(" %u", bk), bn++;
	printf("\n%u blocks (%llu bytes)\n", bn, (unsigned long long)bn * BLOCKSIZE);
}

// saves blocks to FILE*
static void
write_blocks(filesystem *fs, uint32 nod, FILE* f)
{
	blockwalker bw;
	uint32 bk;
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);
	uint32 fsize = node->i_size;
	blk_info *bi;
	block zero = get_workblk();

	init_bw(&bw);
	while((bk = walk_bw(fs, nod, &bw, 0, 0)) != WALK_END)
	{
		uint32 bytes = MIN(fsize, BLOCKSIZE);
		if(!bytes)
			error_msg_and_die("wrong size while saving inode %u", nod);
		if(fwrite(bk ? get_blk(fs, bk, &bi) : zero, bytes, 1, f) != 1)
			error_msg_and_die("error while saving inode %u", nod);
		if(bk) put_blk(bi);
		fsize -= bytes;
	}
	free_workblk(zero);
	put_nod(ni);
}


// print block/char device minor and major
static void
print_dev(filesystem *fs, uint32 nod)
{
	int minor, major;
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);
	if (fs->swapit) {
		minor = ((uint8*)node->i_block)[3];
		major = ((uint8*)node->i_block)[2];
	} else {
		minor = ((uint8*)node->i_block)[0];
		major = ((uint8*)node->i_block)[1];
	}
	put_nod(ni);
	printf("major: %d, minor: %d\n", major, minor);
}

// print an inode as a directory
static void
print_dir(filesystem *fs, uint32 nod)
{
	blockwalker bw;
	uint32 bk;
	init_bw(&bw);
	printf("directory for inode %u:\n", nod);
	while((bk = walk_bw(fs, nod, &bw, 0, 0)) != WALK_END)
	{
		directory *d;
		dirwalker dw;
		for (d = get_dir(fs, bk, &dw); d; d = next_dir(&dw))
			if(d->d_inode)
			{
				printf("entry '");
				fwrite(dir_name(&dw), 1, d->d_name_len, stdout);
				printf("' (inode %u): rec_len: %u (name_len: %u)\n", d->d_inode, d->d_rec_len, d->d_name_len);
			}
		put_dir(&dw);
	}
}

// print a symbolic link
static void
print_link(filesystem *fs, uint32 nod)
{
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);

	if (node->i_blocks == (node->i_file_acl ? INOBLK : 0)) {
		uint32 target[EXT2_TIND_BLOCK + 1];
		if(node->i_size > sizeof(target))
			error_msg_and_die("inline symlink too large in inode %u", nod);
		printf("links to '");
		if (fs->swapit) {
			swab32_into(target, (uint8*)node->i_block, EXT2_TIND_BLOCK + 1);
			fwrite(target, 1, node->i_size, stdout);
		} else {
			fwrite(node->i_block, 1, node->i_size, stdout);
		}
		printf("'\n");
	} else {
		printf("links to '");
		write_blocks(fs, nod, stdout);
		printf("'\n");
	}
	put_nod(ni);
}

// make a ls-like printout of permissions
static void
make_perms(uint32 mode, char perms[11])
{
	strcpy(perms, "----------");
	if(mode & FM_IRUSR)
		perms[1] = 'r';
	if(mode & FM_IWUSR)
		perms[2] = 'w';
	if(mode & FM_IXUSR)
		perms[3] = 'x';
	if(mode & FM_IRGRP)
		perms[4] = 'r';
	if(mode & FM_IWGRP)
		perms[5] = 'w';
	if(mode & FM_IXGRP)
		perms[6] = 'x';
	if(mode & FM_IROTH)
		perms[7] = 'r';
	if(mode & FM_IWOTH)
		perms[8] = 'w';
	if(mode & FM_IXOTH)
		perms[9] = 'x';
	if(mode & FM_ISUID)
		perms[3] = 's';
	if(mode & FM_ISGID)
		perms[6] = 's';
	if(mode & FM_ISVTX)
		perms[9] = 't';
	switch(mode & FM_IFMT)
	{
		case 0:
			*perms = '0';
			break;
		case FM_IFSOCK:
			*perms = 's';
			break;
		case FM_IFLNK:
			*perms = 'l';
			break;
		case FM_IFREG:
			*perms = '-';
			break;
		case FM_IFBLK:
			*perms = 'b';
			break;
		case FM_IFDIR:
			*perms = 'd';
			break;
		case FM_IFCHR:
			*perms = 'c';
			break;
		case FM_IFIFO:
			*perms = 'p';
			break;
		default:
			*perms = '?';
	}
}

// print an inode
static void
print_inode(filesystem *fs, uint32 nod)
{
	char *s;
	char perms[11];
	nod_info *ni;
	inode *node = get_nod(fs, nod, &ni);
	blk_info *bi;
	gd_info *gi;

	if(!node->i_mode)
		goto out;
	switch(nod)
	{
		case EXT2_BAD_INO:
			s = "bad blocks";
			break;
		case EXT2_ROOT_INO:
			s = "root";
			break;
		case EXT2_ACL_IDX_INO:
		case EXT2_ACL_DATA_INO:
			s = "ACL";
			break;
		case EXT2_BOOT_LOADER_INO:
			s = "boot loader";
			break;
		case EXT2_UNDEL_DIR_INO:
			s = "undelete directory";
			break;
		case EXT2_RESIZE_INO:
			s = "resize inode";
			break;
		case EXT3_JOURNAL_INO:
			s = "journal";
			break;
		default:
			s = (nod >= EXT2_FIRST_INO) ? "normal" : "unknown reserved"; 
	}
	printf("inode %u (%s, %u links): ", nod, s, node->i_links_count);
	if(!allocated(GRP_GET_INODE_BITMAP(fs,nod,&bi,&gi), GRP_IBM_OFFSET(fs,nod)))
	{
		GRP_PUT_INODE_BITMAP(bi,gi);
		printf("unallocated\n");
		goto out;
	}
	GRP_PUT_INODE_BITMAP(bi,gi);
	make_perms(node->i_mode, perms);
	printf("%s,  size: %u byte%s (%u block%s)\n", perms,
	       plural(node->i_size), plural(node->i_blocks / INOBLK));
	if(nod == EXT2_RESIZE_INO && (fs->sb->s_feature_compat & EXT2_FEATURE_COMPAT_RESIZE_INODE)) {
		printf("reserves %u GDT blocks per superblock group\n", fs->sb->s_reserved_gdt_blocks);
		goto out;
	}
	switch(node->i_mode & FM_IFMT)
	{
		case FM_IFSOCK:
			list_blocks(fs, nod);
			break;
		case FM_IFLNK:
			print_link(fs, nod);
			break;
		case FM_IFREG:
			list_blocks(fs, nod);
			break;
		case FM_IFBLK:
			print_dev(fs, nod);
			break;
		case FM_IFDIR:
			list_blocks(fs, nod);
			print_dir(fs, nod);
			break;
		case FM_IFCHR:
			print_dev(fs, nod);
			break;
		case FM_IFIFO:
			list_blocks(fs, nod);
			break;
		default:
			list_blocks(fs, nod);
	}
	printf("Done with inode %u\n",nod);
out:
	put_nod(ni);
}

// describes various fields in a filesystem
static void
print_fs(filesystem *fs)
{
	uint32 i, j;
	blk_info *bi;
	groupdescriptor *gd;
	gd_info *gi;
	uint8 *ibm;

	printf("%u blocks (%u free, %u reserved), first data block: %u\n",
	       fs->sb->s_blocks_count, fs->sb->s_free_blocks_count,
	       fs->sb->s_r_blocks_count, fs->sb->s_first_data_block);
	printf("%u inodes (%u free)\n", fs->sb->s_inodes_count,
	       fs->sb->s_free_inodes_count);
	printf("block size = %u, frag size = %u\n",
	       fs->sb->s_log_block_size ? (fs->sb->s_log_block_size << 11) : 1024,
	       fs->sb->s_log_frag_size ? (fs->sb->s_log_frag_size << 11) : 1024);
	printf("number of groups: %u\n",GRP_NBGROUPS(fs));
	printf("%u blocks per group,%u frags per group,%u inodes per group\n",
	     fs->sb->s_blocks_per_group, fs->sb->s_frags_per_group,
	     fs->sb->s_inodes_per_group);
	printf("Size of inode table: %d blocks\n",
		(int)(fs->sb->s_inodes_per_group * inode_record_size(fs) / BLOCKSIZE));
	for (i = 0; i < GRP_NBGROUPS(fs); i++) {
		printf("Group No: %u\n", i+1);
		gd = get_gd(fs, i, &gi);
		printf("block bitmap: block %u,inode bitmap: block %u, inode table: block %u\n",
		     gd->bg_block_bitmap,
		     gd->bg_inode_bitmap,
		     gd->bg_inode_table);
		printf("block bitmap allocation:\n");
		print_bm(GRP_GET_GROUP_BBM(fs, gd, &bi),fs->sb->s_blocks_per_group);
		GRP_PUT_GROUP_BBM(bi);
		printf("inode bitmap allocation:\n");
		ibm = GRP_GET_GROUP_IBM(fs, gd, &bi);
		print_bm(ibm, fs->sb->s_inodes_per_group);
		for (j = 1; j <= group_inode_count(fs, i); j++)
			if (allocated(ibm, j))
				print_inode(fs, i * fs->sb->s_inodes_per_group + j);
		GRP_PUT_GROUP_IBM(bi);
		put_gd(gi);
	}
}

static void
flush_fs_caches(filesystem *fs)
{
	if (cache_flush(&fs->inodes))
		error_msg_and_die("entry mismatch on inode cache flush");
	if (cache_flush(&fs->blkmaps))
		error_msg_and_die("entry mismatch on blockmap cache flush");
	if (cache_flush(&fs->gds))
		error_msg_and_die("entry mismatch on gd cache flush");
	if (cache_flush(&fs->blks))
		error_msg_and_die("entry mismatch on block cache flush");
}

/* Finalization owns disk bytes exclusively after the caches are emptied.
 * Do not use get_nod/get_gd/get_blk here: later eviction of such a view could
 * overwrite a completed checksum. No allocation or metadata mutation follows. */
static void
read_metadata(filesystem *fs, off_t offset, uint8 *buffer, size_t length)
{
	if(fseeko(fs->f, offset, SEEK_SET) || fread(buffer, length, 1, fs->f) != 1)
		perror_msg_and_die("reading final metadata");
}

static void
write_metadata(filesystem *fs, off_t offset, const uint8 *buffer, size_t length)
{
	if(fseeko(fs->f, offset, SEEK_SET) || fwrite(buffer, length, 1, fs->f) != 1)
		perror_msg_and_die("writing final metadata");
}

static void
checksum_directory(filesystem *fs, uint32 physical, uint32 seed)
{
	block buffer = get_workblk();
	unsigned tail = BLOCKSIZE - EXT4_DIR_TAIL_SIZE;
	read_metadata(fs, (off_t)physical * BLOCKSIZE, buffer, BLOCKSIZE);
	if(ext_get32(buffer + tail) || ext_get16(buffer + tail + 4) != EXT4_DIR_TAIL_SIZE ||
	   buffer[tail + 6] || buffer[tail + 7] != EXT4_FT_DIR_CSUM)
		error_msg_and_die("missing directory checksum tail in block %u", physical);
	ext_put32(buffer + tail + 8, crc32c(seed, buffer, tail));
	write_metadata(fs, (off_t)physical * BLOCKSIZE, buffer, BLOCKSIZE);
	free_workblk(buffer);
}

static void
checksum_extents(filesystem *fs, const uint8 *root, uint32 seed, int directory_data)
{
	unsigned i, entries = ext_get16(root + 2), depth = ext_get16(root + 6);
	ext_check(root);
	for(i = 0; i < entries; i++) {
		const uint8 *entry = root + 12 * (i + 1);
		if(depth) {
			uint32 physical = ext_get32(entry + 4);
			block child = get_workblk();
			unsigned tail;
			read_metadata(fs, (off_t)physical * BLOCKSIZE, child, BLOCKSIZE);
			checksum_extents(fs, child, seed, directory_data);
			tail = 12 + ext_get16(child + 4) * 12;
			if(tail > BLOCKSIZE - sizeof(uint32))
				error_msg_and_die("extent checksum tail outside block %u", physical);
			ext_put32(child + tail, crc32c(seed, child, tail));
			write_metadata(fs, (off_t)physical * BLOCKSIZE, child, BLOCKSIZE);
			free_workblk(child);
		} else if(directory_data) {
			unsigned j, length = ext_get16(entry + 4);
			uint32 physical = ext_get32(entry + 8);
			for(j = 0; j < length; j++) checksum_directory(fs, physical + j, seed);
		}
	}
}

static void
checksum_xattr(filesystem *fs, uint32 physical, uint32 seed)
{
	block buffer = get_workblk();
	uint8 block_number[8] = {0};
	read_metadata(fs, (off_t)physical * BLOCKSIZE, buffer, BLOCKSIZE);
	if(ext_get32(buffer) != EXT2_XATTR_MAGIC)
		error_msg_and_die("invalid external attribute block %u", physical);
	ext_put32(block_number, physical);
	seed = crc32c(seed, block_number, sizeof(block_number));
	ext_put32(buffer + offsetof(struct ext2_xattr_header, h_checksum), 0);
	ext_put32(buffer + offsetof(struct ext2_xattr_header, h_checksum), crc32c(seed, buffer, BLOCKSIZE));
	write_metadata(fs, (off_t)physical * BLOCKSIZE, buffer, BLOCKSIZE);
	free_workblk(buffer);
}

static void
checksum_metadata(filesystem *fs)
{
	uint32 groups = GRP_NBGROUPS(fs), group;
	uint32 seed = crc32c(UINT32_MAX, fs->sb->s_uuid, sizeof(fs->sb->s_uuid));
	size_t gdt_size = rndup(groups * sizeof(groupdescriptor), BLOCKSIZE);
	uint8 *gdt = malloc(gdt_size);
	block bitmap = get_workblk(), record = get_workblk();
	unsigned stride = inode_record_size(fs);
	if(!gdt) error_msg_and_die("out of memory finalizing descriptors");
	read_metadata(fs, (off_t)GDS_START * BLOCKSIZE, gdt, gdt_size);
	for(group = 0; group < groups; group++) {
		uint8 *gd = gdt + group * sizeof(groupdescriptor);
		uint32 j, table = ext_get32(gd + 8);
		read_metadata(fs, (off_t)ext_get32(gd) * BLOCKSIZE, bitmap, BLOCKSIZE);
		ext_put16(gd + 0x18, crc32c(seed, bitmap, fs->sb->s_blocks_per_group / 8));
		read_metadata(fs, (off_t)ext_get32(gd + 4) * BLOCKSIZE, bitmap, BLOCKSIZE);
		ext_put16(gd + 0x1a, crc32c(seed, bitmap, fs->sb->s_inodes_per_group / 8));
		for(j = 0; j < group_inode_count(fs, group); j++) {
			uint32 number, inode_seed, checksum, acl;
			unsigned mode;
			off_t offset;
			if(!allocated(bitmap, j + 1)) continue;
			number = group * fs->sb->s_inodes_per_group + j + 1;
			offset = (off_t)table * BLOCKSIZE + (off_t)j * stride;
			read_metadata(fs, offset, record, stride);
			inode_seed = crc32c_le32(crc32c_le32(seed, number), ext_get32(record + 0x64));
			mode = ext_get16(record) & FM_IFMT;
			if(ext_get32(record + 0x20) & EXT4_EXTENTS_FL)
				checksum_extents(fs, record + 0x28, inode_seed, mode == FM_IFDIR);
			else if(mode == FM_IFDIR)
				error_msg_and_die("checksum finalization requires extent-mapped directories");
			acl = ext_get32(record + 0x68);
			if(acl) checksum_xattr(fs, acl, seed);
			ext_put16(record + EXT4_INODE_CHECKSUM_LO, 0);
			if(stride >= EXTRA_OFFSET(i_checksum_hi) + 2 && ext_get16(record + 0x80) >= 4)
				ext_put16(record + EXTRA_OFFSET(i_checksum_hi), 0);
			checksum = crc32c(inode_seed, record, stride);
			ext_put16(record + EXT4_INODE_CHECKSUM_LO, checksum);
			if(stride >= EXTRA_OFFSET(i_checksum_hi) + 2 && ext_get16(record + 0x80) >= 4)
				ext_put16(record + EXTRA_OFFSET(i_checksum_hi), checksum >> 16);
			write_metadata(fs, offset, record, stride);
		}
		/* Bitmap fields must be installed before the descriptor checksum. */
		ext_put16(gd + 0x1e, 0);
		ext_put16(gd + 0x1e, crc32c(crc32c_le32(seed, group), gd, sizeof(groupdescriptor)));
	}
	write_metadata(fs, (off_t)GDS_START * BLOCKSIZE, gdt, gdt_size);
	free_workblk(record);
	free_workblk(bitmap);
	free(gdt);
}

static void
write_superblock(filesystem *fs, off_t offset, uint32 group)
{
	superblock disk = *fs->sb;
	disk.s_block_group_nr = group;
	if(fs->swapit) swap_sb(&disk);
	if(fs->sb->s_feature_ro_compat & EXT4_FEATURE_RO_COMPAT_METADATA_CSUM)
		ext_put32((uint8 *)&disk + EXT4_SUPER_CHECKSUM, crc32c(UINT32_MAX, (uint8 *)&disk, EXT4_SUPER_CHECKSUM));
	write_metadata(fs, offset, (const uint8 *)&disk, sizeof(disk));
}

static void
finish_fs(filesystem *fs)
{
	uint32 i, nbgroups, gdsz;
	flush_fs_caches(fs);
	if(fs->sb->s_feature_ro_compat & EXT4_FEATURE_RO_COMPAT_METADATA_CSUM)
		checksum_metadata(fs);
	write_superblock(fs, SUPERBLOCK_OFFSET, 0);

	// write backup superblock+GDT copies for sparse_super groups
	if(fs->sb->s_feature_ro_compat & EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER)
	{
		uint32 blocks_per_group = fs->sb->s_blocks_per_group;
		uint32 first_block = fs->sb->s_first_data_block;
		uint8 *gdt_buf;

		nbgroups = GRP_NBGROUPS(fs);
		gdsz = rndup(nbgroups * sizeof(groupdescriptor), BLOCKSIZE) / BLOCKSIZE;

		// read the primary GDT from disk
		gdt_buf = malloc(gdsz * BLOCKSIZE);
		if(!gdt_buf)
			error_msg_and_die("finish_fs: out of memory");
		if(fseek(fs->f, GDS_START * BLOCKSIZE, SEEK_SET))
			perror_msg_and_die("fseek gdt read");
		if(fread(gdt_buf, BLOCKSIZE, gdsz, fs->f) != gdsz)
			perror_msg_and_die("fread gdt");

		for(i = 1; i < nbgroups; i++)
		{
			uint32 group_start;
			off_t sb_offset;

			if(!group_has_super(i))
				continue;

			group_start = first_block + i * blocks_per_group;
			sb_offset = (off_t)group_start * BLOCKSIZE;

			// write backup superblock with correct block_group_nr
			write_superblock(fs, sb_offset, i);

			// write backup GDT
			if(fseeko(fs->f, sb_offset + BLOCKSIZE, SEEK_SET))
				perror_msg_and_die("fseek backup gdt");
			if(fwrite(gdt_buf, BLOCKSIZE, gdsz, fs->f) != gdsz)
				perror_msg_and_die("write backup gdt");
		}
		free(gdt_buf);

	}
}

static void
populate_fs(filesystem *fs, struct fslayer *fslayers, int nlayers, int squash_uids, int squash_perms, int copy_xattrs, long long fs_timestamp, struct stats *stats)
{
	int i;
	for(i = 0; i < nlayers; i++)
	{
		struct stat st;
		FILE *fh;
		int pdir;
		char *pdest, *stats_base = NULL;
		uint32 nod = EXT2_ROOT_INO;
		if(stats) stats->path = "/";
		if((pdest = strrchr(fslayers[i].path, ':')))
		{
			*(pdest++) = 0;
			if(fs) {
				nod = find_path(fs, EXT2_ROOT_INO, pdest);
				if(!nod)
					nod = mkdirp_fs(fs, EXT2_ROOT_INO, pdest, fs_timestamp);
			} else if(stats) {
				/* Account for intermediate directories that
				   mkdirp_fs will create on the real pass */
				char *p = pdest;
				while(*p == '/') p++;
				while(*p) {
					char *end = strchr(p, '/');
					if(end) *end = 0;
					stats_entry(stats, pdest, 1);
					if(end) *end = '/';
					stats->ninodes++;
					p = strchr(p, '/');
					if(p) { while(*p == '/') p++; }
					else break;
				}
			}
		}
		/* do not compute stats when input is to be read from stdin */
		if (stats != NULL && strcmp(fslayers[i].path, "-") == 0) {
			if(pdest) *(pdest-1) = ':';
			continue;
		}
		if(stats) {
			stats_base = stats_path("/", pdest ? pdest : "/");
			stats->path = stats_base;
		}
		if (strcmp(fslayers[i].path, "-") != 0 &&
		    stat(fslayers[i].path, &st) < 0)
			perror_msg_and_die("%s", fslayers[i].path);
		switch(fslayers[i].type)
		{
			case FSLAYER_TABLE:
				if(strcmp(fslayers[i].path, "-") == 0)
					fh = stdin;
				else if((st.st_mode & S_IFMT) != S_IFREG)
					error_msg_and_die("%s should be a file", fslayers[i].path);
				else
					fh = xfopen(fslayers[i].path, "rb");
				if(fs)
					fprintf(stderr, "nodes fixup and creation from device table %s\n", fslayers[i].path);
				add2fs_from_file(fs, nod, fh, fs_timestamp, stats);
				if(strcmp(fslayers[i].path, "-") != 0)
					fclose(fh);
				break;
			case FSLAYER_DIR:
				if(strcmp(fslayers[i].path, "-") == 0)
					error_msg_and_die("cannot read a directory from stdin");
				if((st.st_mode & S_IFMT) != S_IFDIR)
					error_msg_and_die("%s should be a directory", fslayers[i].path);
				if(fs)
					fprintf(stderr, "copying from directory %s\n", fslayers[i].path);
				if((pdir = open(".", O_RDONLY)) < 0)
					perror_msg_and_die(".");
				if(chdir(fslayers[i].path) < 0)
					perror_msg_and_die("%s", fslayers[i].path);
				add2fs_from_dir(fs, nod, squash_uids, squash_perms, copy_xattrs, fs_timestamp, stats);
				if(fchdir(pdir) < 0)
					perror_msg_and_die("fchdir");
				if(close(pdir) < 0)
					perror_msg_and_die("close");
				break;
			case FSLAYER_TAR:
				if(strcmp(fslayers[i].path, "-") == 0)
					fh = stdin;
				else if((st.st_mode & S_IFMT) != S_IFREG)
					error_msg_and_die("%s should be a file", fslayers[i].path);
				else
					fh = xfopen(fslayers[i].path, "rb");
				if(fs)
					fprintf(stderr, "copying from tar archive %s\n", fslayers[i].path);
				add2fs_from_tarball(fs, nod, fh, squash_uids, squash_perms, copy_xattrs, fs_timestamp, stats);
				if(strcmp(fslayers[i].path, "-") != 0)
					fclose(fh);
				break;
		}
		if(pdest) *(pdest-1) = ':';
		free(stats_base);
	}
}

static void
showversion(void)
{
	printf("genext2fs " VERSION "\n");
}

static void
showhelp(void)
{
	fprintf(stderr, "Usage: %s [options] image\n"
	"Create an ext2 filesystem image from directories/files\n\n"
	"  -x, --starting-image <image>\n"
	"  -d, --root <directory>[:path]     Copy from a local directory into path (or root)\n"
	"  -D, --devtable <file>[:path]      Add or fixup nodes from a device table into path (or root)\n"
	"  -a, --tarball <file>[:path]       Copy from a tar archive into path (or root)\n"
	"  -B, --block-size <bytes>\n"
	"  -b, --size-in-blocks <blocks>\n"
	"  -r, --extra-blocks <blocks|N%%>    Add free space to an automatically sized image.\n"
	"  -i, --bytes-per-inode <bytes per inode>\n"
	"  -N, --number-of-inodes <number of inodes>\n"
	"  -L, --volume-label <string>\n"
	"  -m, --reserved-percentage <percentage of blocks to reserve>\n"
	"  -o, --creator-os <os>             'linux' (default), 'hurd', 'freebsd' or number.\n"
	"  -g, --block-map <path>            Generate a block map file for this path.\n"
	"  -e, --fill-value <value>          Fill unallocated blocks with value.\n"
	"  -z, --allow-holes                 Allow files with holes.\n"
	"  -f, --faketime                    Set filesystem timestamps to 0 (for testing).\n"
	"  -t, --timestamp <seconds>        Normalize imported timestamps to Unix seconds.\n"
	"  -q, --squash                      Same as \"-U -P\".\n"
	"  -U, --squash-uids                 Squash owners making all files be owned by root.\n"
	"  -u, --uid <uid>                  Override the owner of created or updated entries.\n"
	"  -G, --gid <gid>                  Override the group of created or updated entries.\n"
	"  -P, --squash-perms                Squash permissions on all files.\n"
	"  -X, --xattrs                      Copy extended attributes from source files.\n"
	"  -4, --ext4                        Create a new extent-based ext4 image.\n"
	"      --uuid <UUID>                 Set the UUID of a new filesystem.\n"
	"  -F, --filetype                    Store file types in directory entries.\n"
	"  -j, --journal                     Create an internal journal.\n"
	"  -J, --journal-blocks <blocks>     Set journal size (implies -j).\n"
	"  -R, --resize-reserve <blocks>     Reserve GDT blocks per superblock group for growth.\n"
	"  -h, --help\n"
	"  -V, --version\n"
	"  -v, --verbose\n\n"
	"Report bugs to https://github.com/bestouff/genext2fs/issues\n", app_name);
}

#define MAX_DOPT 128
#define MAX_GOPT 128

extern char* optarg;
extern int optind, opterr, optopt;

// parse the value for -o <os>
int
lookup_creator_os(const char *name)
{
        if (isdigit (*name))
                return atoi(name);
        else if (strcasecmp(name, "linux") == 0)
                return EXT2_OS_LINUX;
        else if (strcasecmp(name, "GNU") == 0 || strcasecmp(name, "hurd") == 0)
                return EXT2_OS_HURD;
        else if (strcasecmp(name, "freebsd") == 0)
                return EXT2_OS_FREEBSD;
        else if (strcasecmp(name, "lites") == 0)
                return EXT2_OS_LITES;
        else
                error_msg_and_die("unknown creator OS: %s", name);
        return EXT2_OS_LINUX;
}

static unsigned long long
parse_number(const char *value, const char *option, unsigned long long maximum)
{
	char *end;
	unsigned long long number;
	errno = 0;
	number = strtoull(value, &end, 10);
	if(!isdigit((unsigned char)value[0]) || *end || errno == ERANGE || number > maximum)
		error_msg_and_die("%s requires an integer from 0 to %llu", option, maximum);
	return number;
}

static void
parse_uuid(const char *text, uint8 uuid[16])
{
	unsigned i, digit = 0;
	if(strlen(text) != 36)
		error_msg_and_die("--uuid requires 8-4-4-4-12 hexadecimal digits");
	memset(uuid, 0, 16);
	for(i = 0; i < 36; i++) {
		unsigned value;
		if(i == 8 || i == 13 || i == 18 || i == 23) {
			if(text[i] == '-') continue;
			error_msg_and_die("--uuid requires 8-4-4-4-12 hexadecimal digits");
		}
		if(text[i] >= '0' && text[i] <= '9') value = text[i] - '0';
		else if(text[i] >= 'a' && text[i] <= 'f') value = text[i] - 'a' + 10;
		else if(text[i] >= 'A' && text[i] <= 'F') value = text[i] - 'A' + 10;
		else error_msg_and_die("--uuid requires hexadecimal digits");
		uuid[digit / 2] |= value << (digit % 2 ? 0 : 4);
		digit++;
	}
}

static int
inodes_for_ratio(long long blocks, double bytes_per_inode, int minimum)
{
	long double count;
	if(bytes_per_inode == -1) return minimum;
	count = (long double)blocks * BLOCKSIZE / bytes_per_inode;
	if(count > INT_MAX) error_msg_and_die("requested inode count is too large");
	return count > minimum ? (int)count : minimum;
}

int
main(int argc, char **argv)
{
	long long nbblocks = -1;
	int nbinodes = -1;
	int nbresrvd = -1;
	double bytes_per_inode = -1;
	double reserved_frac = -1;
	long long fs_timestamp = 0;
	const char *timestamp_option = NULL;
	int fs_timestamp_set = 0;
	int creator_os = CREATOR_OS;
	char * fsout = "-";
	char * fsin = 0;
	struct fslayer layers[MAX_DOPT];
	int nlayers = 0;
	char * gopt[MAX_GOPT];
	int gidx = 0;
	int verbose = 0;
	int holes = 0;
	int emptyval = 0;
	int fill_requested = 0;
	int squash_uids = 0;
	int squash_perms = 0;
	int copy_xattrs = 0;
	int filetype = 0;
	int uuid_requested = 0;
	int journal_requested = 0;
	uint32 journal_blocks = 0;
	uint32 resize_blocks = 0;
	uint16 endian = 1;
	int bigendian = !*(char*)&endian;
	char *volumelabel = NULL;
	filesystem *fs;
	int i;
	int c;
	struct stats stats;
	uint32 extra_blocks = 0;
	int extra_percent = 0, extra_requested = 0;

#if HAVE_GETOPT_LONG
	struct option longopts[] = {
	  { "starting-image",	required_argument,	NULL, 'x' },
	  { "root",		required_argument,	NULL, 'd' },
	  { "devtable",		required_argument,	NULL, 'D' },
	  { "tarball",		required_argument,	NULL, 'a' },
	  { "block-size",	required_argument,	NULL, 'B' },
	  { "size-in-blocks",	required_argument,	NULL, 'b' },
	  { "extra-blocks",	required_argument,	NULL, 'r' },
	  { "bytes-per-inode",	required_argument,	NULL, 'i' },
	  { "number-of-inodes",	required_argument,	NULL, 'N' },
	  { "volume-label",     required_argument,      NULL, 'L' },
	  { "reserved-percentage", required_argument,	NULL, 'm' },
	  { "creator-os",	required_argument,	NULL, 'o' },
	  { "block-map",	required_argument,	NULL, 'g' },
	  { "fill-value",	required_argument,	NULL, 'e' },
	  { "allow-holes",	no_argument,		NULL, 'z' },
	  { "faketime",		no_argument,		NULL, 'f' },
	  { "timestamp",	required_argument,	NULL, 't' },
	  { "squash",		no_argument,		NULL, 'q' },
	  { "squash-uids",	no_argument,		NULL, 'U' },
	  { "uid",		required_argument,	NULL, 'u' },
	  { "gid",		required_argument,	NULL, 'G' },
	  { "squash-perms",	no_argument,		NULL, 'P' },
	  { "xattrs",		no_argument,		NULL, 'X' },
	  { "filetype",		no_argument,		NULL, 'F' },
	  { "ext4",		no_argument,		NULL, '4' },
	  { "uuid",             required_argument,      NULL, 256 },
	  { "journal",		no_argument,		NULL, 'j' },
	  { "journal-blocks",	required_argument,	NULL, 'J' },
	  { "resize-reserve",	required_argument,	NULL, 'R' },
	  { "help",		no_argument,		NULL, 'h' },
	  { "version",		no_argument,		NULL, 'V' },
	  { "verbose",		no_argument,		NULL, 'v' },
	  { 0, 0, 0, 0}
	} ;

	app_name = argv[0];

	while((c = getopt_long(argc, argv, "x:d:D:a:B:b:r:i:N:L:m:o:g:e:t:u:G:J:R:4zfqUPXFjhVv", longopts, NULL)) != EOF) {
#else
	app_name = argv[0];

	while((c = getopt(argc, argv,      "x:d:D:a:B:b:r:i:N:L:m:o:g:e:t:u:G:J:R:4zfqUPXFjhVv")) != EOF) {
#endif /* HAVE_GETOPT_LONG */
		switch(c)
		{
			case 'x':
				fsin = optarg;
				break;
			case 'd':
				if(nlayers >= MAX_DOPT)
					error_msg_and_die("too many -d/-D/-a options (max %d)", MAX_DOPT);
				layers[nlayers].type = FSLAYER_DIR;
				layers[nlayers++].path = optarg;
				break;
			case 'D':
				if(nlayers >= MAX_DOPT)
					error_msg_and_die("too many -d/-D/-a options (max %d)", MAX_DOPT);
				layers[nlayers].type = FSLAYER_TABLE;
				layers[nlayers++].path = optarg;
				break;
			case 'a':
				if(nlayers >= MAX_DOPT)
					error_msg_and_die("too many -d/-D/-a options (max %d)", MAX_DOPT);
				layers[nlayers].type = FSLAYER_TAR;
				layers[nlayers++].path = optarg;
				break;
			case 'B':
				blocksize = parse_scaled_int(optarg);
				break;
			case 'b':
				nbblocks = parse_scaled_int(optarg);
				break;
			case 'r':
			{
				char *value = xstrdup(optarg[0] == '+' ? optarg + 1 : optarg);
				size_t len = strlen(value);
				extra_percent = len && value[len - 1] == '%';
				if(extra_percent) value[len - 1] = 0;
				extra_blocks = parse_number(value, "--extra-blocks", INT_MAX);
				extra_requested = 1;
				free(value);
				break;
			}
			case 'i':
				bytes_per_inode = parse_scaled_number(optarg, (double)LLONG_MAX);
				break;
			case 'N':
				nbinodes = parse_scaled_int(optarg);
				break;
			case 'L':
				volumelabel = optarg;
				break;
			case 'm':
				reserved_frac = parse_scaled_number(optarg, 100.0 * MAX_RESERVED_BLOCKS) / 100;
				break;
			case 'o':
				creator_os = lookup_creator_os(optarg);
				break;
			case 'g':
				if(gidx >= MAX_GOPT)
					error_msg_and_die("too many -g options (max %d)", MAX_GOPT);
				gopt[gidx++] = optarg;
				break;
			case 'e':
				emptyval = parse_number(optarg, "--fill-value", 255);
				fill_requested = 1;
				break;
			case 'z':
				holes = 1;
				break;
			case 'f':
				fs_timestamp = 0;
				fs_timestamp_set = 1;
				break;
			case 't':
				timestamp_option = optarg;
				normalize_time = 1;
				break;
			case 'q':
				squash_uids = 1;
				squash_perms = 1;
				break;
			case 'U':
				squash_uids = 1;
				break;
			case 'u':
				fixed_uid = parse_number(optarg, "--uid", 0xfffffffeU);
				force_uid = 1;
				break;
			case 'G':
				fixed_gid = parse_number(optarg, "--gid", 0xfffffffeU);
				force_gid = 1;
				break;
			case 'P':
				squash_perms = 1;
				break;
			case 'X':
				copy_xattrs = 1;
				break;
			case 'F':
				filetype = 1;
				break;
			case '4':
				ext4_profile = 1;
				filetype = 1;
				break;
			case 256:
				parse_uuid(optarg, creation_uuid);
				uuid_requested = 1;
				break;
			case 'j':
				journal_requested = 1;
				break;
			case 'J':
				journal_blocks = parse_number(optarg, "--journal-blocks", INT_MAX);
				if(journal_blocks < 1024)
					error_msg_and_die("journal must contain at least 1024 blocks");
				journal_requested = 1;
				break;
			case 'R':
				resize_blocks = parse_number(optarg, "--resize-reserve", 1024);
				if(!resize_blocks)
					error_msg_and_die("resize reservation must be greater than zero");
				break;
			case 'h':
				showhelp();
				exit(0);
			case 'V':
				showversion();
				exit(0);
			case 'v':
				verbose = 1;
				showversion();
				break;
			default:
				error_msg_and_die("Note: options have changed, see --help or the man page.");
		}
	}

	if(optind < (argc - 1))
		error_msg_and_die("Too many arguments. Try --help or else see the man page.");
	if(optind > (argc - 1))
		error_msg_and_die("Not enough arguments. Try --help or else see the man page.");
	fsout = argv[optind];
	if(ext4_profile && fsin)
		error_msg_and_die("--ext4 requires a new image, without -x (no ext4 loading or conversion)");
	if(uuid_requested && fsin)
		error_msg_and_die("--uuid requires a new image, without -x");

	if(blocksize != 1024 && blocksize != 2048 && blocksize != 4096)
		error_msg_and_die("Valid block sizes: 1024, 2048 or 4096.");
	if(creator_os < 0)
		error_msg_and_die("Creator OS unknown.");
	if(bytes_per_inode != -1 && !(bytes_per_inode > creation_inode_size() && bytes_per_inode <= (double)LLONG_MAX))
		error_msg_and_die("bytes per inode must be finite and greater than %u", creation_inode_size());
	if(nbblocks > INT_MAX)
		error_msg_and_die("requested image is too large");
	if(normalize_time) {
		normalized_time = parse_number(timestamp_option, "--timestamp", ext4_profile ? EXT4_TIME_MAX : 0xffffffffU);
		fs_timestamp = normalized_time;
		fs_timestamp_set = 1;
	}
	if(extra_requested && (fsin || nbblocks > 0))
		error_msg_and_die("--extra-blocks requires automatic sizing (no -x or positive -b)");
	if(journal_requested && fsin)
		error_msg_and_die("create a journal on a new image, without -x");
	if(resize_blocks && fsin)
		error_msg_and_die("reserve resize metadata on a new image, without -x");
	if(resize_blocks > ADDR_PER_BLOCK)
		error_msg_and_die("resize reservation exceeds %lu blocks for this block size", (unsigned long)ADDR_PER_BLOCK);
	if(journal_blocks > 0x7fffffffU / BLOCKSIZE)
		error_msg_and_die("journal size must be less than 2 GiB");

	int numstdin = 0;
	for(i = 0; i < nlayers; i++)
		if (strcmp(layers[i].path, "-") == 0)
			numstdin++;
	if (numstdin == 1 && nbinodes == -1 && bytes_per_inode == -1)
		fprintf(stderr, "Cannot count the required inodes for input from stdin -- use the -N or -i options to set the number of inodes or work with temporary files.\n");
	if (numstdin > 1)
		error_msg_and_die("only one input can come from stdin");

	if(!fs_timestamp_set) {
		char *source_date_epoch = getenv("SOURCE_DATE_EPOCH");
		if (source_date_epoch == NULL) {
			fs_timestamp = time(NULL);
		} else {
			fs_timestamp = ext4_profile ? parse_number(source_date_epoch, "SOURCE_DATE_EPOCH", EXT4_TIME_MAX) :
				strtoll(source_date_epoch, NULL, 10);
		}
	}
	if(!ext4_profile) fs_timestamp = (uint32)fs_timestamp;

	if(fsin)
	{
		fprintf(stderr, "starting from existing image %s\n", fsin);
		if(strcmp(fsin, "-"))
		{
			FILE * fh = xfopen(fsin, "rb");
			fs = load_fs(fh, bigendian, fsout);
			fclose(fh);
		}
		else
			fs = load_fs(stdin, bigendian, fsout);
		fs->holes = holes;
	}
	else
	{
		if(reserved_frac == -1)
			reserved_frac = 1.0 * RESERVED_BLOCKS;

		memset(&stats, 0, sizeof(stats));
		stats.path = "/";
		stats_directory(&stats, "/");
		if(reserved_frac > 0)
			stats_entry(&stats, "lost+found", 0);
		populate_fs(NULL, layers, nlayers, squash_uids, squash_perms, copy_xattrs, fs_timestamp, &stats);
		stats_finish(&stats);
		if(resize_blocks)
			stats.nblocks++; /* resize inode's double-indirect block */
		if(journal_requested) {
			if(!journal_blocks)
				journal_blocks = default_journal_blocks(nbblocks > 0 ? (unsigned long)nbblocks : stats.nblocks);
			if(nbblocks > 0 && journal_blocks > nbblocks / 2)
				error_msg_and_die("journal cannot exceed half the filesystem");
			stats.nblocks += calc_file_alloc_blocks((unsigned long long)journal_blocks * BLOCKSIZE);
		}

		/* Root inode (always present) */
		stats.ninodes++;

		/* Add reserved inodes (EXT2_FIRST_INO - 1 = 10 reserved inodes) */
		stats.ninodes += EXT2_FIRST_INO - 1;
		if(reserved_frac > 0) stats.ninodes++; /* lost+found */
		if(stats.ninodes > INT_MAX)
			error_msg_and_die("required inode count is too large");
		if(nbinodes == -1)
			nbinodes = stats.ninodes;
		else if(stats.ninodes > (unsigned long)nbinodes) {
			fprintf(stderr, "number of inodes too low, increasing to %ld\n", stats.ninodes);
			nbinodes = stats.ninodes;
		}

		if(nbblocks <= 0)
		{
			/* On filesystems with 1k block size, the bootloader area uses a full
			 * block. For 2048 and up, the superblock can be fitted into block 0.
			 */
			uint32 first_block = (BLOCKSIZE == 1024);
			uint32 nbgroups, gdsz, itblsz;
			uint32 nbinodes_per_group;
			int iter;

			/* Add reserved blocks as a fraction of data blocks */
			unsigned long data_blocks = stats.nblocks;
			unsigned long long extra = extra_blocks;
			if(extra_percent)
				extra = ((unsigned long long)data_blocks * extra_blocks + 99) / 100;
			if(extra > INT_MAX || data_blocks > INT_MAX - extra)
				error_msg_and_die("requested image is too large");
			data_blocks += extra;
			data_blocks += (unsigned long)(data_blocks * reserved_frac);

			/* lost+found directory: 1 inode + 16 data blocks (if reserved > 0)
			 * Use calc_file_alloc_blocks to account for indirect block overhead.
			 */
			if(reserved_frac > 0)
			{
				data_blocks += calc_file_alloc_blocks(16 * BLOCKSIZE);
			}

			/* Iteratively calculate total blocks including group overhead.
			 * Group overhead depends on total block count (which determines
			 * the number of groups), so we iterate until stable.
			 */
			nbblocks = first_block + data_blocks;
			for(iter = 0; iter < 128; iter++)
			{
				long long prev_nbblocks = nbblocks;
				if(nbblocks > INT_MAX)
					error_msg_and_die("requested image is too large");
				nbinodes = inodes_for_ratio(nbblocks, bytes_per_inode, nbinodes);
				nbgroups = (nbblocks - first_block + BLOCKS_PER_GROUP - 1) / BLOCKS_PER_GROUP;
				{
					unsigned long required_inodes = nbinodes;
					uint32 inode_groups = (required_inodes + INODES_PER_GROUP - 1) / INODES_PER_GROUP;
					if(nbgroups < inode_groups) nbgroups = inode_groups;
				}
				if(!nbgroups) nbgroups = 1;
				nbinodes_per_group = rndup(((unsigned long long)nbinodes + nbgroups - 1) / nbgroups,
							   MAX(8, BLOCKSIZE / creation_inode_size()));
				if(nbinodes_per_group < 16)
					nbinodes_per_group = 16;
				gdsz = rndup(nbgroups * sizeof(groupdescriptor), BLOCKSIZE) / BLOCKSIZE;
				itblsz = nbinodes_per_group * creation_inode_size() / BLOCKSIZE;

				{
					unsigned long long total_overhead = 0, required;
					unsigned long long bpg, minimum_bpg, last;
					uint32 g;
					for(g = 0; g < nbgroups; g++)
					{
						total_overhead += 2 /*bbm,ibm*/ + itblsz;
						if(group_has_super(g))
							total_overhead += 1 /*sb*/ + gdsz + resize_blocks;
					}
					required = first_block + data_blocks + total_overhead;
					minimum_bpg = 2ULL + itblsz + 1 + gdsz + resize_blocks;
					bpg = (required - first_block + nbgroups - 1) / nbgroups;
					if(bpg < minimum_bpg) bpg = minimum_bpg;
					bpg = (bpg + 7) / 8 * 8;
					last = required - first_block - (nbgroups - 1ULL) * bpg;
					if(required < first_block + (nbgroups - 1ULL) * bpg ||
					   last < 2ULL + itblsz + (group_has_super(nbgroups - 1) ? 1 + gdsz + resize_blocks : 0))
						required = first_block + nbgroups * bpg;
					if(required > INT_MAX)
						error_msg_and_die("requested image is too large");
					nbblocks = required;
				}
				if(nbblocks < 8) nbblocks = 8;
				if(journal_blocks && nbblocks < 2 * journal_blocks)
					nbblocks = 2 * journal_blocks;
				if(nbblocks == prev_nbblocks)
					break;
			}
			if(nbblocks > INT_MAX)
				error_msg_and_die("requested image is too large");
			if(iter == 128)
				error_msg_and_die("automatic sizing did not converge; increase -i or specify -b");
		}
		else
		{
			/* User specified block count — check it's sufficient */
			struct fs_geometry geometry;
			unsigned long data_blocks = stats.nblocks;
			nbinodes = inodes_for_ratio(nbblocks, bytes_per_inode, nbinodes);

			/* lost+found */
			if(reserved_frac > 0)
			{
				data_blocks += calc_file_alloc_blocks(16 * BLOCKSIZE);
			}

			data_blocks += (unsigned long)(data_blocks * reserved_frac);

			geometry = calculate_geometry(nbblocks, nbinodes, resize_blocks);
			if(data_blocks > geometry.free_blocks)
				error_msg_and_die("number of blocks too low for file data and metadata");
		}

		nbresrvd = nbblocks * reserved_frac;

		fs = init_fs(nbblocks, nbinodes, nbresrvd, holes,
			     fs_timestamp, creator_os, bigendian, fsout, resize_blocks);
		if(journal_blocks)
			create_journal(fs, journal_blocks, fs_timestamp);
		fs_upgrade_rev1(fs);
	}
	if(filetype || volumelabel != NULL)
		fs_upgrade_rev1(fs);
	if(filetype)
		enable_filetype(fs);
	if (volumelabel != NULL)
		strncpy((char *)fs->sb->s_volume_name, volumelabel,
			sizeof(fs->sb->s_volume_name));
	
	populate_fs(fs, layers, nlayers, squash_uids, squash_perms, copy_xattrs, fs_timestamp, NULL);

	if(fill_requested) {
		uint32 b;
		for(b = 1; b < fs->sb->s_blocks_count; b++) {
			blk_info *bi;
			gd_info *gi;
			if(!allocated(GRP_GET_BLOCK_BITMAP(fs,b,&bi,&gi),
				      GRP_BBM_OFFSET(fs,b))) {
				blk_info *bi2;
				memset(get_blk(fs, b, &bi2), emptyval,
				       BLOCKSIZE);
				put_blk(bi2);
			}
			GRP_PUT_BLOCK_BITMAP(bi,gi);
		}
	}
	if(verbose)
		print_fs(fs);
	for(i = 0; i < gidx; i++)
	{
		uint32 nod;
		char *fname, *p;
		size_t flen;
		FILE *fh;
		nod_info *ni;
		if(!(nod = find_path(fs, EXT2_ROOT_INO, gopt[i])))
			error_msg_and_die("path %s not found in filesystem", gopt[i]);
		while((p = strchr(gopt[i], '/')))
			*p = '_';
		/* Size the buffer for the full name plus ".blk" and the NUL so
		 * long paths are neither truncated nor able to overflow the
		 * (unbounded) portable snprintf fallback. */
		flen = strlen(gopt[i]) + sizeof(".blk");
		fname = malloc(flen);
		if(!fname)
			error_msg_and_die(memory_exhausted);
		SNPRINTF(fname, flen, "%s.blk", gopt[i]);
		fh = xfopen(fname, "wb");
		fprintf(fh, "%u:", get_nod(fs, nod, &ni)->i_size);
		put_nod(ni);
		flist_blocks(fs, nod, fh);
		fclose(fh);
		free(fname);
	}
	finish_fs(fs);
	if(strcmp(fsout, "-") == 0)
		copy_file(fs, stdout, fs->f, fs->sb->s_blocks_count);

	free_fs(fs);
	return 0;
}
