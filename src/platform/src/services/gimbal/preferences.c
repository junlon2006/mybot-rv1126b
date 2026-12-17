/* SPDX-License-Identifier: Apache-2.0 */
#define _DARWIN_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "preferences.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RECORD "gimbal.settings"

static bool private_file(const struct stat *st) {
    return S_ISREG(st->st_mode) && st->st_nlink == 1 && (st->st_mode & 07777) == 0600 &&
           st->st_uid == geteuid();
}

int gimbal_load(int dir, bool *motion, bool *charge) {
    *motion = *charge = false;
    int fd = openat(dir, RECORD, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (errno != ENOENT)
            return -1;
        *motion = true;
        return 0;
    }
    /* Version, two flags and their complement. Corruption must never enable power. */
    unsigned char data[4];
    struct stat st;
    bool valid = !fstat(fd, &st) && private_file(&st) && st.st_size == sizeof data &&
                 read(fd, data, sizeof data) == sizeof data && data[0] == 'G' && data[1] == 1 &&
                 data[2] <= 3 && (data[2] ^ data[3]) == 255;
    close(fd);
    if (!valid)
        return -1;
    *motion = (data[2] & 1) != 0;
    *charge = (data[2] & 2) != 0;
    return 0;
}

int gimbal_save(int dir, bool motion, bool charge) {
    struct stat st;
    if (fstatat(dir, RECORD, &st, AT_SYMLINK_NOFOLLOW) == 0 ? !private_file(&st) : errno != ENOENT)
        return -1;
    const unsigned char flags = motion | (charge << 1);
    const unsigned char data[] = {'G', 1, flags, (unsigned char)~flags};
    char tmp[64];
    snprintf(tmp, sizeof tmp, ".gimbal.settings.%ld", (long)getpid());
    int fd = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    bool ok = fchmod(fd, 0600) == 0 && write(fd, data, sizeof data) == sizeof data && !fsync(fd);
    if (close(fd) != 0 || !ok || renameat(dir, tmp, dir, RECORD) < 0) {
        unlinkat(dir, tmp, 0);
        return -1;
    }
    return fsync(dir);
}
