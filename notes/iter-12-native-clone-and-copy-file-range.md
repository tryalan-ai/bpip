# Iter 12 — Cross-Platform Native Tree Cloner (`clonefile` / `FICLONE` / `copy_file_range` + `futimens`)

## Diagnosis
- On Linux (ext4/btrfs/xfs), `FastClone.None` fell back to Blood-level recursive directory walking, allocating `Vec<DirEntry>`, `String` paths, and `Vec<u8>` file buffers for every single file in `unpacked-v3` (20 MB of userspace read+write copies on `trio.lock.txt`).
- Even on macOS, when merging into an existing namespace directory (e.g. `sphinxcontrib/`) or overwriting an existing file on upgrade, `clone_or_merge_entry` fell back to Blood-level recursion and file copies.
- Neither path preserved nanosecond `mtime` on copies, which is required for pre-compiled `.pyc` bytecode caching (Iter 13) to remain valid across both macOS and Linux.

## Changes Made
1. **`native/bpip_clone.c` (`bpip_clone_or_merge_tree`)**:
   - **macOS**: Single-syscall APFS `clonefile(2)` for whole directories and files; when `dst` exists (PEP 420 namespace directories or file overwrites), recurses in C with stack path buffers (zero heap allocations) and unlinks+`clonefile`s files for instant CoW replacement, falling back to `fcopyfile(COPYFILE_DATA)` + `futimens` across filesystems.
   - **Linux**: Tries `ioctl(dst_fd, FICLONE, src_fd)` for true zero-copy CoW reflinks on btrfs/xfs/overlayfs, falls back to in-kernel `copy_file_range(2)` on ext4 (zero userspace buffer copy, 100% cache-safe — never mutates cached files), and preserves both executable bits (`fchmod`) and exact nanosecond mtimes (`futimens`).
2. **`fast_clone.blood`, `package.blood`, `main.blood`, `install_tests.blood`**:
   - Unified `DarwinClone` + `FastClone.Darwin` + `FastClone.None` into a single cross-platform `NativeClone` + `FastClone.Native` service across macOS and Linux.

## Verification
- `blood check`, `blood test` (47/47 including all namespace-merge, overwrite, and cache-immutability tests), `blood lint` (0 warnings), `blood build bpip.main -o ./bpip`.
- Warm `install requests (5p)`: **11.1 ms** (**7.30x faster than `uv`**), 7.6 MiB RSS.
- Preserves exact nanosecond `mtime` on both macOS and Linux, unlocking Iter 13 cached pre-compiled `.pyc` bytecode!
