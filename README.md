GENEXT2FS
=========

genext2fs - ext2/ext3/ext4 filesystem image generator for embedded systems

SYNOPSIS
--------

`genext2fs [ options ] [ output-image ]`

DESCRIPTION
-----------

**genext2fs** generates ext2, ext3, and ext4 filesystem images as a normal
(non-root) user.
It does not require you to mount the image file to copy files on it, nor
does it require that you become the superuser to make device nodes.

Select the format when creating a new image:

| Creation options | Format | Internal journal |
|---|---|---|
| Default | ext2 | No |
| `-j` | ext3 | Yes, automatically sized |
| `-4` | ext4 | No |
| `-4 -j` | ext4 | Yes, automatically sized |

Use `-J blocks` instead of `-j` to specify the journal size explicitly.
For writable deployments, prefer `-4 -j`; for read-only images, `-4` without
a journal avoids that overhead. Metadata checksums detect corruption; they
do not replace journal recovery.

Current `-4` defaults are:

| Setting | Default |
|---|---|
| Format features | Extents, FILETYPE, 256-byte inodes, extended timestamps, `metadata_csum` |
| Journal | Off; enable with `-j` or `-J blocks` |
| Block size | 1024 bytes (`-B`) |
| UUID | All zero (`--uuid`) |
| Reserved blocks | 5% (`-m`) |
| Optional features | Xattr copying (`-X`), zero-block holes (`-z`), and resize reservations (`-R`) are opt-in |

Consider `-B 4096` for general Linux images, `-m 0` for minimal read-only
images, and an explicit `--uuid` for deployment identity.

The filesystem image is created in the file *output-image*. If not
specified, it is sent to stdout. The `-D` and `-a` options support reading
from stdin if a single hyphen is given as an argument. Thus, genext2fs
can be used as part of a pipeline without any temporary files.

By default, the maximum number of inodes in the filesystem is the
minimum number required to accommodate the initial contents. In this
way, a minimal filesystem (typically read-only) can be created with
minimal free inodes. If required, free inodes can be added by passing
the relevant options. The filesystem image size in blocks can be
minimised by trial and error.

OPTIONS
-------

**-4, --ext4**

Create a new ext4 image with extent-mapped regular files and directories and
directory file types enabled, 256-byte inodes, extended timestamps, and metadata
checksums. Group descriptors remain 32 bytes. Symlinks, devices,
the resize inode, and the optional journal retain their existing layouts.
Extent trees grow through depth 5; initialized runs contain at most 32768
blocks, and holes remain unmapped logical positions. Existing image/block,
size, ownership, and special-file limits still apply.

All input formats and existing creation options remain available. Automatic
sizing conservatively budgets one extent per logical data block, including
tree splits and group-boundary fragmentation; `-z` may leave additional free
space. No mount is needed to generate the image. Ext4 loading and conversion
are not supported: `-4` cannot be combined with `-x`, and `-x` rejects ext4
images.

Ext4 inode records reserve 32 initialized extra bytes (`EXTRA_ISIZE`). Ext2
records remain 128 bytes; inode-table sizing uses the selected format's stride.
Ext4 stores extended seconds and available source nanoseconds. Birthtime is
the selected filesystem creation timestamp, with zero nanoseconds, for every
created file, directory, symlink, device, and active special inode; it does not
depend on host birthtime support. Inactive reserved inodes retain zero times.

Ext4 metadata uses CRC32c checksums for superblocks (including backups), group
descriptors, allocation bitmaps, full inode records, linear directory blocks,
external extent nodes, and external xattr blocks. Directory checksum tails
reserve 12 bytes per block from construction. Checksums cover finalized
little-endian bytes; they detect metadata corruption, not file-content damage
or malicious changes. Journaling remains optional and does not enable journal
checksum features. This profile does not enable `64BIT`, `GDT_CSUM`,
`CSUM_SEED`, `FLEX_BG`, directory indexing, or in-inode xattrs.

**-x, --starting-image image**

Use this image as a starting point.
Its block size is read from the superblock and overrides `-B`.

**-d, --root directory[:path]**

Add the given directory and contents at a particular path (by default
the root).

