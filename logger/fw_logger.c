#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <execinfo.h>
#include <pthread.h>
#include <dlfcn.h>

static int g_fd = -1;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;

static void write_raw(const char *s, size_t n) {
    if (g_fd < 0 || !s || n == 0) return;
    size_t off = 0;
    while (off < n) {
        ssize_t w = write(g_fd, s + off, n - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
}

static void log_line(const char *tag, const char *msg) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    char hdr[128];
    int hn = snprintf(hdr, sizeof(hdr), "[%lld.%06ld][%s] ", (long long)ts.tv_sec, ts.tv_nsec / 1000, tag);
    pthread_mutex_lock(&g_mtx);
    write_raw(hdr, (size_t)hn);
    write_raw(msg, strlen(msg));
    if (msg[0] == '\0' || msg[strlen(msg) - 1] != '\n') write_raw("\n", 1);
    fsync(g_fd);
    pthread_mutex_unlock(&g_mtx);
}

static void dump_backtrace(int sig) {
    char buf[256];
    snprintf(buf, sizeof(buf), "SIGNAL %d (%s) tid=%llu", sig, strsignal(sig), (unsigned long long)(uintptr_t)pthread_self());
    log_line("CRASH", buf);

    void *frames[64];
    int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, g_fd);

    for (int i = 0; i < n; i++) {
        Dl_info info;
        if (dladdr(frames[i], &info) && info.dli_fname) {
            char line[512];
            snprintf(line, sizeof(line), "  #%02d %p %s + %td (%s)",
                     i, frames[i],
                     info.dli_sname ? info.dli_sname : "?",
                     (const char *)frames[i] - (const char *)info.dli_fbase,
                     info.dli_fname);
            log_line("FRAME", line);
        }
    }
    if (g_fd >= 0) fsync(g_fd);
}

static struct sigaction g_prev[NSIG];
static void on_sig(int sig, siginfo_t *info, void *ctx) {
    (void)info; (void)ctx;
    dump_backtrace(sig);
    signal(sig, SIG_DFL);
    raise(sig);
}

static int p_stdout[2] = {-1, -1};
static int p_stderr[2] = {-1, -1};

static void *pipe_reader(void *arg) {
    int fd = (int)(intptr_t)arg;
    char tmp[1024];
    for (;;) {
        ssize_t r = read(fd, tmp, sizeof(tmp) - 1);
        if (r <= 0) break;
        tmp[r] = '\0';
        log_line(fd == p_stdout[0] ? "STDOUT" : "STDERR", tmp);
    }
    return NULL;
}

__attribute__((constructor))
static void fw_init(void) {
    const char *home = getenv("HOME");
    char path[512];
    if (home && *home) {
        snprintf(path, sizeof(path), "%s/Documents/fw_crash.log", home);
    } else {
        snprintf(path, sizeof(path), "fw_crash.log");
    }
    g_fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    log_line("INIT", "fw_logger loaded");

    if (pipe(p_stdout) == 0) {
        dup2(p_stdout[1], STDOUT_FILENO);
        pthread_t t; pthread_create(&t, NULL, pipe_reader, (void *)(intptr_t)p_stdout[0]);
    }
    if (pipe(p_stderr) == 0) {
        dup2(p_stderr[1], STDERR_FILENO);
        pthread_t t; pthread_create(&t, NULL, pipe_reader, (void *)(intptr_t)p_stderr[0]);
    }

    int sigs[] = {SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP};
    for (size_t i = 0; i < sizeof(sigs)/sizeof(sigs[0]); i++) {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = on_sig;
        sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
        sigaction(sigs[i], &sa, &g_prev[sigs[i]]);
    }
}
