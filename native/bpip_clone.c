#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <copyfile.h>
#include <sys/clonefile.h>
#elif defined(__linux__)
#include <linux/fs.h>
#include <stdatomic.h>
#include <sys/ioctl.h>
#endif

#if defined(__linux__) && defined(FICLONE)
/* Lock-free per-(src_dev,dst_dev) cache so ext4 and other non-reflink filesystems
 * stop paying a failed FICLONE ioctl on every file. Concurrent clone trees may
 * race; duplicate slots are harmless and a full table simply skips caching. */
#define FICLONE_CACHE_SLOTS 32
#define FICLONE_UNKNOWN 0
#define FICLONE_SUPPORTED 1
#define FICLONE_UNSUPPORTED -1
#define FICLONE_PROBING 2

struct ficlone_cache_slot {
    atomic_ullong src_dev;
    atomic_ullong dst_dev;
    atomic_int state;
};

static struct ficlone_cache_slot ficlone_cache[FICLONE_CACHE_SLOTS];

static unsigned ficlone_cache_index(dev_t src_dev, dev_t dst_dev) {
    unsigned long long x = (unsigned long long)src_dev * 0x9e3779b97f4a7c15ULL;
    x ^= (unsigned long long)dst_dev + 0x9e3779b97f4a7c15ULL + (x << 6) + (x >> 2);
    return (unsigned)(x % FICLONE_CACHE_SLOTS);
}

static int ficlone_cache_lookup(dev_t src_dev, dev_t dst_dev) {
    unsigned start = ficlone_cache_index(src_dev, dst_dev);
    for (unsigned n = 0; n < FICLONE_CACHE_SLOTS; n++) {
        struct ficlone_cache_slot *slot = &ficlone_cache[(start + n) % FICLONE_CACHE_SLOTS];
        int state = atomic_load_explicit(&slot->state, memory_order_acquire);
        if (state == FICLONE_UNKNOWN) {
            return FICLONE_UNKNOWN;
        }
        /* A probing writer may still be storing src_dev/dst_dev. Do not read them. */
        if (state == FICLONE_PROBING) {
            continue;
        }
        if ((state == FICLONE_SUPPORTED || state == FICLONE_UNSUPPORTED) &&
            atomic_load_explicit(&slot->src_dev, memory_order_relaxed) == (unsigned long long)src_dev &&
            atomic_load_explicit(&slot->dst_dev, memory_order_relaxed) == (unsigned long long)dst_dev) {
            return state;
        }
    }
    return FICLONE_UNKNOWN;
}

static void ficlone_cache_store(dev_t src_dev, dev_t dst_dev, int state) {
    unsigned start = ficlone_cache_index(src_dev, dst_dev);
    for (unsigned n = 0; n < FICLONE_CACHE_SLOTS; n++) {
        struct ficlone_cache_slot *slot = &ficlone_cache[(start + n) % FICLONE_CACHE_SLOTS];
        int cur = atomic_load_explicit(&slot->state, memory_order_acquire);
        if (cur == FICLONE_UNKNOWN) {
            int expected = FICLONE_UNKNOWN;
            if (atomic_compare_exchange_strong_explicit(
                    &slot->state, &expected, FICLONE_PROBING,
                    memory_order_acq_rel, memory_order_acquire)) {
                atomic_store_explicit(&slot->src_dev, (unsigned long long)src_dev, memory_order_relaxed);
                atomic_store_explicit(&slot->dst_dev, (unsigned long long)dst_dev, memory_order_relaxed);
                atomic_store_explicit(&slot->state, state, memory_order_release);
                return;
            }
            cur = atomic_load_explicit(&slot->state, memory_order_acquire);
        }
        /* Never read src_dev/dst_dev while another thread is still publishing them. */
        if (cur == FICLONE_PROBING) {
            continue;
        }
        if ((cur == FICLONE_SUPPORTED || cur == FICLONE_UNSUPPORTED) &&
            atomic_load_explicit(&slot->src_dev, memory_order_relaxed) == (unsigned long long)src_dev &&
            atomic_load_explicit(&slot->dst_dev, memory_order_relaxed) == (unsigned long long)dst_dev) {
            atomic_store_explicit(&slot->state, state, memory_order_release);
            return;
        }
    }
}

static int ficlone_unsupported_errno(int err) {
    return err == EOPNOTSUPP || err == EXDEV || err == EINVAL || err == ENOTTY || err == EPERM;
}
#endif

static int copy_single_file(const char *src, const char *dst, const struct stat *st) {
#if defined(__APPLE__)
    if (clonefile(src, dst, 0) == 0) {
        return 0;
    }
    if (errno == EEXIST) {
        unlink(dst);
        if (clonefile(src, dst, 0) == 0) {
            return 0;
        }
    }
#endif

#if defined(__linux__)
    /* Fresh venvs have no dest yet: try link(2) first and only unlink on EEXIST,
     * matching the macOS clonefile replace path. A later open/copy still unlinks
     * dest so a failed hardlink never writes through an existing inode. */
    if (link(src, dst) == 0) {
        return 0;
    }
    if (errno == EEXIST) {
        if (unlink(dst) != 0 && errno != ENOENT) {
            return -errno;
        }
        if (link(src, dst) == 0) {
            return 0;
        }
    }
#endif

    int in_fd = open(src, O_RDONLY);
    if (in_fd < 0) return -errno;

    mode_t mode = (st->st_mode & 0777) ? (st->st_mode & 0777) : 0644;
    unlink(dst);
    int out_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out_fd < 0) {
        int e = errno;
        close(in_fd);
        return -e;
    }

    int copied = 0;