**-D, --devtable spec-file[:path]**

Use **spec-file** to specify inodes to be added, at the given path (by
default the root), including files, directories and special files like
devices. If the specified files are already present in the image, their
ownership and permission modes will be adjusted accordingly (this can
only occur when the -D option appears after the options that create the
specified files). Furthermore, you can use a single table entry to
create many devices with a range of minor numbers (see examples below).
All specified inodes receive the mtime of **spec-file** itself.

**-a, --tarball file[:path]**

Add the given archive (tarball) contents at a particular path (by default
the root). If **file** is a hyphen, then the tarball will be read from
standard input.
Note: if not compiled with `libarchive`, genext2fs will use a builtin
tarball parser with very primitive capabilities (e.g. no sparse file
support, generally no support other than for modern GNU tar without
fancy options).

**-b, --size-in-blocks blocks**

Size of the image in blocks.

**-B, --block-size bytes**

Size of a filesystem block in bytes.

**-N, --number-of-inodes inodes**

Minimum number of inodes. The required inode number will be computed
automatically for all input that is not read from stdin. The number given
by this option sets the minimum number of inodes. If you add anything
from standard input, you should set this value because in that case the
required number of inodes cannot be precomputed. The value set by this
option will be overwritten by the value computed from the `-i` option,
if the resulting number of inodes is larger.

**-L, --volume-label name**

Set the volume label for the filesystem.

**--uuid UUID**

Set a new filesystem's UUID using `8-4-4-4-12` hexadecimal digits, for example
`00112233-4455-6677-8899-aabbccddeeff`. Applies to fresh ext2 or ext4 images
and their optional journals. The default remains an all-zero UUID for
deterministic output. Cannot be combined with `-x`; `-U` still means squash
ownership, not UUID selection.

**-i, --bytes-per-inode ratio**

Used to calculate the minimum number of inodes from the available blocks.
Inodes are computed by multiplying the number of blocks (`-b`) by the blocksize
(`-B`, default 1024) and dividing that by the **ratio** given in this option. If the result
is larger than the number of required inodes counted from the input or the
minimum number of inodes from the `-N` option, then the value computed by
this option is used. The ratio must exceed the inode size (128 bytes for ext2,
256 bytes for ext4).
Automatic sizing includes the inode tables required by this ratio.

**-m, --reserved-percentage N**

Number of reserved blocks as a percentage of size. Reserving 0 blocks
will prevent creation of the `lost+found` directory.

**-o, --creator-os name**

Value for creator OS field in superblock.

**-g, --block-map path**

Generate a block map file for this path.

**-e, --fill-value value**

Fill unallocated blocks with value.

**-z, --allow-holes**

Make files with holes.

**-r, --extra-blocks blocks[%]**

Add free space to an automatically sized image, for example `-r 100` or
`-r +5%`. Percentages apply to estimated content blocks and round up.
Use `-N` or `-i` for additional inodes. Cannot be combined with `-x` or
a positive `-b`.

**-R, --resize-reserve blocks**

Reserve GDT blocks and create the resize inode to prepare a new image for
future growth with `resize2fs`, including online growth where the kernel
supports it. The count is per superblock-bearing group, not a target size,
and ranges from 1 to block-size/4. Automatic sizing includes the reservation.

**-j, --journal** / **-J, --journal-blocks blocks**

Create an internal journal (ext3 by default, or ext4 with `-4`). `-j` chooses a size;
`-J` specifies it in filesystem blocks. Automatic sizing accounts for
the journal. At least 1024 journal blocks are required, with a size below
2 GiB and at most half the image. Journal creation requires a new image;
compatible clean ext3/legacy journaled images can subsequently be loaded with
`-x`. Ext4 images remain unsupported as starting images.

**-F, --filetype**

Store file types in directory entries so `readdir()` can return `d_type`.
Also converts existing entries when used with `-x`. Images that already
have the feature keep it when loaded.

**-u, --uid uid** / **-G, --gid gid**

Override the numeric owner and group independently, including 32-bit IDs.
Applies to created or explicitly updated entries in all input formats and
generated directories. These options override `-U`; `-U` still takes no
argument and means root:root.

**-t, --timestamp seconds**

