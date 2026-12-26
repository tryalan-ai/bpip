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
#include <sys/ioctl.h>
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
    if (ioctl(out_fd, FICLONE, in_fd) == 0) {
        copied = 1;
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

static int join_child_path(char *out, size_t outsz, const char *base, size_t blen,
                           const char *name, size_t nlen) {
    if (blen + 1 + nlen + 1 > outsz) return -ENAMETOOLONG;
    memcpy(out, base, blen);
    out[blen] = '/';
    memcpy(out + blen + 1, name, nlen + 1);
    return 0;
}

static int recreate_symlink_at(int src_fd, const char *name, const char *dst_path) {
    char target[4096];
    ssize_t n = readlinkat(src_fd, name, target, sizeof(target) - 1);
    if (n < 0) return -errno;
    target[n] = '\0';
    unlink(dst_path);
    if (symlink(target, dst_path) != 0) return -errno;
    return 0;
}

static int clone_dir_contents(const char *src, const char *dst, int depth);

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
        return clone_dir_contents(src, dst, depth);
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

/* Walk `src` with a directory fd so each child is named relative to that fd.
 * `d_type` skips a stat for directories and symlinks; DT_UNKNOWN falls back to fstatat.
 * Regular files still go through copy_single_file so Linux copy/hardlink policy stays
 * in one place. Destination directories are created by path so the walk does not pay
 * an extra open/close per directory. */
static int clone_dir_contents(const char *src, const char *dst, int depth) {
    DIR *d = opendir(src);
    if (!d) return -errno;

    int src_fd = dirfd(d);
    if (src_fd < 0) {
        int e = errno;
        closedir(d);
        return -e;
    }

    size_t slen = strlen(src);
    size_t dlen = strlen(dst);
    struct dirent *ent;
    int rc = 0;

    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
            continue;
        }
        if (depth + 1 > 64) {
            rc = -ELOOP;
            break;
        }

        size_t nlen = strlen(name);
        char sbuf[4096];
        char dbuf[4096];
        rc = join_child_path(sbuf, sizeof(sbuf), src, slen, name, nlen);
        if (rc != 0) break;
        rc = join_child_path(dbuf, sizeof(dbuf), dst, dlen, name, nlen);
        if (rc != 0) break;

        unsigned char dtype = DT_UNKNOWN;
#ifdef DT_UNKNOWN
        dtype = ent->d_type;
#endif
        struct stat st;
        int have_st = 0;

        if (dtype == DT_UNKNOWN) {
            if (fstatat(src_fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
                rc = -errno;
                break;
            }
            have_st = 1;
            if (S_ISDIR(st.st_mode)) dtype = DT_DIR;
            else if (S_ISLNK(st.st_mode)) dtype = DT_LNK;
            else dtype = DT_REG;
        }

        if (dtype == DT_DIR) {
#if defined(__APPLE__)
            if (clonefile(sbuf, dbuf, 0) == 0) {
                rc = 0;
                continue;
            }
#endif
            if (mkdir(dbuf, 0755) != 0 && errno != EEXIST) {
                rc = -errno;
                break;
            }
            rc = clone_dir_contents(sbuf, dbuf, depth + 1);
        } else if (dtype == DT_LNK) {
            rc = recreate_symlink_at(src_fd, name, dbuf);
        } else {
            if (!have_st) {
                if (fstatat(src_fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
                    rc = -errno;
                    break;
                }
            }
            if (S_ISLNK(st.st_mode)) {
                rc = recreate_symlink_at(src_fd, name, dbuf);
            } else if (S_ISDIR(st.st_mode)) {
#if defined(__APPLE__)
                if (clonefile(sbuf, dbuf, 0) == 0) {
                    rc = 0;
                    continue;
                }
#endif
                if (mkdir(dbuf, 0755) != 0 && errno != EEXIST) {
                    rc = -errno;
                    break;
                }
                rc = clone_dir_contents(sbuf, dbuf, depth + 1);
            } else {
                rc = copy_single_file(sbuf, dbuf, &st);
            }
        }
        if (rc != 0) break;
    }

    closedir(d);
    return rc;
}

/*
 * Recursively clone or copy `src` into `dst`, merging into existing directories (e.g. PEP 420
 * namespace packages), replacing existing files without mutating `src`, and preserving permissions
 * and nanosecond mtimes. Returns 0 on success, or negative errno on failure.
 */
int32_t bpip_clone_or_merge_tree(const char *src, const char *dst) {
    if (!src || !dst || !src[0] || !dst[0]) return -EINVAL;
    return (int32_t)clone_or_merge_rec(src, dst, 0);
}
