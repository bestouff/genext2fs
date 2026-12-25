#!/bin/sh

# This script generates a variety of filesystems and checks that they
# are identical to ones that are known to be mountable, and pass fsck
# and various other sanity checks.

# Passing these tests is preferable to passing test-mount.sh because
# this script doesn't require root, and because passing these tests
# guarantees byte-for-byte agreement with other builds, ports,
# architectures, times of day etc.

set -e

echo "Testing help percentage syntax"
./genext2fs -h 2>&1 | grep -q '<blocks|N%>'

origin_dir="$(dirname "$(realpath "$0")")"
. "$origin_dir/test-gen.lib"

md5cmp () {
	md5=`calc_digest`
	if [ x$md5 = x$1 ] ; then
		echo PASS
	else
		echo FAIL
		exit 1
	fi
}

dtest () {
	expected_digest=$1
	shift
	dgen $@
	md5cmp $expected_digest
	gen_cleanup
}

dtest_s () {
	if ! command -v disorderfs >/dev/null 2>&1; then
		echo "SKIP (disorderfs not found)"
		return
	fi
	expected_digest=$1
	shift
	reversed=$1;
	shift

	gen_setup
	ROOTDIR=$(mktemp -d)
	TZ=UTC-11 touch -t 200502070321.43 $ROOTDIR/a $ROOTDIR/b $ROOTDIR/c $ROOTDIR

	disorderfs --sort-dirents=yes --reverse-dirents="$reversed" "$ROOTDIR" "$test_dir"
	dgen_raw $@
	fusermount -u $test_dir
	md5cmp $expected_digest
	gen_cleanup
	rm -rf $ROOTDIR
}

ftest () {
	expected_digest=$1
	shift
	fgen y $@
	md5cmp $expected_digest
	fgen n $@
	md5cmp $expected_digest
	gen_cleanup
}

ltest () {
	expected_digest=$1
	shift
	lgen y $@
	md5cmp $expected_digest
	lgen n $@
	md5cmp $expected_digest
	gen_cleanup
}

atest() {
	expected_digest=$1
	shift
	agen y $@
	md5cmp $expected_digest
	agen n $@
	md5cmp $expected_digest
	gen_cleanup
}

# NB: always use test-mount.sh to regenerate these digests, that is,
# replace the following lines with the output of
# sudo sh test-mount.sh|grep test

dtest 06bd978bfbc5dc10bec8f20405569131 4096 1024 0
dtest 5916ef8b54803e793ed239514c94f4e5 2048 2048 0
dtest 8b335fe50767f404a661470f83def85c 1024 4096 0
dtest fb63ff0aabb08eb8046e9465ed351aa7 8193 1024 0
dtest ed28e26628bd03f9bc3b118023f53ee7 8194 1024 0
dtest 2787260fe879db1062b23d4e4dceb3a7 8193 4096 0
dtest 868328932d2e10f67b223dc5e1889f02 8194 2048 0
dtest 9d0574181f7dbb22a7c30a5d8d7532ca 4096 1024 1
dtest a1d30accb00acd75b671785c09ec9c9b 1024 4096 1
dtest 0fd7245c9cdfe950ccecac8cc1d2419b 4096 1024 12288
dtest 900a2d44239af4a90bb68f3e1b79ecb6 4096 1024 274432
dtest afa33d58144a62e2600220d737037829 9000 1024 8388608
dtest 2437152585b6accfcaf50789a0876ab1 4500 2048 8388608
dtest b250f478f03e70d66435052909374e5f 2250 4096 8388608
dtest 8b455e8bc41ba222a09797fe7da69a20 20000 1024 16777216
dtest 4f1396c857daaa6771aaf7379da6c362 10000 2048 16777216
ftest 7f6505911e756781f55fda6a4a4e1e0e 4096 default device_table.txt
ltest 1ea1aea6f0741a2d0b3b188246e48f7e 200 1024 123456789 device_table_link.txt
ltest 846ad72dcc8dfcac7161cc43c9b66bc8 200 1024 1234567890 device_table_link.txt
ltest ff25a9a4d997f309125f1f042100701b 200 4096 12345678901 device_table_link.txt
atest 7c4a6bc8b3b74804d5788a133f9cc862 200 1024 H4sIAAAAAAAAA+3WTW6DMBAF4Fn3FD6B8fj3PKAqahQSSwSk9vY1uKssGiJliFretzECJAYeY1s3JM4UKYRlLG7H5ZhdTIHZGevK+ZTYkgrypRFN17EdlKIh5/G3++5d/6N004qbA47er8/fWVduV2aLD7D7/A85C88Ba/ufA/sQIhk25VdA/2+h5t+1gx4/pd7vfv+Hm/ytmfNH/8vr+ql7e3UR8DK6uUx9L/uMtev/3P8p+KX/oyHlZMuqntX/9T34Z9yk9Gco8//xkGWf8Uj+Mbpl/Y+JVJQtq9r5/K+bj3Z474+Xk9wG4JH86/rvyzxAirfYnOw+/+vXWTb+uv9PaV3+JfiSv/WOlJVPf/f5AwAAAAAAAAAAAMD/9A0cPbO/ACgAAA==
dtest_s 500e2e280ed87569e4ee4df4af617fa7 no 200 1024 0
dtest_s 500e2e280ed87569e4ee4df4af617fa7 yes 200 1024 0

echo "Testing empty tar input from a pipe"
gen_setup
dd if=/dev/zero of="$test_dir/empty.tar" bs=10240 count=1 2>/dev/null
./genext2fs -m 0 -b 8 -N 11 -f -a "$test_dir/empty.tar" "$test_dir/file.img"
cat "$test_dir/empty.tar" | ./genext2fs -m 0 -b 8 -N 11 -f -a - "$test_img"
cmp "$test_dir/file.img" "$test_img"
gen_cleanup

PATH=$PATH:/usr/sbin:/sbin
export PATH
for tool in e2fsck debugfs dumpe2fs; do
	if ! command -v "$tool" >/dev/null 2>&1; then
		echo "SKIP remaining tests ($tool not found)"
		exit 0
	fi
done

if command -v python3 >/dev/null 2>&1; then
	python3 "$origin_dir/test-timestamps.py"
	python3 "$origin_dir/test-audit.py"
	python3 "$origin_dir/test-ext4.py"
else
	echo "SKIP audit fixtures (python3 not found)"
fi

if [ -x ./test-internals ]; then
	echo "Testing forced byte-swap paths"
	./test-internals
	for fixture in truncated-xattr long-xattr double-free directory-limit link-limit tar-overflow tar-mode tar-checksum inode-time-range inode-time-negative-range; do
		if ./test-internals "$fixture"; then
			echo "invalid internal fixture was accepted: $fixture"
			exit 1
		else
			rc=$?
			[ "$rc" -eq 1 ] || exit 1
		fi
	done
else
	echo "SKIP internal fixtures (run make check to build them)"
fi

echo "Testing hashes and leading whitespace in device tables"
gen_setup
cat > "$test_dir/devices" <<'EOF'
# comment
   # indented comment

/foo#bar d 755 0 0 # trailing comment
   /foo##bar d 700 0 0
	/# d 755 0 0
EOF
./genext2fs -b 64 -f -D "$test_dir/devices" "$test_img" 2> "$test_dir/log"
if grep -q 'skipped' "$test_dir/log"; then
	cat "$test_dir/log"
	exit 1
fi
e2fsck -fn "$test_img"
for path in '/foo#bar' '/foo##bar' '/#'; do
	debugfs -R "stat $path" "$test_img" 2>/dev/null | grep -q 'Type: directory'
done
gen_cleanup

