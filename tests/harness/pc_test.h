#ifndef PC_TEST_H
#define PC_TEST_H

#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

// Linux only: elsewhere the address is a hint, which the kernel follows when the range is free.
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0
#endif

#ifdef __APPLE__  // (macOS has no barriers)
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    unsigned count, waiting, round;
} pthread_barrier_t;
static inline int pthread_barrier_init(pthread_barrier_t *b, const void *attr, unsigned count) {
    (void)attr;
    b->count = count;
    b->waiting = b->round = 0;
    pthread_mutex_init(&b->lock, NULL);
    return pthread_cond_init(&b->cond, NULL);
}
static inline int pthread_barrier_wait(pthread_barrier_t *b) {
    pthread_mutex_lock(&b->lock);
    unsigned round = b->round;
    if (++b->waiting == b->count) {
        b->waiting = 0;
        b->round++;
        pthread_cond_broadcast(&b->cond);
    }
    while (round == b->round) pthread_cond_wait(&b->cond, &b->lock);
    pthread_mutex_unlock(&b->lock);
    return 0;
}
static inline int pthread_barrier_destroy(pthread_barrier_t *b) {
    pthread_cond_destroy(&b->cond);
    return pthread_mutex_destroy(&b->lock);
}
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*PcTestFn)(void);

typedef struct PcTestNode {
    const char *suite;
    const char *name;
    PcTestFn fn;
    const char *file;
    int line;
    bool forked;
    bool xfail;
    const char *bug_id;
    const char *xfail_hint;
    struct PcTestNode *next;
} PcTestNode;

void pc_test_register(PcTestNode *node);
void pc_test_fail_loc(const char *file, int line, const char *diff, const char *hint);
void pc_test_fail_int(const char *file, int line, long long a, long long e, const char *hint);
void pc_test_fail_u64(const char *file, int line, uint64_t a, uint64_t e, const char *hint);
void pc_test_fail_hex(const char *file, int line, uint64_t a, uint64_t e, const char *hint);
void pc_test_fail_str(const char *file, int line, const char *a, const char *e, const char *hint);
void pc_test_fail_mem(const char *file, int line, const void *a, const void *e, size_t n, const char *hint);
void pc_test_fail_dbl(const char *file, int line, double a, double e, double eps, const char *hint);
void pc_test_skip_impl(const char *reason);
int pc_test_main(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#define PC_TEST_CAT_(a, b) a##b
#define PC_TEST_CAT(a, b) PC_TEST_CAT_(a, b)

#define PC_TEST_DEF_(suite, name, is_forked, is_xfail, bug, xhint) \
    static void pc_fn_##suite##_##name(void); \
    __attribute__((constructor)) \
    static void pc_reg_##suite##_##name(void) { \
        static PcTestNode node = { \
            #suite, #name, pc_fn_##suite##_##name, \
            __FILE__, __LINE__, (is_forked), (is_xfail), (bug), (xhint), NULL \
        }; \
        pc_test_register(&node); \
    } \
    static void pc_fn_##suite##_##name(void)

#define PC_TEST(suite, name) \
    PC_TEST_DEF_(suite, name, false, false, NULL, NULL)

#define PC_TEST_FORK(suite, name) \
    PC_TEST_DEF_(suite, name, true, false, NULL, NULL)

#define PC_XFAIL(suite, name, bug_id, hint) \
    PC_TEST_DEF_(suite, name, true, true, (bug_id), (hint))

#define PC_SKIP(reason) \
    do { pc_test_skip_impl((reason)); } while (0)

