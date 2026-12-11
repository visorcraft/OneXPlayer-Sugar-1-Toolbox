#define _POSIX_C_SOURCE 200809L

#include "logfile.h"

#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

int logfile_rotate(const char *path, long max_bytes, long keep_bytes) {
    if (!path || max_bytes < 1 || keep_bytes < 1 || keep_bytes > max_bytes) return -1;

    struct stat st;
    if (stat(path, &st) != 0) return 0; /* nothing there yet */
    if (st.st_size <= max_bytes) return 0;

    char tmp[640];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    FILE *in = fopen(path, "r");
    if (!in) return -1;

    FILE *out = fopen(tmp, "w");
    if (!out) {
        fclose(in);
        return -1;
    }

    /* Start keep_bytes from the end, then move forward to the first line
     * boundary so the file never opens with half a line. */
    long from = st.st_size > keep_bytes ? st.st_size - keep_bytes : 0;
    int ok = fseek(in, from, SEEK_SET) == 0;
    if (ok && from > 0) {
        int c;
        while ((c = fgetc(in)) != EOF && c != '\n') {}
    }

    if (ok) {
        char buf[4096];
        size_t got;
        while ((got = fread(buf, 1, sizeof buf, in)) > 0) {
            if (fwrite(buf, 1, got, out) != got) { ok = 0; break; }
        }
        if (ferror(in)) ok = 0;
    }

    fclose(in);
    if (ferror(out)) ok = 0;
    if (fclose(out) != 0) ok = 0;

    /* Nothing is published unless the copy is complete: a failed rotation
     * leaves the original log exactly as it was. */
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 1;
}
