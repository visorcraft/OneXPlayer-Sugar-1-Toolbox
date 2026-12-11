#ifndef SUGARTOOLBOX_TEST_UTIL_H
#define SUGARTOOLBOX_TEST_UTIL_H

/*
 * Shared by the tests that build a fake sysfs tree under /tmp.
 */

/* Removes a file or a whole directory tree, in this process.
 *
 * A test that shells out to rm fails for reasons that have nothing to do with
 * what it is testing: rm has to be on PATH, it has to take the same flags, and
 * on a machine where rm is a wrapper rather than the real thing it can refuse
 * a path it would otherwise delete. None of that belongs in a test, so this
 * needs nothing but libc.
 *
 * A path that is not there is not a failure, the way rm -rf treats it. A
 * symlink is unlinked rather than followed. Returns 0 when nothing is left
 * behind and -1 when something could not be removed. */
int test_rmtree(const char *path);

#endif /* SUGARTOOLBOX_TEST_UTIL_H */