#define PC_ASSERT(cond, hint) \
    do { \
        if (!(cond)) { \
            pc_test_fail_loc(__FILE__, __LINE__, "expected true: " #cond, (hint)); \
        } \
    } while (0)

#define PC_EQ_INT(a, e, hint) \
    do { \
        long long pc_a_ = (long long)(a); \
        long long pc_e_ = (long long)(e); \
        if (pc_a_ != pc_e_) { \
            pc_test_fail_int(__FILE__, __LINE__, pc_a_, pc_e_, (hint)); \
        } \
    } while (0)

#define PC_EQ_U64(a, e, hint) \
    do { \
        uint64_t pc_a_ = (uint64_t)(a); \
        uint64_t pc_e_ = (uint64_t)(e); \
        if (pc_a_ != pc_e_) { \
            pc_test_fail_u64(__FILE__, __LINE__, pc_a_, pc_e_, (hint)); \
        } \
    } while (0)

#define PC_EQ_HEX(a, e, hint) \
    do { \
        uint64_t pc_a_ = (uint64_t)(a); \
        uint64_t pc_e_ = (uint64_t)(e); \
        if (pc_a_ != pc_e_) { \
            pc_test_fail_hex(__FILE__, __LINE__, pc_a_, pc_e_, (hint)); \
        } \
    } while (0)

#define PC_EQ_STR(a, e, hint) \
    do { \
        const char *pc_a_ = (a); \
        const char *pc_e_ = (e); \
        if (!(pc_a_ == pc_e_ || (pc_a_ && pc_e_ && strcmp(pc_a_, pc_e_) == 0))) { \
            pc_test_fail_str(__FILE__, __LINE__, pc_a_, pc_e_, (hint)); \
        } \
    } while (0)

#define PC_EQ_MEM(a, e, n, hint) \
    do { \
        const void *pc_a_ = (a); \
        const void *pc_e_ = (e); \
        size_t pc_n_ = (size_t)(n); \
        if (pc_n_ > 0 && (!pc_a_ || !pc_e_ || memcmp(pc_a_, pc_e_, pc_n_) != 0)) { \
            pc_test_fail_mem(__FILE__, __LINE__, pc_a_, pc_e_, pc_n_, (hint)); \
        } \
    } while (0)

#define PC_NEAR_F(a, e, eps, hint) \
    do { \
        double pc_a_ = (double)(a); \
        double pc_e_ = (double)(e); \
        double pc_eps_ = (double)(eps); \
        if (!(fabs(pc_a_ - pc_e_) <= pc_eps_)) { \
            pc_test_fail_dbl(__FILE__, __LINE__, pc_a_, pc_e_, pc_eps_, (hint)); \
        } \
    } while (0)

#define PC_MAIN() \
    enum { \
        PC_STATUS_PASS_ = 0, \
        PC_STATUS_FAIL_ = 1, \
        PC_STATUS_SKIP_ = 2 \
    }; \
    typedef struct { \
        int status; \
        int line; \
        char file[256]; \
        char diff[256]; \
        char hint[256]; \
    } PcChildMsg_; \
    static PcTestNode *g_pc_head_ = NULL; \
    static PcTestNode *g_pc_tail_ = NULL; \
    static struct { \
        bool active; \
        bool in_child; \
        int pipe_wr; \
        jmp_buf jmp; \
        PcChildMsg_ msg; \
    } g_pc_run_; \
    \
    static void pc_sanitize_copy_(char *dst, size_t cap, const char *src) { \
        if (cap == 0) return; \
        if (!src) { \
            dst[0] = '\0'; \
            return; \
        } \
        size_t i = 0; \
        for (; src[i] && i + 1 < cap; i++) { \
            char c = src[i]; \
            if (c == '\n' || c == '\r' || c == '\t') c = ' '; \
            else if (c == '|') c = '/'; \
            dst[i] = c; \
        } \
        dst[i] = '\0'; \
        if (src[i] != '\0' && cap >= 4) { \
            dst[cap - 4] = '.'; \
            dst[cap - 3] = '.'; \
            dst[cap - 2] = '.'; \
            dst[cap - 1] = '\0'; \
        } \
    } \
    \
    static void pc_write_all_(int fd, const void *buf, size_t len) { \
        const char *p = (const char *)buf; \
        while (len > 0) { \
            ssize_t w = write(fd, p, len); \
            if (w < 0) { \
                if (errno == EINTR) continue; \
                break; \
            } \
            p += w; \
            len -= (size_t)w; \
        } \
    } \
    \
    static void pc_emit_fmt_(int fd, const char *fmt, ...) __attribute__((format(printf, 2, 3))); \
    static void pc_emit_fmt_(int fd, const char *fmt, ...) { \
        char buf[1200]; \
        va_list ap; \
        va_start(ap, fmt); \
        int n = vsnprintf(buf, sizeof buf, fmt, ap); \
        va_end(ap); \
        if (n <= 0) return; \
        size_t len = (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1; \
        pc_write_all_(fd, buf, len); \
    } \
    \
    static bool pc_glob_match_(const char *pat, const char *str) { \
        while (*pat) { \
            if (*pat == '*') { \
                while (*pat == '*') pat++; \
                if (!*pat) return true; \
                for (; *str; str++) { \
                    if (pc_glob_match_(pat, str)) return true; \
                } \
                return false; \
            } \
            if (*pat == '?') { \
                if (!*str) return false; \
                pat++; \
                str++; \
            } else { \
                if (*pat != *str) return false; \
                pat++; \
                str++; \
            } \
        } \
        return *str == '\0'; \
    } \
    \
    static bool pc_match_filter_(const PcTestNode *node, const char *pat) { \
        if (!pat || !*pat) return true; \
        char full[512]; \
        snprintf(full, sizeof full, "%s::%s", node->suite, node->name); \
        if (strchr(pat, '*') || strchr(pat, '?')) { \
            return pc_glob_match_(pat, full) || pc_glob_match_(pat, node->name); \
        } \
        return strstr(full, pat) != NULL; \
    } \
    \
    static const char *pc_sig_name_(int sig) { \
        switch (sig) { \
            case SIGSEGV: return "SIGSEGV"; \
            case SIGABRT: return "SIGABRT"; \
            case SIGALRM: return "SIGALRM"; \
            case SIGBUS:  return "SIGBUS"; \
            case SIGFPE:  return "SIGFPE"; \
            case SIGILL:  return "SIGILL"; \
            case SIGTRAP: return "SIGTRAP"; \
            case SIGKILL: return "SIGKILL"; \
            case SIGTERM: return "SIGTERM"; \
            default:      return NULL; \
        } \
    } \
    \
    static void pc_extract_last_line_(int fd, char *out, size_t cap) { \
        out[0] = '\0'; \
        if (fd < 0) return; \
        if (lseek(fd, 0, SEEK_SET) < 0) return; \
        char buf[4096]; \
        ssize_t total = 0; \
        for (;;) { \
            ssize_t r = read(fd, buf, sizeof buf - 1); \
            if (r <= 0) break; \
            buf[r] = '\0'; \
            total += r; \
            char *p = buf + r; \
            while (p > buf && (p[-1] == '\n' || p[-1] == '\r')) *--p = '\0'; \
            char *nl = strrchr(buf, '\n'); \
            const char *line = nl ? nl + 1 : buf; \
            if (*line) pc_sanitize_copy_(out, cap, line); \
            if (total > 65536) break; \
        } \
    } \
    \
    static int pc_open_temp_capture_(void) { \
        static unsigned seq = 0; \
        for (int attempt = 0; attempt < 16; attempt++) { \
            char path[128]; \
            snprintf(path, sizeof path, "/tmp/pc_cap_%ld_%u_%d", \
                     (long)getpid(), seq++, attempt); \
            int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600); \
            if (fd >= 0) { \
                unlink(path); \
                return fd; \
            } \
        } \
        return -1; \
    } \
    \
    void pc_test_register(PcTestNode *node) { \
        node->next = NULL; \
        if (!g_pc_head_) { \
            g_pc_head_ = node; \
            g_pc_tail_ = node; \
        } else { \
            g_pc_tail_->next = node; \
            g_pc_tail_ = node; \
        } \
    } \
    \
    static void pc_finish_abort_(int status, const char *file, int line, const char *diff, const char *hint) { \
        g_pc_run_.msg.status = status; \
        g_pc_run_.msg.line = line; \
        pc_sanitize_copy_(g_pc_run_.msg.file, sizeof g_pc_run_.msg.file, file); \
        pc_sanitize_copy_(g_pc_run_.msg.diff, sizeof g_pc_run_.msg.diff, diff); \
        pc_sanitize_copy_(g_pc_run_.msg.hint, sizeof g_pc_run_.msg.hint, hint); \
        if (g_pc_run_.in_child) { \
            if (g_pc_run_.pipe_wr >= 0) { \
                pc_write_all_(g_pc_run_.pipe_wr, &g_pc_run_.msg, sizeof g_pc_run_.msg); \
                close(g_pc_run_.pipe_wr); \
            } \
            _exit(status == PC_STATUS_FAIL_ ? 1 : 0); \
        } \
        if (g_pc_run_.active) { \
            longjmp(g_pc_run_.jmp, 1); \
        } \
        fprintf(stderr, "pc_test fatal outside runner (%s:%d): %s (%s)\n", \
                file ? file : "?", line, diff ? diff : "", hint ? hint : ""); \
        abort(); \
    } \
    \
    void pc_test_fail_loc(const char *file, int line, const char *diff, const char *hint) { \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_int(const char *file, int line, long long a, long long e, const char *hint) { \
        char diff[256]; \
        snprintf(diff, sizeof diff, "got=%lld want=%lld", a, e); \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_u64(const char *file, int line, uint64_t a, uint64_t e, const char *hint) { \
        char diff[256]; \
        snprintf(diff, sizeof diff, "got=%llu want=%llu", \
                 (unsigned long long)a, (unsigned long long)e); \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_hex(const char *file, int line, uint64_t a, uint64_t e, const char *hint) { \
        char diff[256]; \
        snprintf(diff, sizeof diff, "got=0x%llx want=0x%llx", \
                 (unsigned long long)a, (unsigned long long)e); \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_str(const char *file, int line, const char *a, const char *e, const char *hint) { \
        char sa[96], se[96], diff[256]; \
        pc_sanitize_copy_(sa, sizeof sa, a ? a : "<null>"); \
        pc_sanitize_copy_(se, sizeof se, e ? e : "<null>"); \
        snprintf(diff, sizeof diff, "got=\"%s\" want=\"%s\"", sa, se); \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_mem(const char *file, int line, const void *a, const void *e, size_t n, const char *hint) { \
        char diff[256]; \
        if (!a || !e) { \
            snprintf(diff, sizeof diff, "got=%p want=%p (len=%zu)", a, e, n); \
        } else { \
            const unsigned char *pa = (const unsigned char *)a; \
            const unsigned char *pe = (const unsigned char *)e; \
            size_t idx = 0; \
            while (idx < n && pa[idx] == pe[idx]) idx++; \
            if (idx < n) { \
                snprintf(diff, sizeof diff, "byte[%zu]: got=0x%02x want=0x%02x (len=%zu)", \
                         idx, (unsigned)pa[idx], (unsigned)pe[idx], n); \
            } else { \
                snprintf(diff, sizeof diff, "memory mismatch (len=%zu)", n); \
            } \
        } \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_fail_dbl(const char *file, int line, double a, double e, double eps, const char *hint) { \
        char diff[256]; \
        snprintf(diff, sizeof diff, "got=%.6g want=%.6g diff=%.3g eps=%.3g", \
                 a, e, fabs(a - e), eps); \
        pc_finish_abort_(PC_STATUS_FAIL_, file, line, diff, hint); \
    } \
    \
    void pc_test_skip_impl(const char *reason) { \
        pc_finish_abort_(PC_STATUS_SKIP_, "", 0, "", reason ? reason : "skipped"); \
    } \
    \
    static int pc_run_forked_(const PcTestNode *node, bool protocol, bool verbose, int out_fd, int saved_stdout, int saved_stderr, int devnull_fd) { \
        int rpipe[2]; \
        if (pipe(rpipe) != 0) { \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|pipe failed|errno=%d\n", \
                             node->suite, node->name, node->file, node->line, errno); \
            } else { \
                pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): pipe failed\n", \
                             node->suite, node->name, node->file, node->line); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        int cap_fd = (protocol && !verbose) ? pc_open_temp_capture_() : -1; \
        fflush(NULL); \
        pid_t pid = fork(); \
        if (pid < 0) { \
            close(rpipe[0]); \
            close(rpipe[1]); \
            if (cap_fd >= 0) close(cap_fd); \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|fork failed|errno=%d\n", \
                             node->suite, node->name, node->file, node->line, errno); \
            } else { \
                pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): fork failed\n", \
                             node->suite, node->name, node->file, node->line); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        if (pid == 0) { \
            close(rpipe[0]); \
            if (protocol && !verbose) { \
                int sink = cap_fd >= 0 ? cap_fd : devnull_fd; \
                if (sink >= 0) { \
                    dup2(sink, STDOUT_FILENO); \
                    dup2(sink, STDERR_FILENO); \
                } \
            } \
            if (cap_fd >= 0) close(cap_fd); \
            if (devnull_fd > STDERR_FILENO) close(devnull_fd); \
            if (saved_stdout > STDERR_FILENO) close(saved_stdout); \
            if (saved_stderr > STDERR_FILENO) close(saved_stderr); \
            if (out_fd > STDERR_FILENO) close(out_fd); \
            if (node->xfail) alarm(5); \
            memset(&g_pc_run_, 0, sizeof g_pc_run_); \
            g_pc_run_.active = true; \
            g_pc_run_.in_child = true; \
            g_pc_run_.pipe_wr = rpipe[1]; \
            node->fn(); \
            fflush(NULL); \
            PcChildMsg_ pass_msg; \
            memset(&pass_msg, 0, sizeof pass_msg); \
            pass_msg.status = PC_STATUS_PASS_; \
            pc_write_all_(rpipe[1], &pass_msg, sizeof pass_msg); \
            close(rpipe[1]); \
            _exit(0); \
        } \
        close(rpipe[1]); \
        PcChildMsg_ msg; \
        memset(&msg, 0, sizeof msg); \
        ssize_t got_bytes = 0; \
        while (got_bytes < (ssize_t)sizeof msg) { \
            ssize_t r = read(rpipe[0], ((char *)&msg) + got_bytes, sizeof msg - (size_t)got_bytes); \
            if (r < 0) { \
                if (errno == EINTR) continue; \
                break; \
            } \
            if (r == 0) break; \
            got_bytes += r; \
        } \
        close(rpipe[0]); \
        int wstatus = 0; \
        while (waitpid(pid, &wstatus, 0) < 0) { \
            if (errno != EINTR) break; \
        } \
        char captured[256]; \
        pc_extract_last_line_(cap_fd, captured, sizeof captured); \
        if (cap_fd >= 0) close(cap_fd); \
        bool has_msg = (got_bytes == (ssize_t)sizeof msg); \
        if (has_msg && msg.status == PC_STATUS_SKIP_) { \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@SKIP|%s|%s|%s\n", \
                             node->suite, node->name, msg.hint[0] ? msg.hint : "skipped"); \
            } else { \
                pc_emit_fmt_(out_fd, "[SKIP] %s::%s: %s\n", \
                             node->suite, node->name, msg.hint[0] ? msg.hint : "skipped"); \
            } \
            return PC_STATUS_SKIP_; \
        } \
        if (node->xfail) { \
            char bug[128], xhint[256], reason[256]; \
            pc_sanitize_copy_(bug, sizeof bug, node->bug_id ? node->bug_id : "xfail"); \
            pc_sanitize_copy_(xhint, sizeof xhint, node->xfail_hint ? node->xfail_hint : "expected failure"); \
            if (has_msg && msg.status == PC_STATUS_FAIL_) { \
                const char *r = msg.hint[0] ? msg.hint : (msg.diff[0] ? msg.diff : xhint); \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@XFAIL|%s|%s|%s|%s:%d|%s\n", \
                                 node->suite, node->name, bug, \
                                 msg.file[0] ? msg.file : node->file, \
                                 msg.line > 0 ? msg.line : node->line, r); \
                } else { \
                    pc_emit_fmt_(out_fd, "[XFAIL] %s::%s (%s): %s\n", \
                                 node->suite, node->name, bug, r); \
                } \
                return 3; \
            } \
            if (WIFSIGNALED(wstatus)) { \
                int sig = WTERMSIG(wstatus); \
                const char *sn = pc_sig_name_(sig); \
                if (sig == SIGALRM) { \
                    snprintf(reason, sizeof reason, "timeout (5s)"); \
                } else if (sn && captured[0]) { \
                    snprintf(reason, sizeof reason, "%s: %.180s", sn, captured); \
                } else if (sn) { \
                    snprintf(reason, sizeof reason, "signal %s", sn); \
                } else { \
                    snprintf(reason, sizeof reason, "signal %d", sig); \
                } \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@XFAIL|%s|%s|%s|%s:%d|%s\n", \
                                 node->suite, node->name, bug, node->file, node->line, reason); \
                } else { \
                    pc_emit_fmt_(out_fd, "[XFAIL] %s::%s (%s): %s\n", \
                                 node->suite, node->name, bug, reason); \
                } \
                return 3; \
            } \
            if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) != 0) { \
                if (captured[0]) { \
                    snprintf(reason, sizeof reason, "exit %d: %.180s", WEXITSTATUS(wstatus), captured); \
                } else { \
                    snprintf(reason, sizeof reason, "exit %d", WEXITSTATUS(wstatus)); \
                } \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@XFAIL|%s|%s|%s|%s:%d|%s\n", \
                                 node->suite, node->name, bug, node->file, node->line, reason); \
                } else { \
                    pc_emit_fmt_(out_fd, "[XFAIL] %s::%s (%s): %s\n", \
                                 node->suite, node->name, bug, reason); \
                } \
                return 3; \
            } \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|unexpected pass (XPASS) for %s|%s\n", \
                             node->suite, node->name, node->file, node->line, bug, xhint); \
            } else { \
                pc_emit_fmt_(out_fd, "[XPASS] %s::%s (%s:%d): unexpected pass for %s (%s)\n", \
                             node->suite, node->name, node->file, node->line, bug, xhint); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        if (has_msg && msg.status == PC_STATUS_FAIL_) { \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|%s|%s\n", \
                             node->suite, node->name, \
                             msg.file[0] ? msg.file : node->file, \
                             msg.line > 0 ? msg.line : node->line, \
                             msg.diff[0] ? msg.diff : "assertion failed", \
                             msg.hint[0] ? msg.hint : "check assertion"); \
            } else { \
                pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): %s (%s)\n", \
                             node->suite, node->name, \
                             msg.file[0] ? msg.file : node->file, \
                             msg.line > 0 ? msg.line : node->line, \
                             msg.diff, msg.hint); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        if (WIFSIGNALED(wstatus)) { \
            int sig = WTERMSIG(wstatus); \
            const char *sn = pc_sig_name_(sig); \
            char diff[256]; \
            if (sn) snprintf(diff, sizeof diff, "crashed with %s", sn); \
            else snprintf(diff, sizeof diff, "crashed with signal %d", sig); \
            const char *hint = captured[0] ? captured : "unexpected signal in forked test"; \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|%s|%s\n", \
                             node->suite, node->name, node->file, node->line, diff, hint); \
            } else { \
                pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): %s (%s)\n", \
                             node->suite, node->name, node->file, node->line, diff, hint); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        if (!WIFEXITED(wstatus) || WEXITSTATUS(wstatus) != 0) { \
            char diff[256]; \
            snprintf(diff, sizeof diff, "exited with code %d", WIFEXITED(wstatus) ? WEXITSTATUS(wstatus) : -1); \
            const char *hint = captured[0] ? captured : "non-zero exit in forked test"; \
            if (protocol) { \
                pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|%s|%s\n", \
                             node->suite, node->name, node->file, node->line, diff, hint); \
            } else { \
                pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): %s (%s)\n", \
                             node->suite, node->name, node->file, node->line, diff, hint); \
            } \
            return PC_STATUS_FAIL_; \
        } \
        if (protocol) { \
            pc_emit_fmt_(out_fd, "@@PC@@PASS|%s|%s\n", node->suite, node->name); \
        } else { \
            pc_emit_fmt_(out_fd, "[PASS] %s::%s\n", node->suite, node->name); \
        } \
        return PC_STATUS_PASS_; \
    } \
    \
    int pc_test_main(int argc, char **argv) { \
        const char *filter = NULL; \
        bool list_only = false; \
        bool verbose = false; \
        for (int i = 1; i < argc; i++) { \
            if (strcmp(argv[i], "--list") == 0) { \
                list_only = true; \
            } else if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) { \
                verbose = true; \
            } else if (strcmp(argv[i], "--filter") == 0) { \
                if (i + 1 >= argc) { \
                    fprintf(stderr, "pc_test: --filter requires an argument\n"); \
                    return 2; \
                } \
                filter = argv[++i]; \
            } else if (strncmp(argv[i], "--filter=", 9) == 0) { \
                filter = argv[i] + 9; \
            } else { \
                fprintf(stderr, "pc_test: unknown option: %s\n", argv[i]); \
                return 2; \
            } \
        } \
        const char *proto_env = getenv("PC_TEST_PROTOCOL"); \
        bool protocol = (proto_env != NULL && strcmp(proto_env, "1") == 0); \
        if (list_only) { \
            for (const PcTestNode *n = g_pc_head_; n; n = n->next) { \
                if (!pc_match_filter_(n, filter)) continue; \
                if (protocol) printf("@@PC@@LIST|%s|%s\n", n->suite, n->name); \
                else printf("%s::%s\n", n->suite, n->name); \
            } \
            return 0; \
        } \
        int out_fd = dup(STDOUT_FILENO); \
        if (out_fd < 0) out_fd = STDOUT_FILENO; \
        int saved_stdout = dup(STDOUT_FILENO); \
        int saved_stderr = dup(STDERR_FILENO); \
        int devnull_fd = (protocol && !verbose) ? open("/dev/null", O_WRONLY) : -1; \
        int passed = 0, skipped = 0, xfailed = 0, failed = 0; \
        for (const PcTestNode *n = g_pc_head_; n; n = n->next) { \
            if (!pc_match_filter_(n, filter)) continue; \
            if (n->forked || n->xfail) { \
                int st = pc_run_forked_(n, protocol, verbose, out_fd, saved_stdout, saved_stderr, devnull_fd); \
                if (st == PC_STATUS_PASS_) passed++; \
                else if (st == PC_STATUS_SKIP_) skipped++; \
                else if (st == 3) xfailed++; \
                else failed++; \
                continue; \
            } \
            if (protocol && !verbose && devnull_fd >= 0) { \
                fflush(NULL); \
                dup2(devnull_fd, STDOUT_FILENO); \
                dup2(devnull_fd, STDERR_FILENO); \
            } \
            memset(&g_pc_run_, 0, sizeof g_pc_run_); \
            g_pc_run_.active = true; \
            g_pc_run_.in_child = false; \
            g_pc_run_.pipe_wr = -1; \
            if (setjmp(g_pc_run_.jmp) == 0) { \
                n->fn(); \
            } \
            g_pc_run_.active = false; \
            if (protocol && !verbose && devnull_fd >= 0) { \
                fflush(NULL); \
                if (saved_stdout >= 0) dup2(saved_stdout, STDOUT_FILENO); \
                if (saved_stderr >= 0) dup2(saved_stderr, STDERR_FILENO); \
            } \
            if (g_pc_run_.msg.status == PC_STATUS_SKIP_) { \
                skipped++; \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@SKIP|%s|%s|%s\n", n->suite, n->name, \
                                 g_pc_run_.msg.hint[0] ? g_pc_run_.msg.hint : "skipped"); \
                } else { \
                    pc_emit_fmt_(out_fd, "[SKIP] %s::%s: %s\n", n->suite, n->name, \
                                 g_pc_run_.msg.hint[0] ? g_pc_run_.msg.hint : "skipped"); \
                } \
            } else if (g_pc_run_.msg.status == PC_STATUS_FAIL_) { \
                failed++; \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@FAIL|%s|%s|%s:%d|%s|%s\n", \
                                 n->suite, n->name, \
                                 g_pc_run_.msg.file[0] ? g_pc_run_.msg.file : n->file, \
                                 g_pc_run_.msg.line > 0 ? g_pc_run_.msg.line : n->line, \
                                 g_pc_run_.msg.diff[0] ? g_pc_run_.msg.diff : "assertion failed", \
                                 g_pc_run_.msg.hint[0] ? g_pc_run_.msg.hint : "check assertion"); \
                } else { \
                    pc_emit_fmt_(out_fd, "[FAIL] %s::%s (%s:%d): %s (%s)\n", \
                                 n->suite, n->name, \
                                 g_pc_run_.msg.file[0] ? g_pc_run_.msg.file : n->file, \
                                 g_pc_run_.msg.line > 0 ? g_pc_run_.msg.line : n->line, \
                                 g_pc_run_.msg.diff, g_pc_run_.msg.hint); \
                } \
            } else { \
                passed++; \
                if (protocol) { \
                    pc_emit_fmt_(out_fd, "@@PC@@PASS|%s|%s\n", n->suite, n->name); \
                } else { \
                    pc_emit_fmt_(out_fd, "[PASS] %s::%s\n", n->suite, n->name); \
                } \
            } \
        } \
        if (!protocol) { \
            pc_emit_fmt_(out_fd, "%d passed, %d skipped, %d xfail, %d failed\n", \
                         passed, skipped, xfailed, failed); \
        } \
        if (devnull_fd >= 0) close(devnull_fd); \
        if (saved_stdout >= 0) close(saved_stdout); \
        if (saved_stderr >= 0) close(saved_stderr); \
        if (out_fd != STDOUT_FILENO && out_fd >= 0) close(out_fd); \
        return failed == 0 ? 0 : 1; \
    } \
    int main(int argc, char **argv) { \
        return pc_test_main(argc, argv); \
    }

#endif