echo "Testing automatic sizing of directory entries and tar symlinks"
gen_setup
mkdir "$test_dir/tree" "$test_dir/tree/nested"
longname=$(printf '%240s' '' | tr ' ' A)
target=$(printf '%90s' '' | tr ' ' x)
for i in $(seq 1 180); do
	: > "$test_dir/tree/$longname$i"
	: > "$test_dir/tree/nested/file$i"
	ln -s "$target" "$test_dir/tree/link$i"
done
tar --format=gnu -cf "$test_dir/input.tar" -C "$test_dir/tree" .
for blocksz in 1024 2048 4096; do
	./genext2fs -B "$blocksz" -m 0 -f -d "$test_dir/tree:/usr/data" "$test_img"
	e2fsck -fn "$test_img"
	debugfs -R "stat /usr/data/${longname}180" "$test_img" 2>/dev/null | grep -q 'Type: regular'
	./genext2fs -B "$blocksz" -m 0 -f -a "$test_dir/input.tar:/usr/data" "$test_img"
	e2fsck -fn "$test_img"
	debugfs -R 'stat /usr/data/link180' "$test_img" 2>/dev/null | grep -q 'Size: 90'
done
gen_cleanup

echo "Testing tar symlink contents and full-width link fields"
gen_setup
mkdir "$test_dir/tree"
# 1023 is the largest target a 1K block can hold, and 1024 is an
# exact block multiple that must be rejected rather than overflow.
for length in 60 90 100 600 1023; do
	target=$(printf "%${length}s" '' | tr ' ' x)
	ln -s "$target" "$test_dir/tree/link$length"
done
tar --format=gnu -cf "$test_dir/links.tar" -C "$test_dir/tree" .
./genext2fs -m 0 -f -a "$test_dir/links.tar" "$test_img"
e2fsck -fn "$test_img"
for length in 60 90 100 600 1023; do
	target=$(printf "%${length}s" '' | tr ' ' x)
	[ "$(debugfs -R "cat /link$length" "$test_img" 2>/dev/null)" = "$target" ]
done
# A full USTAR link field has no terminating NUL.
tar --format=ustar -cf "$test_dir/links.tar" -C "$test_dir/tree" link100
./genext2fs -m 0 -f -a "$test_dir/links.tar" "$test_img"
e2fsck -fn "$test_img"
target=$(printf '%100s' '' | tr ' ' x)
[ "$(debugfs -R 'cat /link100' "$test_img" 2>/dev/null)" = "$target" ]
# An over-long target cannot be represented and must be rejected.
rm -f "$test_dir/tree/link60" "$test_dir/tree/link90" "$test_dir/tree/link100" "$test_dir/tree/link600" "$test_dir/tree/link1023"
ln -s "$(printf '%1024s' '' | tr ' ' x)" "$test_dir/tree/toobig"
tar --format=gnu -cf "$test_dir/links.tar" -C "$test_dir/tree" .
if ./genext2fs -m 0 -f -a "$test_dir/links.tar" "$test_img" 2>/dev/null; then
	echo "over-long symlink was not rejected"
	exit 1
fi
gen_cleanup

# A second archive layer must update the existing child entry, not its
# parent directory. The built-in reader already does this for directories.
echo "Testing duplicate archive directory metadata"
gen_setup
mkdir -p "$test_dir/a/sub" "$test_dir/b/sub"
echo one > "$test_dir/a/sub/file"
chmod 0755 "$test_dir/a/sub"
chmod 0700 "$test_dir/b/sub"
tar --format=gnu -cf "$test_dir/a.tar" -C "$test_dir/a" sub
tar --format=gnu -cf "$test_dir/b.tar" -C "$test_dir/b" sub
./genext2fs -B 1024 -m 0 -N 32 -b 100 -f -a "$test_dir/a.tar" -a "$test_dir/b.tar" "$test_img"
e2fsck -fn "$test_img"
sub_mode=$(debugfs -R 'stat sub' "$test_img" 2>/dev/null | sed -n 's/.*Mode: *\([0-7]*\).*/\1/p')
root_mode=$(debugfs -R 'stat /' "$test_img" 2>/dev/null | sed -n 's/.*Mode: *\([0-7]*\).*/\1/p')
if [ "$sub_mode" = 0700 ] && [ "$root_mode" = 0755 ]; then
	echo "  duplicate directory metadata: PASS"
else
	echo "  duplicate directory metadata: FAIL (sub=$sub_mode root=$root_mode)"
	exit 1
fi
gen_cleanup

# A truncated archive must fail cleanly instead of looping on the
# negative archive_read_data() return stored in an unsigned size.
echo "Testing truncated archive into a starting image"
gen_setup
./genext2fs -B 1024 -m 0 -N 32 -b 60 -f "$test_dir/start.img"
dd if=/dev/zero of="$test_dir/bigfile" bs=1024 count=64 2>/dev/null
tar --format=gnu -cf "$test_dir/full.tar" -C "$test_dir" bigfile
head -c 612 "$test_dir/full.tar" > "$test_dir/truncated.tar"
if command -v timeout >/dev/null 2>&1; then
	if timeout 10 ./genext2fs -x "$test_dir/start.img" -a "$test_dir/truncated.tar" "$test_dir/out.img" > "$test_dir/log" 2>&1; then
		rc=0
	else
		rc=$?
	fi
	if [ "$rc" -eq 1 ]; then
		echo "  truncated archive: PASS"
	else
		echo "  truncated archive: FAIL (exit $rc)"
		exit 1
	fi
else
	echo "  truncated archive: SKIP (timeout not found)"
fi
gen_cleanup

# A corrupt d_rec_len in a starting image must not cause an out-of-bounds
# read or an infinite loop while walking the directory.
echo "Testing corrupt directory record length in a starting image"
gen_setup
./genext2fs -B 1024 -m 0 -N 32 -b 60 -f "$test_dir/start.img"
rootblk=$(debugfs -R "stat /" "$test_dir/start.img" 2>/dev/null | sed -n 's/^ *(0):\([0-9]*\).*/\1/p')
off=$((rootblk * 1024 + 4))
cp "$test_dir/start.img" "$test_dir/bad0.img"
cp "$test_dir/start.img" "$test_dir/bad1020.img"
printf '\000\000' | dd of="$test_dir/bad0.img" bs=1 seek="$off" conv=notrunc 2>/dev/null
printf '\374\003' | dd of="$test_dir/bad1020.img" bs=1 seek="$off" conv=notrunc 2>/dev/null
mkdir "$test_dir/add"
echo hi > "$test_dir/add/f"
if command -v timeout >/dev/null 2>&1; then
	if timeout 10 ./genext2fs -x "$test_dir/bad0.img" -d "$test_dir/add" "$test_dir/out.img" > "$test_dir/log" 2>&1; then
		echo "  zero d_rec_len: FAIL (unexpected success)"
		exit 1
	fi
	if ! grep -q 'corrupt directory entry' "$test_dir/log"; then
		cat "$test_dir/log"
		echo "  zero d_rec_len: FAIL (wrong diagnostic)"
		exit 1
	fi
	timeout 10 ./genext2fs -x "$test_dir/bad1020.img" -d "$test_dir/add" "$test_dir/out.img" > "$test_dir/log" 2>&1 || true
	if grep -q 'AddressSanitizer\|Erreur de segmentation\|Segmentation fault' "$test_dir/log"; then
		cat "$test_dir/log"
		echo "  oversized d_rec_len: FAIL"
		exit 1
	fi
	echo "  corrupt d_rec_len: PASS"
else
	echo "  corrupt d_rec_len: SKIP (timeout not found)"
fi
gen_cleanup

# An unreadable regular file in a -d tree used to dereference a NULL FILE*.
echo "Testing unreadable file in a -d tree"
gen_setup
echo hi > "$test_dir/f"
chmod 000 "$test_dir/f"
if [ "$(id -u)" -eq 0 ]; then
	echo "  unreadable file: SKIP (running as root)"