Normalize atime, ctime, and mtime of created or explicitly updated entries
to a Unix timestamp, for reproducible images regardless of source mtimes.
Applies to directory, tar, and device-table input, and to new filesystem
creation timestamps. Overrides `-f` and `SOURCE_DATE_EPOCH`.

Ext4 accepts `0..15032385535` (`0x37fffffff`) seconds, regardless of whether
`-4` precedes `-t`. Ext2 retains its existing `0..4294967295` numeric range
and raw 32-bit encoding; that range is not a promise of interoperable ext2
inode dates beyond 2038. Ext4 source timestamps support signed seconds from
`-2147483648` through `15032385535`; out-of-range values are rejected.
Seekable directory, device-table, and archive inputs are checked during
pre-counting, before opening the output. A valid `-t` override replaces source
dates, so unnormalized out-of-range source dates do not prevent that import.
`-t` sets all selected inode timestamps, including ext4 birthtime, to whole
seconds with zero nanoseconds. Filesystem write/check/creation times include
their ext4 high bytes when needed.

Without `-t`, existing import semantics remain: atime mirrors mtime; directory
and device-table imports take ctime from the selected filesystem timestamp,
while libarchive supplies archive ctime. Available mtime nanoseconds from the
host and ctime/mtime nanoseconds from libarchive are preserved in ext4. The
built-in tar reader supplies whole seconds. `-f` and `SOURCE_DATE_EPOCH`
select filesystem/creation time but do not normalize imported mtimes.

**-f, --faketime**

Use a timestamp of 0 for inode and filesystem creation, instead of the
present. Useful for testing. See also `SOURCE_DATE_EPOCH` below.

**-q, --squash**

Squash permissions and owners (same as -P -U).

**-U, --squash-uids**

Squash ownership of inodes added using the -d option, making them all
owned by root:root.

**-P, --squash-perms**

Squash permissions of inodes added using the -d option. Analogous to
`umask 077`.

**-X, --xattrs**

Copy extended attributes from source files into the filesystem image.
By default, extended attributes are not copied.

**-v, --verbose**

Print resulting filesystem structure.

**-V, --version**

Print genext2fs version.

**-h, --help**

Display help.

ENVIRONMENT
-----------

**SOURCE_DATE_EPOCH**

Standardized date for reproducible builds. If set, filesystem timestamps
will use this value instead of the current time. See
https://reproducible-builds.org/docs/source-date-epoch/ for more information.

EXAMPLES
--------

**genext2fs -b 1440 -d src /dev/fd0**

All files in the *src* directory will be written to **/dev/fd0** as a
new ext2 filesystem image. You can then mount the floppy as usual.

**genext2fs -b 1024 -d src -D devicetable.txt flashdisk.img**

This example builds a filesystem from all the files in *src*, then
device nodes are created based on the contents of the file
*devicetable.txt*. Entries in the device table take the form of:

              <name> <type> <mode> <uid> <gid> <major> <minor> <start> <inc> <count>

where name is the file name and type can be one of:

              f    A regular file
              d    Directory
              c    Character special device file
              b    Block special device file
              p    Fifo (named pipe)
              l    Symbolic link
              s    Socket

uid is the user id for the target file, gid is the group id for the
target file. The rest of the entries (major, minor, etc) apply only to
device special files.

An example device file follows:

              # name    type mode uid gid major minor start inc count

              /dev      d    755  0    0    -    -    -    -    -
              /dev/mem  c    640  0    0    1    1    0    0    -
              /dev/tty  c    666  0    0    5    0    0    0    -
              /dev/tty  c    666  0    0    4    0    0    1    6
              /dev/loop b    640  0    0    7    0    0    1    2
              /dev/hda  b    640  0    0    3    0    0    0    -
              /dev/hda  b    640  0    0    3    1    1    1    16
              /dev/log  s    666  0    0    -    -    -    -    -

This device table creates the /dev directory, a character device node
`/dev/mem` (major 1, minor 1), and also creates `/dev/tty`, `/dev/tty[0-5]`,
`/dev/loop[0-1]`, `/dev/hda`, `/dev/hda1` to `/dev/hda15` and `/dev/log` socket.
