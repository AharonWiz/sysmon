#include "sysmon_ipc.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int write_full(int fd, const void *buf, size_t count) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t total_written = 0;

    while (total_written < count) {
        ssize_t n = write(fd, p + total_written, count - total_written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        total_written += (size_t)n;
    }
    return 0;
}

static int read_mem_data(MemData *out) {
    FILE *fp = fopen("/proc/meminfo", "r");
    if (!fp) {
        perror("fopen /proc/meminfo");
        return -1;
    }

    memset(out, 0, sizeof(*out));
    char line[256];
    int found = 0;

    while (fgets(line, sizeof(line), fp) != NULL) {
        long val = 0;
        if (sscanf(line, "MemTotal: %ld kB", &val) == 1) {
            out->mem_total = val;
            found++;
        } else if (sscanf(line, "MemFree: %ld kB", &val) == 1) {
            out->mem_free = val;
            found++;
        } else if (sscanf(line, "MemAvailable: %ld kB", &val) == 1) {
            out->mem_avail = val;
            found++;
        } else if (sscanf(line, "SwapTotal: %ld kB", &val) == 1) {
            out->swap_total = val;
            found++;
        } else if (sscanf(line, "SwapFree: %ld kB", &val) == 1) {
            out->swap_free = val;
            found++;
        }
    }

    fclose(fp);
    return (found == 5) ? 0 : -1;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    while (1) {
        MemData data;
        if (read_mem_data(&data) == 0) {
            if (write_full(STDOUT_FILENO, &data, sizeof(data)) != 0) {
                if (errno == EPIPE) {
                    break;
                }
                perror("write mem_sensor");
                return EXIT_FAILURE;
            }
        }
        sleep(1);
    }

    return EXIT_SUCCESS;
}