else
	./genext2fs -B 1024 -b 100 -m 0 -f -d "$test_dir" "$test_img" > "$test_dir/log" 2>&1
	if ! grep -q 'Unable to open file f' "$test_dir/log"; then
		cat "$test_dir/log"
		echo "  unreadable file: FAIL (missing diagnostic)"
		exit 1
	fi
	e2fsck -fn "$test_img"
	if debugfs -R "stat /f" "$test_img" 2>/dev/null | grep -q 'Inode:'; then
		echo "  unreadable file: FAIL (unexpected entry)"
		exit 1
	fi
	echo "  unreadable file: PASS"
fi
gen_cleanup

# USTAR prefix must be joined to the filename with '/', and GNU K long
# hardlink targets must apply to the following hardlink entry only.
echo "Testing USTAR long prefix and GNU long hardlink archive entries"
gen_setup
echo 'H4sICMIaLGsCA3VzdGFyLnRhcgDt00EKgzAQQNEcxQu0RjOJ50lFQSi22BQ8fkOXShezqCL+t5nZ
zeIzMWqVRstmjfffmS3neq8ascEU3mzg/UpxyufNOd3UNujvKuvrg/dX/1XcpX+rtkF/qYNvTte/
1P/iLv374d5d05xU/YPI7/5VWPQX58QUlv5/7/+cun6YL+1jTN2YDAAAAAAAAAAAAAAAOKAPsIvo
FgAoAAA=' | base64 -d | gzip -dc > "$test_dir/ustar.tar"
prefix=$(printf '%050d' 0 | tr 0 a)/$(printf '%050d' 0 | tr 0 b)/$(printf '%050d' 0 | tr 0 c)
./genext2fs -B 1024 -m 0 -b 200 -N 64 -f -a "$test_dir/ustar.tar" "$test_img"
e2fsck -fn "$test_img"
debugfs -R "cat /$prefix/file.txt" "$test_img" 2>/dev/null | grep -q 'prefix-content'
echo 'H4sICC8ZLGsCA2xvbmdoYXJkLnRhcgDt1U0OgjAQBeA5Sk8AHenP1r1cookGjBGSgkZvL4oxxkRx
0/rT922GAAmL1+FleZbPy7apynWzoTDk6NmUbPl2Pd63VisSJUWw63rnhaBE9R9CkEz+56U2RtFl
1bW8n1eGWBdcSFZKW5KFtsMQMub+H9z+5XtTz381f+erFbYxWdm39n9BYoH+R/9DULXzy9DfmO5/
+dD/xjCT4BgHMfH+745bipG/tfb9/JmlHvKfdXXrQ/8pEs8fAAAAAAAAAAAAAAD+zwnx7rlyACgA
AA==' | base64 -d | gzip -dc > "$test_dir/longhard.tar"
./genext2fs -B 1024 -m 0 -b 300 -N 64 -f -a "$test_dir/longhard.tar" "$test_img"
e2fsck -fn "$test_img"
debugfs -R 'stat /hard' "$test_img" 2>/dev/null | grep -q 'Links: 2'
debugfs -R 'stat /sym' "$test_img" 2>/dev/null | grep -q 'Fast link dest: "short"'
echo "  USTAR prefix and GNU K long hardlink: PASS"
# A full-width 100-byte linkedname field is not NUL-terminated; it must not
# absorb the following header bytes.
echo 'H4sICJ8kLGsCA2Z1bGx3aWR0aF9oYXJkLnRhcgDt1DEOwjAMBVAfJUdIojZcJBeoxMBcQOL4VGJB
XZhaCeW9xV9ePH33fry8adMU+WM/N+Urb/vaammRcpzgeX8sa0oxqFcwstuyXo++8bv/u1wveZ4j
lRN+Ux+8/wAAAAAAAAAA/Lc35jwxPAAoAAA=' | base64 -d | gzip -dc > "$test_dir/fullwidth.tar"
./genext2fs -B 1024 -m 0 -b 300 -N 64 -f -a "$test_dir/fullwidth.tar" "$test_img"
e2fsck -fn "$test_img"
debugfs -R 'stat /hard' "$test_img" 2>/dev/null | grep -q 'Links: 2'
echo "  full-width hardlink target: PASS"
gen_cleanup

# Repeating -d/-D/-a or -g beyond the fixed option arrays used to
# overwrite the stack.
echo "Testing option count limits"
gen_setup
opts=
for i in $(seq 1 129); do opts="$opts -d $test_dir"; done
if ./genext2fs -B 1024 -b 100 -m 0 -f $opts "$test_img" > "$test_dir/log" 2>&1; then
	echo "  too many -d options: FAIL (unexpected success)"
	exit 1
fi
grep -q 'too many -d/-D/-a options' "$test_dir/log"
opts=
for i in $(seq 1 129); do opts="$opts -g /"; done
if ./genext2fs -B 1024 -b 100 -m 0 -N 32 -f $opts "$test_img" > "$test_dir/log" 2>&1; then
	echo "  too many -g options: FAIL (unexpected success)"
	exit 1
fi
grep -q 'too many -g options' "$test_dir/log"
echo "  option count limits: PASS"
gen_cleanup

# Missing -d/-D/-a inputs must fail cleanly instead of using uninitialized stat data.
echo "Testing missing input paths"
gen_setup
for opt in -d -D -a; do
	if ./genext2fs -B 1024 -b 100 -m 0 -f $opt "$test_dir/missing" "$test_img" > "$test_dir/log" 2>&1; then
		echo "  missing $opt input: FAIL (unexpected success)"
		exit 1
	fi
	if ! grep -q "$test_dir/missing" "$test_dir/log"; then
		cat "$test_dir/log"
		echo "  missing $opt input: FAIL (wrong diagnostic)"
		exit 1
	fi
done
echo "  missing input paths: PASS"
gen_cleanup

# Paths with printf directives must be printed literally, not interpreted
# as a format string (pointer leak / %n write).
echo "Testing format string safety of error messages"
gen_setup
if ./genext2fs -B 1024 -b 100 -m 0 -f -d "$test_dir/missing/%p-%n" "$test_img" > "$test_dir/log" 2>&1; then
	echo "  format string path: FAIL (unexpected success)"
	exit 1
fi
if ! grep -qF '%p-%n' "$test_dir/log"; then
	cat "$test_dir/log"
	echo "  format string path: FAIL (directives were interpreted)"
	exit 1
fi
echo "  format string path: PASS"
gen_cleanup

# Updating a starting image to stdout used to emit a blank image because
# the temporary file never received the input image contents.
echo "Testing -x with stdout output"
gen_setup
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f "$test_dir/start.img"
mkdir "$test_dir/add"
echo hello > "$test_dir/add/f"
./genext2fs -x "$test_dir/start.img" -d "$test_dir/add" - > "$test_dir/out.img" 2>/dev/null
e2fsck -fn "$test_dir/out.img"
debugfs -R 'stat /f' "$test_dir/out.img" 2>/dev/null | grep -q 'Size: 6'
echo "  -x to stdout: PASS"
gen_cleanup

# A free inode reused from a starting image must be fully reinitialised;
# stale i_links_count/i_block[] previously corrupted live blocks.
echo "Testing reused inode initialisation"
gen_setup
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f "$test_dir/start.img"
rootblk=$(debugfs -R 'stat /' "$test_dir/start.img" 2>/dev/null | sed -n 's/^ *(0):\([0-9]*\).*/\1/p')
# Poison the first free inode (11): stale link count and a block pointer
# at the root directory block. Reuse without clearing frees that live block.
debugfs -w -R 'set_inode_field <11> links_count 7' "$test_dir/start.img" > /dev/null 2>&1
debugfs -w -R "set_inode_field <11> block[0] $rootblk" "$test_dir/start.img" > /dev/null 2>&1
mkdir "$test_dir/add"
echo newcontent > "$test_dir/add/newfile"
./genext2fs -x "$test_dir/start.img" -d "$test_dir/add" "$test_img" > /dev/null 2>&1
e2fsck -fn "$test_img"
debugfs -R 'stat /newfile' "$test_img" 2>/dev/null | grep -q 'Links: 1'
echo "  reused inode initialisation: PASS"
gen_cleanup

