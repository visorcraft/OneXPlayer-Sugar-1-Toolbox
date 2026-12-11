#define _XOPEN_SOURCE 700

#include "test_util.h"

#include <errno.h>
#include <ftw.h>
#include <stdio.h>
#include <sys/stat.h>

/* nftw is POSIX and runs no external command. FTW_DEPTH reports a directory
 * after its entries, which is the order removal needs, and FTW_PHYS keeps it
 * from following a symlink into whatever it points at. */
static int first_error;

static int remove_one(const char *path, const struct stat *info, int type, struct FTW *walk) {
    (void)info;
    (void)type;
    (void)walk;

    if (remove(path) != 0 && first_error == 0) first_error = errno;
    return 0;
}

int test_rmtree(const char *path) {
    if (path == NULL || *path == '\0') return -1;

    first_error = 0;
    if (nftw(path, remove_one, 16, FTW_DEPTH | FTW_PHYS) != 0) {
        /* A path that is not there is not a failure, the way rm -rf treats
         * it. Anything else is. */
        return errno == ENOENT ? 0 : -1;
    }
    return first_error == 0 ? 0 : -1;
}
