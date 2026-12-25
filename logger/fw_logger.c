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
#include <sys/stat.h>
#include <dirent.h>
#include <limits.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <dispatch/dispatch.h>

static int g_fd = -1;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_save_dir[PATH_MAX] = {0};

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

static void ensure_save_dir(void) {
    if (g_save_dir[0] != '\0') return;
    const char *home = getenv("HOME");
    if (home && *home) {
        char docs[PATH_MAX];
        snprintf(docs, sizeof(docs), "%s/Documents", home);
        mkdir(docs, 0755);
        snprintf(g_save_dir, sizeof(g_save_dir), "%s/Documents/Save", home);
        mkdir(g_save_dir, 0755);
    } else {
        snprintf(g_save_dir, sizeof(g_save_dir), "Save");
        mkdir(g_save_dir, 0755);
    }
}

static const char *redirect_save_path(const char *path, char *out, size_t out_sz) {
    if (!path) return path;

    const char *rest = NULL;
    const char *hit = NULL;
    size_t len = strlen(path);

    if ((hit = strstr(path, "/../Save/")) != NULL) {
        rest = hit + 9;
    } else if ((hit = strstr(path, "../Save/")) != NULL) {
        rest = hit + 8;
    } else if ((hit = strstr(path, ".app/Save/")) != NULL) {
        rest = hit + 10;
    } else if (len >= 8 && strcmp(path + len - 8, "/../Save") == 0) {
        rest = "";
    } else if (len >= 7 && strcmp(path + len - 7, "../Save") == 0) {
        rest = "";
    } else if (len >= 9 && strcmp(path + len - 9, ".app/Save") == 0) {
        rest = "";
    }

    if (!rest) return path;

    ensure_save_dir();
    if (rest[0] != '\0') {
        snprintf(out, out_sz, "%s/%s", g_save_dir, rest);
    } else {
        snprintf(out, out_sz, "%s", g_save_dir);
    }

    char msg[PATH_MAX * 2 + 16];
    snprintf(msg, sizeof(msg), "%s -> %s", path, out);
    log_line("REDIRECT", msg);
    return out;
}

static int hooked_open(const char *path, int oflag, ...) {
    char buf[PATH_MAX];
    const char *p = redirect_save_path(path, buf, sizeof(buf));
    if (oflag & O_CREAT) {
        va_list ap;
        va_start(ap, oflag);
        int mode = va_arg(ap, int);
        va_end(ap);
        return open(p, oflag, mode);
    }
    return open(p, oflag);
}

static FILE *hooked_fopen(const char *path, const char *mode) {
    char buf[PATH_MAX];
    return fopen(redirect_save_path(path, buf, sizeof(buf)), mode);
}

static int hooked_stat(const char *path, struct stat *sb) {
    char buf[PATH_MAX];
    return stat(redirect_save_path(path, buf, sizeof(buf)), sb);
}

static int hooked_lstat(const char *path, struct stat *sb) {
    char buf[PATH_MAX];
    return lstat(redirect_save_path(path, buf, sizeof(buf)), sb);
}

static int hooked_access(const char *path, int mode) {
    char buf[PATH_MAX];
    return access(redirect_save_path(path, buf, sizeof(buf)), mode);
}

static int hooked_mkdir(const char *path, mode_t mode) {
    char buf[PATH_MAX];
    return mkdir(redirect_save_path(path, buf, sizeof(buf)), mode);
}

static DIR *hooked_opendir(const char *path) {
    char buf[PATH_MAX];
    return opendir(redirect_save_path(path, buf, sizeof(buf)));
}

static int hooked_unlink(const char *path) {
    char buf[PATH_MAX];
    return unlink(redirect_save_path(path, buf, sizeof(buf)));
}

static int hooked_rename(const char *oldp, const char *newp) {
    char b1[PATH_MAX], b2[PATH_MAX];
    return rename(redirect_save_path(oldp, b1, sizeof(b1)),
                  redirect_save_path(newp, b2, sizeof(b2)));
}

__attribute__((used))
static struct { const void *replacement; const void *replacee; } interposers[]
__attribute__((section("__DATA,__interpose"))) = {
    { (const void *)hooked_open,    (const void *)open },
    { (const void *)hooked_fopen,   (const void *)fopen },
    { (const void *)hooked_stat,    (const void *)stat },
    { (const void *)hooked_lstat,   (const void *)lstat },
    { (const void *)hooked_access,  (const void *)access },
    { (const void *)hooked_mkdir,   (const void *)mkdir },
    { (const void *)hooked_opendir, (const void *)opendir },
    { (const void *)hooked_unlink,  (const void *)unlink },
    { (const void *)hooked_rename,  (const void *)rename },
};