# -e 0 must fill free blocks with zero (it used to be a no-op), and -z
# must create holes when updating a starting image.
echo "Testing -e 0 and -z with a starting image"
gen_setup
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -e 170 "$test_dir/fill.img"
./genext2fs -e 0 -x "$test_dir/fill.img" "$test_dir/zeroed.img" > /dev/null 2>&1
# block 50 is free; it must now be all zero (no nonzero hex nibble)
if od -An -tx1 -j $((50 * 1024)) -N 1024 "$test_dir/zeroed.img" 2>/dev/null | grep -qE '[1-9a-f]'; then
	echo "  -e 0 fill: FAIL"; exit 1
fi
./genext2fs -B 1024 -b 200 -N 32 -m 0 -f "$test_dir/start.img"
mkdir "$test_dir/sparse"
dd if=/dev/zero of="$test_dir/sparse/big" bs=1024 count=40 2>/dev/null
./genext2fs -z -x "$test_dir/start.img" -d "$test_dir/sparse" "$test_img" > /dev/null 2>&1
blocks=$(debugfs -R 'stat /big' "$test_img" 2>/dev/null | sed -n 's/.*Blockcount: *\([0-9]*\).*/\1/p')
if [ "$blocks" -gt 10 ]; then echo "  -z with -x: FAIL (blocks=$blocks)"; exit 1; fi
echo "  -e 0 and -z with -x: PASS"
gen_cleanup

# A directory cannot be read from stdin.
echo "Testing -d - rejection"
gen_setup
if ./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -d - "$test_img" < /dev/null > "$test_dir/log" 2>&1; then
	echo "  -d -: FAIL (unexpected success)"; exit 1
fi
grep -q 'cannot read a directory from stdin' "$test_dir/log"
echo "  -d - rejection: PASS"
gen_cleanup

# -e must reject values outside 0..255 instead of wrapping mod 256.
echo "Testing -e value validation"
gen_setup
if ./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -e 256 "$test_img" > "$test_dir/log" 2>&1; then
	echo "  -e 256: FAIL (unexpected success)"; exit 1
fi
grep -q 'fill-value' "$test_dir/log"
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -e 200 "$test_img" > /dev/null 2>&1
echo "  -e value validation: PASS"
gen_cleanup

# Repeated slashes in a destination path must behave like single slashes.
echo "Testing repeated slashes in destination path"
gen_setup
mkdir "$test_dir/src"
echo hi > "$test_dir/src/f"
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -d "$test_dir/src:/a//b" "$test_img" > /dev/null 2>&1
e2fsck -fn "$test_img"
debugfs -R 'stat /a/b/f' "$test_img" 2>/dev/null | grep -q 'Inode:'
echo "  repeated slashes: PASS"
gen_cleanup

# A long -g path must produce the full ".blk" filename, not a truncated one
# (the old fixed 255-byte buffer plus a too-small snprintf size truncated it,
# and the portable vsprintf fallback could overflow the stack).
echo "Testing -g long path block-map filename"
gen_setup
longname=$(printf 'a%.0s' $(seq 1 200))
mkdir "$test_dir/src"
echo x > "$test_dir/src/$longname"
./genext2fs -B 1024 -b 100 -N 32 -m 0 -f -d "$test_dir/src" "$test_img" > /dev/null 2>&1
rm -f ./*.blk
./genext2fs -x "$test_img" -g "/$longname" out.img > /dev/null 2>&1
# leading '/' becomes '_'; the .blk file is written to the current directory
blk=$(ls ./*.blk 2>/dev/null | head -1)
rm -f ./*.blk out.img
if [ -z "$blk" ]; then echo "  -g long path: FAIL (no .blk created)"; exit 1; fi
case "$blk" in
	*.blk) ;;
	*) echo "  -g long path: FAIL (truncated suffix: $blk)"; exit 1;;
esac
echo "  -g long path: PASS"
gen_cleanup

# Extending a directory that has an xattr block used to drop the xattr
# block from i_blocks, so later walks stopped a block early and fsck
# reported errors. Requires host xattr support.
echo "Testing directory growth with an xattr block"
gen_setup
if command -v setfattr >/dev/null 2>&1 && setfattr -n user.t -v v "$test_dir" 2>/dev/null; then
	mkdir -p "$test_dir/tree/sub"
	setfattr -n user.dirattr -v dirval "$test_dir/tree/sub"
	for i in 1 2 3; do echo "f$i" > "$test_dir/tree/sub/file$i"; done
	./genext2fs -B 1024 -m 0 -N 64 -b 300 -f -X -d "$test_dir/tree" "$test_dir/stage1.img" > /dev/null 2>&1
	mkdir -p "$test_dir/more/sub"
	for i in $(seq 1 40); do echo x > "$test_dir/more/sub/$(printf 'longfilename%03d' $i)"; done
	./genext2fs -x "$test_dir/stage1.img" -d "$test_dir/more/sub:/sub" "$test_img" > /dev/null 2>&1
	e2fsck -fn "$test_img"
	# 2 data blocks + 1 xattr block = 3 blocks = 6 sectors (1024-byte blocks)
	debugfs -R 'stat /sub' "$test_img" 2>/dev/null | grep -q 'Blockcount: 6'
	debugfs -R 'stat /sub/longfilename040' "$test_img" 2>/dev/null | grep -q 'Inode:'
	echo "  directory growth with xattr: PASS"
else
	echo "  directory growth with xattr: SKIP (no host xattr support)"
fi
gen_cleanup

# Without -f/-t, entries added to a starting image used ctime 0xffffffff.
echo "Testing default timestamp when updating a starting image"
gen_setup
./genext2fs -B 1024 -m 0 -N 32 -b 60 -f "$test_dir/start.img"
mkdir "$test_dir/add"
echo hi > "$test_dir/add/f"
SOURCE_DATE_EPOCH=1000000000 ./genext2fs -x "$test_dir/start.img" -d "$test_dir/add" "$test_dir/out.img" > /dev/null 2>&1
e2fsck -fn "$test_dir/out.img"
if ! debugfs -R 'stat /f' "$test_dir/out.img" 2>/dev/null | grep -q 'ctime: 0x3b9aca00'; then
	echo "  default -x timestamp: FAIL"
	exit 1
fi
echo "  default -x timestamp: PASS"
gen_cleanup

# -t 4294967295 used to collide with the -1 "unset" sentinel and was
# replaced by the current time / SOURCE_DATE_EPOCH.
echo "Testing maximum -t timestamp"
gen_setup
SOURCE_DATE_EPOCH=0 ./genext2fs -t 4294967295 -B 1024 -b 100 -N 32 -m 0 "$test_img" > /dev/null 2>&1
# Check s_wtime at byte 48 of the superblock (which starts at byte 1024).
# dumpe2fs built with signed 32-bit time_t displays 0xffffffff as 1969.
timestamp_bytes=$(od -An -tx1 -j $((1024 + 48)) -N 4 "$test_img" | tr -d '[:space:]')
if [ "$timestamp_bytes" != ffffffff ]; then
	echo "  -t 4294967295: FAIL (s_wtime bytes: $timestamp_bytes)"
	exit 1
fi
echo "  -t 4294967295: PASS"
gen_cleanup

# A crafted superblock must not cause a division by zero or reads past the
# input file when loading a starting image.
echo "Testing superblock geometry validation"
gen_setup
./genext2fs -B 1024 -m 0 -N 32 -b 60 -f "$test_dir/start.img"
mkdir "$test_dir/add"
echo hi > "$test_dir/add/f"
mkbad() { # name offset bytes
	cp "$test_dir/start.img" "$test_dir/$1.img"
	printf "$3" | dd of="$test_dir/$1.img" bs=1 seek=$((1024 + $2)) conv=notrunc 2>/dev/null
}
mkbad bpg0 32 '\000\000\000\000'
mkbad ipg0 40 '\000\000\000\000'
mkbad bigblocks 4 '\100\102\017\000'
for t in bpg0 ipg0 bigblocks; do
	if ./genext2fs -x "$test_dir/$t.img" -d "$test_dir/add" "$test_dir/out.img" > "$test_dir/log" 2>&1; then
		echo "  bad superblock $t: FAIL (unexpected success)"
		exit 1
	fi
	if ! grep -q 'invalid\|smaller than' "$test_dir/log"; then
		cat "$test_dir/log"
		echo "  bad superblock $t: FAIL (wrong diagnostic)"
		exit 1
	fi
done
echo "  superblock geometry: PASS"
gen_cleanup

# A device table count smaller than start used to underflow stats->ninodes.
echo "Testing device table start greater than count"
gen_setup
printf '/dev/z c 600 0 0 1 0 5 1 2\n' > "$test_dir/devices"
./genext2fs -B 1024 -m 0 -f -D "$test_dir/devices" "$test_img" > "$test_dir/log" 2>&1
if grep -q 'too few inodes' "$test_dir/log"; then
	cat "$test_dir/log"
	echo "  device table start > count: FAIL"
	exit 1
fi
e2fsck -fn "$test_img"
echo "  device table start > count: PASS"
gen_cleanup

# Numbered device names with large indices used to be truncated by an
# undersized buffer and a too-small snprintf size.
# Cross into ten digits while keeping all fields within 32-bit unsigned long.
echo "Testing device table large numbered indices"
gen_setup
mkdir -p "$test_dir/root/dev"
printf '/dev/d c 600 0 0 1 0 999999999 1 1000000001\n' > "$test_dir/devices"
./genext2fs -B 1024 -m 0 -N 64 -b 200 -f -d "$test_dir/root" -D "$test_dir/devices" "$test_img" > /dev/null 2>&1
e2fsck -fn "$test_img"
debugfs -R 'stat /dev/d999999999' "$test_img" 2>/dev/null | grep -q 'Type: character'
debugfs -R 'stat /dev/d1000000000' "$test_img" 2>/dev/null | grep -q 'Type: character'
echo "  device table large indices: PASS"
gen_cleanup

# Numbered device minors must be minor + (i - start) * increment, as in
# mtd-utils; the old minor + (i * increment - start) gave wrong values for
# increment != 1 and underflowed for increment == 0.
echo "Testing device table minor increment formula"
gen_setup
mkdir -p "$test_dir/root/dev"
printf '/dev/x c 600 0 0 1 10 5 2 7\n/dev/y c 600 0 0 1 20 3 0 5\n' > "$test_dir/devices"
./genext2fs -B 1024 -m 0 -N 64 -b 200 -f -d "$test_dir/root" -D "$test_dir/devices" "$test_img" > /dev/null 2>&1
e2fsck -fn "$test_img"
debugfs -R 'stat /dev/x5' "$test_img" 2>/dev/null | grep -q 'Device major/minor number: 01:10'
debugfs -R 'stat /dev/x6' "$test_img" 2>/dev/null | grep -q 'Device major/minor number: 01:12'
debugfs -R 'stat /dev/y3' "$test_img" 2>/dev/null | grep -q 'Device major/minor number: 01:20'
echo "  device table minor formula: PASS"
gen_cleanup

echo "Testing extra free blocks with automatic sizing"
gen_setup
dd if=/dev/zero of="$test_dir/content" bs=1024 count=100 2>/dev/null
./genext2fs -m 0 -f -d "$test_dir" "$test_img"
base_free=$(dumpe2fs -h "$test_img" 2>/dev/null | sed -n 's/^Free blocks: *//p')
for extra in 100 +100%; do
	./genext2fs -m 0 -f -r "$extra" -d "$test_dir" "$test_img"
	e2fsck -fn "$test_img"
	free=$(dumpe2fs -h "$test_img" 2>/dev/null | sed -n 's/^Free blocks: *//p')
	[ "$free" -ge "$((base_free + 100))" ]
