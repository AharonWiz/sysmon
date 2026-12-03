#include "sysmon_ipc.h"

#include <ctype.h>
#include <dirent.h>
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

static int is_numeric_dir(const char *name) {
    if (!name || *name == '\0') {
        return 0;
    }
    for (const char *p = name; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p)) {
            return 0;
        }
    }
    return 1;
}

static int read_proc_data(ProcData *out) {
    DIR *dir = opendir("/proc");
    if (!dir) {
        perror("opendir /proc");
        return -1;
    }

    int count = 0;
    struct dirent *entry;
    errno = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (is_numeric_dir(entry->d_name)) {
            count++;
        }
        errno = 0;
    }

    if (errno != 0) {
        perror("readdir /proc");
        closedir(dir);
        return -1;
    }

    closedir(dir);
    out->total_procs = count;
    return 0;
}

static int ensure_fifo(const char *path) {
    if (mkfifo(path, 0666) == -1) {
        if (errno != EEXIST) {
            perror("mkfifo proc");
            return -1;
        }
    }
    return 0;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    if (ensure_fifo(PROC_FIFO_PATH) != 0) {
        return EXIT_FAILURE;
    }

    int fd = open(PROC_FIFO_PATH, O_WRONLY);
    if (fd < 0) {
        perror("open proc fifo");
        return EXIT_FAILURE;
    }

    while (1) {
        ProcData data;
        if (read_proc_data(&data) == 0) {
            if (write_full(fd, &data, sizeof(data)) != 0) {
                if (errno == EPIPE) {
                    break;
                }
                perror("write proc fifo");
                close(fd);
                return EXIT_FAILURE;
            }
        }
        sleep(1);
    }

    close(fd);
    return EXIT_SUCCESS;
}
