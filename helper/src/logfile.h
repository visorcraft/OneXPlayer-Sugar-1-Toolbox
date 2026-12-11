#ifndef SUGARTOOLBOX_LOGFILE_H
#define SUGARTOOLBOX_LOGFILE_H

/*
 * Keeping an append-only log from filling the disk.
 *
 * A daemon that logs on every poll of a persistent failure writes forever.
 * The fix is to keep the newest part of the file and drop the rest, at a
 * line boundary, so the log stays readable and bounded.
 */

/* Rotates path when it is larger than max_bytes: the newest keep_bytes of it
 * are copied to path.tmp, starting at a line boundary, and renamed over path.
 *
 * Returns 1 when the file was rotated, 0 when it was under the cap or there
 * was nothing to rotate, and -1 when the rotation could not be completed, in
 * which case the original file is left exactly as it was.
 *
 * The caller must not be racing another writer to the same file. */
int logfile_rotate(const char *path, long max_bytes, long keep_bytes);

#endif /* SUGARTOOLBOX_LOGFILE_H */