done
for extra in -1 5garbage 999999999999999999999999; do
	if ./genext2fs -r "$extra" "$test_img" 2>/dev/null; then exit 1; fi
done
if ./genext2fs -b 100 -r 1 "$test_img" 2>/dev/null; then exit 1; fi
gen_cleanup

gen_setup
for i in $(seq 1 100); do : > "$test_dir/file$i"; done
echo "Testing inode accounting before automatic block sizing"
./genext2fs -m 0 -N 16 -d "$test_dir" "$test_img"
e2fsck -fn "$test_img"
./genext2fs -m 0 -r 1000 -i 4096 -d "$test_dir" "$test_img"
e2fsck -fn "$test_img"
free=$(dumpe2fs -h "$test_img" 2>/dev/null | sed -n 's/^Free blocks: *//p')
[ "$free" -ge 1000 ]
gen_cleanup

echo "Testing timestamp normalization"
gen_setup
mkdir "$test_dir/tree"
echo content > "$test_dir/tree/file"
ln -s file "$test_dir/tree/link"
echo '/device p 600 0 0' > "$test_dir/devices"
for input in directory tar; do
	for date in 200101010000 202012312359; do
		TZ=UTC touch -h -t "$date" "$test_dir/tree/file" "$test_dir/tree/link" "$test_dir/devices"
		if [ "$input" = tar ]; then
			tar --format=gnu -cf "$test_dir/input.tar" -C "$test_dir/tree" .
			set -- -a "$test_dir/input.tar"
		else
			set -- -d "$test_dir/tree"
		fi
		SOURCE_DATE_EPOCH=42 ./genext2fs -b 100 -t 1234567890 -f "$@" -D "$test_dir/devices" "$test_img"
		e2fsck -fn "$test_img"
		for path in / /file /link /device; do
			[ "$(debugfs -R "stat $path" "$test_img" 2>/dev/null | grep -c '0x499602d2')" -eq 3 ]
		done
		if [ "$date" = 200101010000 ]; then
			cp "$test_img" "$test_dir/first.img"
		else
			cmp "$test_img" "$test_dir/first.img"
		fi
	done
done
gen_cleanup

echo "Testing explicit 32-bit ownership"
gen_setup
mkdir "$test_dir/tree"
echo content > "$test_dir/tree/file"
ln "$test_dir/tree/file" "$test_dir/tree/hardlink"
ln -s file "$test_dir/tree/link"
echo '/device p 600 12 34' > "$test_dir/devices"
tar --format=gnu -cf "$test_dir/input.tar" -C "$test_dir/tree" .
for input in directory tar; do
	if [ "$input" = tar ]; then set -- -a "$test_dir/input.tar";
	else set -- -d "$test_dir/tree"; fi
	./genext2fs -b 100 -u 70000 -G 80000 -U "$@" -D "$test_dir/devices" "$test_img"
	e2fsck -fn "$test_img"
	for path in / /lost+found /file /hardlink /link /device; do
		debugfs -R "stat $path" "$test_img" 2>/dev/null | grep -q 'User: *70000 *Group: *80000'
	done
done
./genext2fs -b 100 -u 70000 -D "$test_dir/devices" "$test_img"
debugfs -R 'stat /device' "$test_img" 2>/dev/null | grep -q 'User: *70000 *Group: *34'
for option in -u -G; do
	for value in -1 4294967295 bad; do
		if ./genext2fs "$option" "$value" "$test_img" 2>/dev/null; then exit 1; fi
	done
