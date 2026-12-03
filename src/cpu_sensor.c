
#include "sysmon_ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

static int read_cpu_data(CpuData *out) {
    FILE *fp = fopen("/proc/loadavg", "r");
    if (!fp) {
        perror("fopen /proc/loadavg");
        return -1;
    }

    memset(out, 0, sizeof(*out));
    int matched = fscanf(fp, "%lf %lf %lf", &out->load1, &out->load5, &out->load15);
    fclose(fp);

    return (matched == 3) ? 0 : -1;
}

static int ensure_fifo(const char *path) {
    if (mkfifo(path, 0666) == -1) {
        if (errno != EEXIST) {
            perror("mkfifo cpu");
            return -1;
        }
    }
    return 0;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    if (ensure_fifo(CPU_FIFO_PATH) != 0) {
        return EXIT_FAILURE;
    }

    int fd = open(CPU_FIFO_PATH, O_WRONLY);
    if (fd < 0) {
        perror("open cpu fifo");
        return EXIT_FAILURE;
    }

    while (1) {
        CpuData data;
        if (read_cpu_data(&data) == 0) {
            if (write_full(fd, &data, sizeof(data)) != 0) {
                if (errno == EPIPE) {
                    break;
                }
                perror("write cpu fifo");
                close(fd);
                return EXIT_FAILURE;
            }
        }
        sleep(1);
    }

    close(fd);
    return EXIT_SUCCESS;
}