#if defined(__linux__) && defined(FICLONE)
    struct stat dst_st;
    int have_dst_st = fstat(out_fd, &dst_st) == 0;
    int ficlone_state = have_dst_st ? ficlone_cache_lookup(st->st_dev, dst_st.st_dev) : FICLONE_UNKNOWN;
    if (ficlone_state != FICLONE_UNSUPPORTED) {
        if (ioctl(out_fd, FICLONE, in_fd) == 0) {
            copied = 1;
            if (have_dst_st && ficlone_state == FICLONE_UNKNOWN) {
                ficlone_cache_store(st->st_dev, dst_st.st_dev, FICLONE_SUPPORTED);
            }
        } else if (have_dst_st && ficlone_unsupported_errno(errno)) {
            ficlone_cache_store(st->st_dev, dst_st.st_dev, FICLONE_UNSUPPORTED);
        }
    }
#endif

#if defined(__APPLE__)
    if (!copied) {
        if (fcopyfile(in_fd, out_fd, NULL, COPYFILE_DATA) == 0) {
            copied = 1;
        }
    }
#elif defined(__linux__)
    if (!copied && st->st_size > 0) {
        off_t rem = st->st_size;
        int cfr_ok = 1;
        while (rem > 0) {
            ssize_t n = copy_file_range(in_fd, NULL, out_fd, NULL, (size_t)rem, 0);
            if (n < 0) {
                if (errno == EINTR) continue;
                cfr_ok = 0;
                break;
            }
            if (n == 0) break;
            rem -= n;
        }
        if (cfr_ok && rem == 0) {
            copied = 1;
        } else {
            lseek(in_fd, 0, SEEK_SET);
            lseek(out_fd, 0, SEEK_SET);
            if (ftruncate(out_fd, 0) != 0) {
                /* best effort before buffered fallback */
            }
        }
    } else if (!copied && st->st_size == 0) {
        copied = 1;
    }
#endif

    if (!copied) {
        uint8_t buf[65536];
        for (;;) {
            ssize_t nr = read(in_fd, buf, sizeof(buf));
            if (nr < 0) {
                if (errno == EINTR) continue;
                int e = errno;
                close(out_fd);
                close(in_fd);
                return -e;
            }
            if (nr == 0) break;
            ssize_t off = 0;
            while (off < nr) {
                ssize_t nw = write(out_fd, buf + off, (size_t)(nr - off));
                if (nw < 0) {
                    if (errno == EINTR) continue;
                    int e = errno;
                    close(out_fd);
                    close(in_fd);
                    return -e;
                }
                off += nw;
            }
        }
    }

    if ((st->st_mode & 0111) != 0) {
        fchmod(out_fd, mode);
    }

    /* Preserve exact nanosecond mtime so cached pre-compiled .pyc headers remain 100% valid! */
    struct timespec times[2];
#if defined(__APPLE__)
    times[0] = st->st_atimespec;
    times[1] = st->st_mtimespec;
#else
    times[0] = st->st_atim;
    times[1] = st->st_mtim;
#endif
    futimens(out_fd, times);

    close(out_fd);
    close(in_fd);
    return 0;
}

static int clone_or_merge_rec(const char *src, const char *dst, int depth) {
    if (depth > 64) return -ELOOP;

#if defined(__APPLE__)
    /* Fast path: single-syscall APFS CoW directory or file clone when dst does not exist */
    if (clonefile(src, dst, 0) == 0) {
        return 0;
    }
#endif

    struct stat st;
    if (lstat(src, &st) != 0) {
        return -errno;
    }

    if (S_ISDIR(st.st_mode)) {
        if (mkdir(dst, 0755) != 0 && errno != EEXIST) {
            return -errno;
        }
        DIR *d = opendir(src);
        if (!d) return -errno;

        size_t slen = strlen(src);
        size_t dlen = strlen(dst);
        struct dirent *ent;
        int rc = 0;

        while ((ent = readdir(d)) != NULL) {
            const char *name = ent->d_name;
            if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
                continue;
            }
            size_t nlen = strlen(name);
            char sbuf[4096];
            char dbuf[4096];
            if (slen + 1 + nlen + 1 > sizeof(sbuf) || dlen + 1 + nlen + 1 > sizeof(dbuf)) {
                rc = -ENAMETOOLONG;
                break;
            }
            memcpy(sbuf, src, slen);
            sbuf[slen] = '/';
            memcpy(sbuf + slen + 1, name, nlen + 1);

            memcpy(dbuf, dst, dlen);
            dbuf[dlen] = '/';
            memcpy(dbuf + dlen + 1, name, nlen + 1);

            rc = clone_or_merge_rec(sbuf, dbuf, depth + 1);
            if (rc != 0) break;
        }
        closedir(d);
        return rc;
    }

    if (S_ISLNK(st.st_mode)) {
        char target[4096];
        ssize_t n = readlink(src, target, sizeof(target) - 1);
        if (n < 0) return -errno;
        target[n] = '\0';
        unlink(dst);
        if (symlink(target, dst) != 0) return -errno;
        return 0;
    }

    return copy_single_file(src, dst, &st);
}

/*
 * Recursively clone or copy `src` into `dst`, merging into existing directories (e.g. PEP 420
 * namespace packages), replacing existing files without mutating `src`, and preserving permissions
 * and nanosecond mtimes. On Linux, same-filesystem files are hardlinked when `link(2)` succeeds.
 * Returns 0 on success, or negative errno on failure.
 */
int32_t bpip_clone_or_merge_tree(const char *src, const char *dst) {
    if (!src || !dst || !src[0] || !dst[0]) return -EINVAL;
    return (int32_t)clone_or_merge_rec(src, dst, 0);
}