done
gen_cleanup

echo "Testing directory-entry file types and starting-image conversion"
gen_setup
mkdir "$test_dir/tree" "$test_dir/tree/subdir"
echo content > "$test_dir/tree/file"
ln "$test_dir/tree/file" "$test_dir/tree/hardlink"
ln -s file "$test_dir/tree/link"
cat > "$test_dir/devices" <<'EOF'
/fifo p 600 0 0
/socket s 600 0 0
/char c 600 0 0 1 3
/block b 600 0 0 7 0
EOF
for blocksz in 1024 2048 4096; do
	./genext2fs -B "$blocksz" -b 100 -N 40 -f -d "$test_dir/tree" -D "$test_dir/devices" "$test_dir/base.img"
	for mode in new convert; do
		if [ "$mode" = new ]; then
			./genext2fs -B "$blocksz" -b 100 -N 40 -F -f -d "$test_dir/tree" -D "$test_dir/devices" "$test_img"
		else
			./genext2fs -F -x "$test_dir/base.img" "$test_img"
		fi
		e2fsck -fn "$test_img"
		debugfs -R 'ls -l /' "$test_img" > "$test_dir/list" 2>/dev/null
		for pair in 'file:1' 'hardlink:1' 'subdir:2' 'char:3' 'block:4' 'fifo:5' 'socket:6' 'link:7'; do
			grep -q "(${pair#*:}).* ${pair%:*}\$" "$test_dir/list"
		done
	done
	# A typed starting image must keep its feature and type new entries.
	echo '/added f 600 0 0' > "$test_dir/added"
	./genext2fs -x "$test_img" -D "$test_dir/added" "$test_dir/updated.img"
	e2fsck -fn "$test_dir/updated.img"
	debugfs -R 'ls -l /' "$test_dir/updated.img" 2>/dev/null | grep -q '(1).* added$'
done
gen_cleanup

echo "Testing internal journals"
gen_setup
for blocksz in 1024 2048 4096; do
	for journal in default explicit; do
		if [ "$journal" = default ]; then set -- -j; else set -- -J 2048; fi
		./genext2fs -B "$blocksz" -z -f -F "$@" "$test_img"
		e2fsck -fn "$test_img"
		dumpe2fs -h "$test_img" 2>/dev/null | grep -q '^Filesystem features:.*has_journal'
		debugfs -R 'stat <8>' "$test_img" 2>/dev/null | grep -q 'Type: regular'
		./genext2fs -x "$test_img" "$test_dir/reloaded.img"
		e2fsck -fn "$test_dir/reloaded.img"
	done
done
for blocks in 0 1023 999999999; do
	if ./genext2fs -J "$blocks" "$test_img" 2>/dev/null; then exit 1; fi
done
if ./genext2fs -j -b 100 "$test_img" 2>/dev/null; then exit 1; fi
debugfs -w -R 'ssv feature_incompat 4' "$test_img" 2>/dev/null
if ./genext2fs -x "$test_img" "$test_dir/recovery.img" 2>/dev/null; then exit 1; fi
gen_cleanup

echo "Testing resize reservations"
gen_setup
mkdir "$test_dir/tree"
echo preserved > "$test_dir/tree/file"
for blocksz in 1024 2048 4096; do
	./genext2fs -B "$blocksz" -b 20000 -R 8 -j -F -f -d "$test_dir/tree" "$test_img"
	e2fsck -fn "$test_img"
	dumpe2fs -h "$test_img" 2>/dev/null | grep -q '^Reserved GDT blocks: *8$'
	./genext2fs -x "$test_img" "$test_dir/reloaded.img"
	e2fsck -fn "$test_dir/reloaded.img"
	if command -v resize2fs >/dev/null 2>&1; then
		resize2fs "$test_img" 300000
		e2fsck -fn "$test_img"
		[ "$(debugfs -R 'cat /file' "$test_img" 2>/dev/null)" = preserved ]
	else
		echo 'SKIP growth test (resize2fs not found)'
	fi
	# Maximum reservation exercises the wraparound of GDT pointer indices.
	./genext2fs -B "$blocksz" -R "$((blocksz / 4))" -m 0 -f -v "$test_img" > "$test_dir/verbose"
	e2fsck -fn "$test_img"
done
if ./genext2fs -B 1024 -R 257 "$test_img" 2>/dev/null; then exit 1; fi
if ./genext2fs -R 0 "$test_img" 2>/dev/null; then exit 1; fi
gen_cleanup

