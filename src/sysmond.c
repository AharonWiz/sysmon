#include "sysmon_ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static int read_full(int fd, void *buf, size_t count) {
    unsigned char *p = (unsigned char *)buf;
    size_t total_read = 0;

    while (total_read < count) {
        ssize_t n = read(fd, p + total_read, count - total_read);
        if (n < 0) {
            if (errno == EINTR) {
                if (g_stop) {
                    return -1;
                }
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return 1; /* EOF */
        }
        total_read += (size_t)n;
    }
    return 0;
}

static int ensure_fifo(const char *path) {
    if (mkfifo(path, 0666) == -1) {
        if (errno != EEXIST) {
            perror("mkfifo");
            return -1;
        }
    }
    return 0;
}

static pid_t spawn_mem_sensor(int pipe_write_fd, int pipe_read_fd) {
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork mem_sensor");
        return -1;
    }
    if (pid == 0) {
        close(pipe_read_fd);
        if (pipe_write_fd != STDOUT_FILENO) {
            if (dup2(pipe_write_fd, STDOUT_FILENO) < 0) {
                perror("dup2 mem_sensor");
                _exit(EXIT_FAILURE);
            }
            close(pipe_write_fd);
        }
        char *const argv[] = {"./bin/mem_sensor", NULL};
        execv(argv[0], argv);
        perror("execv ./bin/mem_sensor");
        _exit(EXIT_FAILURE);
    }
    return pid;
}

static pid_t spawn_fifo_sensor(const char *bin_path, int pipe_read_fd, int pipe_write_fd) {
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork sensor");
        return -1;
    }
    if (pid == 0) {
        if (pipe_read_fd >= 0) {
            close(pipe_read_fd);
        }
        if (pipe_write_fd >= 0) {
            close(pipe_write_fd);
        }
        char *const argv[] = {(char *)bin_path, NULL};
        execv(argv[0], argv);
        perror("execv sensor");
        _exit(EXIT_FAILURE);
    }
    return pid;
}

static void print_dashboard(const MemData *mem, int has_mem,
                            const CpuData *cpu, int has_cpu,
                            const ProcData *proc, int has_proc) {
    printf("\n=== sysmon (Phase 3 - Multi-Process IPC) ===\n");

    if (has_mem) {
        long used_kb = mem->mem_total - mem->mem_avail;
        double mem_pct = (mem->mem_total > 0)
                             ? ((double)used_kb / (double)mem->mem_total) * 100.0
                             : 0.0;
        printf("MEM  : used %ld kB / total %ld kB (%.1f%% used), avail %ld kB | swap free %ld/%ld kB\n",
               used_kb, mem->mem_total, mem_pct, mem->mem_avail,
               mem->swap_free, mem->swap_total);
        if (mem_pct >= 85.0) {
            printf("ALERT: High memory usage (%.1f%%)\n", mem_pct);
        }
    } else {
        printf("MEM  : waiting for data...\n");
    }

    if (has_cpu) {
        printf("CPU  : loadavg 1m=%.2f, 5m=%.2f, 15m=%.2f\n",
               cpu->load1, cpu->load5, cpu->load15);
        if (cpu->load1 >= 4.0) {
            printf("ALERT: High CPU load1 (%.2f)\n", cpu->load1);
        }
    } else {
        printf("CPU  : waiting for data...\n");
    }

    if (has_proc) {
        printf("PROC : active processes = %d\n", proc->total_procs);
        if (proc->total_procs >= 500) {
            printf("ALERT: High process count (%d)\n", proc->total_procs);
        }
    } else {
        printf("PROC : waiting for data...\n");
    }
    fflush(stdout);
}

int main(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (ensure_fifo(CPU_FIFO_PATH) != 0 || ensure_fifo(PROC_FIFO_PATH) != 0) {
        return EXIT_FAILURE;
    }

    int mem_pipe[2] = {-1, -1};
    if (pipe(mem_pipe) != 0) {
        perror("pipe");
        unlink(CPU_FIFO_PATH);
        unlink(PROC_FIFO_PATH);
        return EXIT_FAILURE;
    }

    /* פתיחה בקריאה-כתיבה מונעת חסימה אם הכותב טרם נפתח */
    int cpu_fd = open(CPU_FIFO_PATH, O_RDWR | O_NONBLOCK);
    int proc_fd = open(PROC_FIFO_PATH, O_RDWR | O_NONBLOCK);
    if (cpu_fd < 0 || proc_fd < 0) {
        perror("open fifos");
        if (cpu_fd >= 0) close(cpu_fd);
        if (proc_fd >= 0) close(proc_fd);
        close(mem_pipe[0]);
        close(mem_pipe[1]);
        unlink(CPU_FIFO_PATH);
        unlink(PROC_FIFO_PATH);
        return EXIT_FAILURE;
    }

    pid_t pid_mem = spawn_mem_sensor(mem_pipe[1], mem_pipe[0]);
    close(mem_pipe[1]);

    pid_t pid_cpu = spawn_fifo_sensor("./bin/cpu_sensor", mem_pipe[0], -1);
    pid_t pid_proc = spawn_fifo_sensor("./bin/proc_sensor", mem_pipe[0], -1);

    if (pid_mem < 0 || pid_cpu < 0 || pid_proc < 0) {
        g_stop = 1;
    }

    MemData mem_data;
    CpuData cpu_data;
    ProcData proc_data;
    memset(&mem_data, 0, sizeof(mem_data));
    memset(&cpu_data, 0, sizeof(cpu_data));
    memset(&proc_data, 0, sizeof(proc_data));

    int has_mem = 0, has_cpu = 0, has_proc = 0;

    struct pollfd fds[3];
    fds[0].fd = mem_pipe[0];
    fds[0].events = POLLIN;
    fds[1].fd = cpu_fd;
    fds[1].events = POLLIN;
    fds[2].fd = proc_fd;
    fds[2].events = POLLIN;

    while (!g_stop) {
        int ret = poll(fds, 3, 1000);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            break;
        }

        int updated = 0;

        if (fds[0].revents & POLLIN) {
            int rc = read_full(mem_pipe[0], &mem_data, sizeof(mem_data));
            if (rc == 0) {
                has_mem = 1;
                updated = 1;
            }
        }

        if (fds[1].revents & POLLIN) {
            int rc = read_full(cpu_fd, &cpu_data, sizeof(cpu_data));
            if (rc == 0) {
                has_cpu = 1;
                updated = 1;
            }
        }

        if (fds[2].revents & POLLIN) {
            int rc = read_full(proc_fd, &proc_data, sizeof(proc_data));
            if (rc == 0) {
                has_proc = 1;
                updated = 1;
            }
        }

        if (updated) {
            print_dashboard(&mem_data, has_mem, &cpu_data, has_cpu, &proc_data, has_proc);
        }
    }

    if (pid_mem > 0) kill(pid_mem, SIGTERM);
    if (pid_cpu > 0) kill(pid_cpu, SIGTERM);
    if (pid_proc > 0) kill(pid_proc, SIGTERM);

    if (pid_mem > 0) waitpid(pid_mem, NULL, 0);
    if (pid_cpu > 0) waitpid(pid_cpu, NULL, 0);
    if (pid_proc > 0) waitpid(pid_proc, NULL, 0);

    close(mem_pipe[0]);
    close(cpu_fd);
    close(proc_fd);
    unlink(CPU_FIFO_PATH);
    unlink(PROC_FIFO_PATH);

    printf("\nsysmond stopped cleanly.\n");
    return EXIT_SUCCESS;
}