// ===== UI + METAL DIAGNOSTIC PROBE =====
typedef struct { double x, y, w, h; } FWR;
typedef struct { double w, h; } FWS;
#define MSG_ID(o, s)      ((id (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))
#define MSG_ID_U(o, s, a) ((id (*)(id, SEL, unsigned long))objc_msgSend)((o), sel_registerName(s), (a))
#define MSG_U(o, s)       ((unsigned long (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))
#define MSG_B(o, s)       ((signed char (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))
#define MSG_D(o, s)       ((double (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))
#define MSG_R(o, s)       ((FWR (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))
#define MSG_S(o, s)       ((FWS (*)(id, SEL))objc_msgSend)((o), sel_registerName(s))

static id (*orig_nextDrawable)(id, SEL) = NULL;
static volatile long g_draw_ok = 0;
static volatile long g_draw_nil = 0;

static id hooked_nextDrawable(id self, SEL _cmd) {
    id d = orig_nextDrawable ? orig_nextDrawable(self, _cmd) : NULL;
    if (d) __sync_fetch_and_add(&g_draw_ok, 1);
    else   __sync_fetch_and_add(&g_draw_nil, 1);
    return d;
}

static void swizzle_metal(void) {
    if (orig_nextDrawable) return;
    Class cls = objc_getClass("CAMetalLayer");
    if (!cls) return;
    Method m = class_getInstanceMethod(cls, sel_registerName("nextDrawable"));
    if (!m) return;
    orig_nextDrawable = (id (*)(id, SEL))method_getImplementation(m);
    method_setImplementation(m, (IMP)hooked_nextDrawable);
    log_line("METAL", "hooked CAMetalLayer.nextDrawable");
}

static void dump_view(id v, int depth) {
    if (!v || depth > 8) return;
    const char *cls = object_getClassName(v);
    FWR fr = MSG_R(v, "frame");
    signed char hid = MSG_B(v, "isHidden");
    double alp = MSG_D(v, "alpha");
    id layer = MSG_ID(v, "layer");
    const char *lcls = layer ? object_getClassName(layer) : "none";

    char extra[160] = "";
    if (layer && strstr(lcls, "Metal")) {
        FWS ds = MSG_S(layer, "drawableSize");
        unsigned long pf = MSG_U(layer, "pixelFormat");
        signed char op = MSG_B(layer, "isOpaque");
        snprintf(extra, sizeof(extra), " ds=(%.0fx%.0f) pf=%lu op=%d", ds.w, ds.h, pf, (int)op);
    }

    char line[512];
    snprintf(line, sizeof(line), "%*s%s f=(%.0f,%.0f,%.0f,%.0f) hid=%d a=%.2f layer=%s%s",
             depth * 2, "", cls, fr.x, fr.y, fr.w, fr.h, (int)hid, alp, lcls, extra);
    log_line("UI", line);

    id subs = MSG_ID(v, "subviews");
    if (subs) {
        unsigned long n = MSG_U(subs, "count");
        for (unsigned long i = 0; i < n; i++) {
            dump_view(MSG_ID_U(subs, "objectAtIndex:", i), depth + 1);
        }
    }
}

static void dump_ui_on_main(void *ctx) {
    (void)ctx;
    char mline[128];
    snprintf(mline, sizeof(mline), "nextDrawable ok=%ld nil=%ld", g_draw_ok, g_draw_nil);
    log_line("METAL", mline);

    Class appCls = objc_getClass("UIApplication");
    if (!appCls) { log_line("UI", "no UIApplication"); return; }
    id app = MSG_ID((id)appCls, "sharedApplication");
    if (!app) { log_line("UI", "no sharedApplication"); return; }
    id wins = MSG_ID(app, "windows");
    unsigned long nw = wins ? MSG_U(wins, "count") : 0;
    snprintf(mline, sizeof(mline), "windows=%lu", nw);
    log_line("UI", mline);
    for (unsigned long i = 0; i < nw; i++) {
        dump_view(MSG_ID_U(wins, "objectAtIndex:", i), 0);
    }
}

static void *diag_thread(void *arg) {
    (void)arg;
    for (int i = 0; i < 20 && !orig_nextDrawable; i++) {
        swizzle_metal();
        if (!orig_nextDrawable) usleep(100000);
    }
    sleep(5);
    dispatch_async_f(dispatch_get_main_queue(), NULL, dump_ui_on_main);
    sleep(5);
    dispatch_async_f(dispatch_get_main_queue(), NULL, dump_ui_on_main);
    return NULL;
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
    ensure_save_dir();
    log_line("INIT", "fw_logger loaded (logger + Save redirect + UI/Metal probe)");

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
        sigaction(sigs[i], &sa, NULL);
    }

    swizzle_metal();
    pthread_t dt;
    pthread_create(&dt, NULL, diag_thread, NULL);
}