# Extended attribute tests - skip if setfattr/getfattr not available
if command -v setfattr >/dev/null 2>&1 && command -v getfattr >/dev/null 2>&1; then
	echo "Testing extended attributes (xattr) support"
	gen_setup
	cd $test_dir
	echo "hello" > testfile1
	echo "world" > testfile2
	mkdir subdir
	echo "nested" > subdir/nested
	# set xattrs (user. namespace works without root)
	setfattr -n user.myattr -v "myvalue" testfile1
	setfattr -n user.tag -v "important" testfile1
	setfattr -n user.label -v "data" testfile2
	setfattr -n user.dirattr -v "dirval" subdir
	setfattr -n user.deep -v "nested_val" subdir/nested
	TZ=UTC-11 touch -t 200502070321.43 testfile1 testfile2 subdir/nested subdir .
	cd ..
	./genext2fs -X -B 1024 -N 32 -b 300 -d $test_dir -f -o Linux $test_img
	# e2fsck must pass cleanly
	if e2fsck -fn $test_img > /dev/null 2>&1; then
		echo "  e2fsck: PASS"
	else
		echo "  e2fsck: FAIL"
		exit 1
	fi
	# verify individual xattr values via debugfs
	xattr_pass=true
	val=$(debugfs -R "ea_get -V testfile1 user.myattr" $test_img 2>/dev/null)
	if [ "$val" = "myvalue" ]; then echo "  user.myattr: PASS"; else echo "  user.myattr: FAIL (got '$val')"; xattr_pass=false; fi
	val=$(debugfs -R "ea_get -V testfile1 user.tag" $test_img 2>/dev/null)
	if [ "$val" = "important" ]; then echo "  user.tag: PASS"; else echo "  user.tag: FAIL (got '$val')"; xattr_pass=false; fi
	val=$(debugfs -R "ea_get -V testfile2 user.label" $test_img 2>/dev/null)
	if [ "$val" = "data" ]; then echo "  user.label: PASS"; else echo "  user.label: FAIL (got '$val')"; xattr_pass=false; fi
	val=$(debugfs -R "ea_get -V subdir user.dirattr" $test_img 2>/dev/null)
	if [ "$val" = "dirval" ]; then echo "  user.dirattr: PASS"; else echo "  user.dirattr: FAIL (got '$val')"; xattr_pass=false; fi
	val=$(debugfs -R "ea_get -V subdir/nested user.deep" $test_img 2>/dev/null)
	if [ "$val" = "nested_val" ]; then echo "  user.deep: PASS"; else echo "  user.deep: FAIL (got '$val')"; xattr_pass=false; fi
	if $xattr_pass; then echo "  xattr values: PASS"; else echo "  xattr values: FAIL"; exit 1; fi
	gen_cleanup

	# Test xattr with auto-size (-b 0) to verify block counting
	echo "Testing xattr with auto block calculation"
	gen_setup
	cd $test_dir
	for i in $(seq 1 20); do
		echo "file $i" > "file$i"
		setfattr -n user.num -v "val$i" "file$i"
	done
	TZ=UTC-11 touch -t 200502070321.43 file* .
	cd ..
	./genext2fs -X -B 1024 -N 40 -b 0 -d $test_dir -f -o Linux $test_img
	if e2fsck -fn $test_img > /dev/null 2>&1; then
		echo "  auto-size e2fsck: PASS"
	else
		echo "  auto-size e2fsck: FAIL"
		exit 1
	fi
	gen_cleanup

	# Values that do not fit in a single xattr block must be skipped
	# rather than wrapping the value offset and corrupting memory.
	echo "Testing oversized xattr values"
	gen_setup
	cd $test_dir
	echo "hello" > bigattr
	bigval=$(head -c 600 /dev/zero | tr '\0' A)
	setfattr -n user.big1 -v "$bigval" bigattr
	setfattr -n user.big2 -v "$bigval" bigattr
	cd ..
	./genext2fs -X -B 1024 -N 32 -b 100 -d $test_dir -f $test_img 2>/dev/null
	if e2fsck -fn $test_img > /dev/null 2>&1; then
		echo "  oversized xattr: PASS"
	else
		echo "  oversized xattr: FAIL"
		exit 1
	fi
	gen_cleanup

	# A directory with xattrs must still accept entries added by a
	# later layer (the xattr block used to be miscounted as data).
	echo "Testing directory growth with xattrs"
	gen_setup
	mkdir -p "$test_dir/l1/sub" "$test_dir/l2/sub"
	echo a > "$test_dir/l1/sub/a"
	echo b > "$test_dir/l2/sub/b"
	setfattr -n user.attr -v "val" "$test_dir/l1/sub"
	./genext2fs -X -B 1024 -N 32 -b 100 -d "$test_dir/l1" -d "$test_dir/l2" "$test_img" 2>/dev/null
	if e2fsck -fn "$test_img" > /dev/null 2>&1 && \
	   [ "$(debugfs -R 'cat /sub/b' "$test_img" 2>/dev/null)" = "b" ]; then
		echo "  dir growth with xattr: PASS"
	else
		echo "  dir growth with xattr: FAIL"
		exit 1
	fi
	gen_cleanup

	# A tar archive with xattrs must not copy them unless -X is given.
	if tar --xattrs --format=pax -cf /dev/null -T /dev/null 2>/dev/null; then
		echo "Testing tar xattrs honor -X"
		gen_setup
		mkdir "$test_dir/tree"
		echo hi > "$test_dir/tree/f"
		setfattr -n user.tarattr -v "tarval" "$test_dir/tree/f"
		tar --xattrs --format=pax -cf "$test_dir/in.tar" -C "$test_dir/tree" .
		./genext2fs -B 1024 -N 32 -b 100 -f -a "$test_dir/in.tar" "$test_img" 2>/dev/null
		if debugfs -R 'stat f' "$test_img" 2>/dev/null | grep -q 'user.tarattr'; then
			echo "  tar xattr without -X: FAIL"
			exit 1
		else
			echo "  tar xattr without -X: PASS"
		fi
		# Compressed tar input only works with the libarchive backend; use
		# it to detect that backend and also check the positive -X case.
		if command -v gzip >/dev/null 2>&1; then
			gzip -c "$test_dir/in.tar" > "$test_dir/in.tar.gz"
			if ./genext2fs -B 1024 -N 32 -b 100 -f -a "$test_dir/in.tar.gz" "$test_img" 2>/dev/null; then
				./genext2fs -B 1024 -N 32 -b 100 -X -f -a "$test_dir/in.tar" "$test_img" 2>/dev/null
				if [ "$(debugfs -R 'ea_get -V f user.tarattr' "$test_img" 2>/dev/null)" = "tarval" ] && \
				   e2fsck -fn "$test_img" >/dev/null 2>&1; then
					echo "  tar xattr with -X: PASS"
				else
					echo "  tar xattr with -X: FAIL"
					exit 1
				fi
			else
				echo "  tar xattr with -X: SKIP (built-in tar reader)"
			fi
		fi
		gen_cleanup
	fi
else
	echo "SKIP xattr tests (setfattr/getfattr not found)"
fi

# ---- Starting image (-x): load existing image and add more content ----
echo "Testing starting image (-x)"
gen_setup
mkdir -p $test_dir/dir1
echo "original" > $test_dir/dir1/file1.txt
TZ=UTC-11 touch -t 200502070321.43 $test_dir/dir1/file1.txt $test_dir/dir1 $test_dir
./genext2fs -B 1024 -N 32 -b 200 -d $test_dir -f -o Linux t_base.img
gen_cleanup
gen_setup
mkdir -p $test_dir/dir2
echo "added" > $test_dir/dir2/file2.txt
TZ=UTC-11 touch -t 200502070321.43 $test_dir/dir2/file2.txt $test_dir/dir2 $test_dir
./genext2fs -x t_base.img -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
v1=$(debugfs -R "cat dir1/file1.txt" $test_img 2>/dev/null)
v2=$(debugfs -R "cat dir2/file2.txt" $test_img 2>/dev/null)
if [ "$v1" = "original" ] && [ "$v2" = "added" ]; then
	echo "  contents: PASS"
else
	echo "  contents: FAIL (got '$v1' and '$v2')"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
rm -f t_base.img
gen_cleanup

# ---- Holes/sparse files (-z) ----
echo "Testing sparse file support (-z)"
gen_setup
dd if=/dev/zero bs=1024 count=20 of=$test_dir/sparse_candidate 2>/dev/null
echo "header data here" | dd of=$test_dir/sparse_candidate bs=1 count=17 conv=notrunc 2>/dev/null
TZ=UTC-11 touch -t 200502070321.43 $test_dir/sparse_candidate $test_dir
./genext2fs -B 1024 -N 16 -b 100 -d $test_dir -f -o Linux t_noz.img
./genext2fs -B 1024 -N 16 -b 100 -z -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
blocks_noz=$(stat -c%b t_noz.img)
blocks_z=$(stat -c%b $test_img)
if [ "$blocks_z" -lt "$blocks_noz" ]; then
	echo "  sparse output: PASS ($blocks_noz -> $blocks_z 512-byte blocks)"
else
	echo "  sparse output: FAIL (expected fewer blocks, got $blocks_noz vs $blocks_z)"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
rm -f t_noz.img
gen_cleanup

# ---- Fill value (-e) ----
echo "Testing fill value (-e 255)"
gen_setup
echo "small" > $test_dir/tiny.txt
TZ=UTC-11 touch -t 200502070321.43 $test_dir/tiny.txt $test_dir
./genext2fs -B 1024 -N 16 -b 32 -d $test_dir -e 255 -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
# The last block should be unallocated and filled with 0xff
last_block_bytes=$(od -A n -t x1 -j $((31 * 1024)) -N 1024 $test_img | tr -d ' \n')
expected=$(printf '%0.s ff' $(seq 1 1024) | tr -d ' ')
# Simplify: just check that it does NOT contain any 00 bytes
zeros=$(od -A n -t x1 -j $((31 * 1024)) -N 1024 $test_img | tr -s ' ' '\n' | grep -c '^00$' || true)
if [ "$zeros" -eq 0 ]; then
	echo "  fill value: PASS"
else
	echo "  fill value: FAIL ($zeros zero bytes in last block)"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Volume label (-L) ----
echo "Testing volume label (-L)"
gen_setup
TZ=UTC-11 touch -t 200502070321.43 $test_dir
./genext2fs -B 1024 -N 16 -b 32 -d $test_dir -L "MYVOLUME" -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
label=$(dumpe2fs -h $test_img 2>/dev/null | sed -n 's/^Filesystem volume name: *//p')
if [ "$label" = "MYVOLUME" ]; then
	echo "  label: PASS"
else
	echo "  label: FAIL (got '$label')"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Hardlinks ----
echo "Testing hardlinks"
gen_setup
echo "shared content" > $test_dir/original.txt
ln $test_dir/original.txt $test_dir/hardlink1.txt
ln $test_dir/original.txt $test_dir/hardlink2.txt
TZ=UTC-11 touch -t 200502070321.43 $test_dir/original.txt $test_dir
./genext2fs -B 1024 -N 32 -b 100 -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
ino1=$(debugfs -R "stat original.txt" $test_img 2>/dev/null | sed -n 's/^Inode: *\([0-9]*\).*/\1/p')
ino2=$(debugfs -R "stat hardlink1.txt" $test_img 2>/dev/null | sed -n 's/^Inode: *\([0-9]*\).*/\1/p')
ino3=$(debugfs -R "stat hardlink2.txt" $test_img 2>/dev/null | sed -n 's/^Inode: *\([0-9]*\).*/\1/p')
links=$(debugfs -R "stat original.txt" $test_img 2>/dev/null | grep -o 'Links: [0-9]*' | awk '{print $2}')
if [ "$ino1" = "$ino2" ] && [ "$ino2" = "$ino3" ] && [ "$links" = "3" ]; then
	echo "  shared inode ($ino1) with 3 links: PASS"
else
	echo "  hardlinks: FAIL (inodes $ino1/$ino2/$ino3, links=$links)"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Deep directory nesting (20 levels) ----
echo "Testing deep directory nesting (20 levels)"
gen_setup
deep=$test_dir
for i in $(seq 1 20); do deep="$deep/level$i"; done
mkdir -p "$deep"
echo "deep content" > "$deep/deepfile.txt"
TZ=UTC-11 touch -t 200502070321.43 "$deep/deepfile.txt"
p=$test_dir
for i in $(seq 20 -1 1); do
	p2=$test_dir; for j in $(seq 1 $i); do p2="$p2/level$j"; done
	TZ=UTC-11 touch -t 200502070321.43 "$p2"
done
TZ=UTC-11 touch -t 200502070321.43 $test_dir
./genext2fs -B 1024 -N 64 -b 200 -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
deeppath="level1/level2/level3/level4/level5/level6/level7/level8/level9/level10"
deeppath="$deeppath/level11/level12/level13/level14/level15/level16/level17/level18/level19/level20/deepfile.txt"
val=$(debugfs -R "cat $deeppath" $test_img 2>/dev/null)
if [ "$val" = "deep content" ]; then
	echo "  deep file: PASS"
else
	echo "  deep file: FAIL (got '$val')"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Long filenames (255 characters) ----
echo "Testing long filenames (255 chars)"
gen_setup
longname=$(printf '%251s' '' | tr ' ' A).txt
echo "long name content" > "$test_dir/$longname"
TZ=UTC-11 touch -t 200502070321.43 "$test_dir/$longname" $test_dir
./genext2fs -B 1024 -N 16 -b 100 -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
val=$(debugfs -R "cat $longname" $test_img 2>/dev/null)
if [ "$val" = "long name content" ]; then
	echo "  long filename: PASS"
else
	echo "  long filename: FAIL (got '$val')"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Colons in paths (-d dir:/subpath) ----
echo "Testing destination path (-d dir:/subpath)"
gen_setup
echo "installed file" > $test_dir/myfile.txt
TZ=UTC-11 touch -t 200502070321.43 $test_dir/myfile.txt $test_dir
./genext2fs -B 1024 -N 32 -b 200 -d "$test_dir:/usr/local/share" -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
val=$(debugfs -R "cat /usr/local/share/myfile.txt" $test_img 2>/dev/null)
if [ "$val" = "installed file" ]; then
	echo "  destination path: PASS"
else
	echo "  destination path: FAIL (got '$val')"; pass=false
fi
# Also test with auto-size (-b 0) to verify stats accounting
./genext2fs -B 1024 -N 32 -b 0 -d "$test_dir:/opt/data" -f -o Linux $test_img
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  auto-size e2fsck: FAIL"; pass=false
fi
val=$(debugfs -R "cat /opt/data/myfile.txt" $test_img 2>/dev/null)
if [ "$val" = "installed file" ]; then
	echo "  auto-size destination: PASS"
else
	echo "  auto-size destination: FAIL (got '$val')"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Many small files (inode pressure) ----
echo "Testing many small files (200 files in 10 dirs)"
gen_setup
for d in $(seq 1 10); do
	mkdir "$test_dir/dir$d"
	for f in $(seq 1 20); do
		echo "content $d/$f" > "$test_dir/dir$d/file$f.txt"
	done
done
TZ=UTC-11 find $test_dir -exec touch -h -t 200502070321.43 {} +
./genext2fs -B 1024 -b 0 -d $test_dir -f -o Linux $test_img
pass=true
if ! e2fsck -fn $test_img > /dev/null 2>&1; then
	echo "  e2fsck: FAIL"; pass=false
fi
# Spot-check a few files
for check in "dir1/file1.txt:content 1/1" "dir5/file10.txt:content 5/10" "dir10/file20.txt:content 10/20"; do
	path="${check%%:*}"
	expected="${check#*:}"
	val=$(debugfs -R "cat $path" $test_img 2>/dev/null)
	if [ "$val" = "$expected" ]; then
		echo "  $path: PASS"
	else
		echo "  $path: FAIL (got '$val')"; pass=false
	fi
done
# Verify total file count via dumpe2fs (should be at least 200 files + 10 dirs + root + lost+found + reserved)
used_inodes=$(dumpe2fs -h $test_img 2>/dev/null | sed -n 's/^Inode count: *//p')
if [ "$used_inodes" -ge 212 ]; then
	echo "  inode count ($used_inodes): PASS"
else
	echo "  inode count ($used_inodes): FAIL (expected >= 212)"; pass=false
fi
$pass && echo "PASS" || { echo "FAIL"; exit 1; }
gen_cleanup

# ---- Inode-driven block groups ----
# A large inode count forces more groups than the block count alone would,
# and the inode table must still fit in every group.
echo "Testing inode-driven group geometry"
gen_setup
mkdir "$test_dir/tree"
for i in $(seq 1 100); do : > "$test_dir/tree/f$i"; done
./genext2fs -B 1024 -m 0 -N 20000 -d "$test_dir/tree" -f "$test_img"
if e2fsck -fn "$test_img" > /dev/null 2>&1; then
	echo "  inode-driven groups: PASS"
else
	echo "  inode-driven groups: FAIL"
	exit 1
fi
gen_cleanup

# ---- Block sizes 2048/4096 (-B) ----
# Exercises the corrected GRP_GROUP_OF_BLOCK/GRP_BBM_OFFSET macros and
# free_blk for filesystems where s_first_data_block == 0.
echo "Testing block sizes 2048 and 4096 (-B)"
for blocksz in 2048 4096; do
	gen_setup
	mkdir -p $test_dir/subdir
	echo "hello $blocksz" > $test_dir/file1.txt
	echo "world $blocksz" > $test_dir/subdir/file2.txt
	TZ=UTC-11 touch -t 200502070321.43 $test_dir/file1.txt $test_dir/subdir/file2.txt $test_dir/subdir $test_dir
	./genext2fs -B $blocksz -N 32 -b 200 -d $test_dir -f -o Linux $test_img
	pass=true
	if ! e2fsck -fn $test_img > /dev/null 2>&1; then
		echo "  -B $blocksz e2fsck: FAIL"; pass=false
	fi
	v1=$(debugfs -R "cat file1.txt" $test_img 2>/dev/null)
	v2=$(debugfs -R "cat subdir/file2.txt" $test_img 2>/dev/null)
	if [ "$v1" = "hello $blocksz" ] && [ "$v2" = "world $blocksz" ]; then
		echo "  -B $blocksz contents: PASS"
	else
		echo "  -B $blocksz contents: FAIL (got '$v1' / '$v2')"; pass=false
	fi
	$pass && echo "-B $blocksz: PASS" || { echo "-B $blocksz: FAIL"; exit 1; }
	gen_cleanup
done
