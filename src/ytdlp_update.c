/* Automatic yt-dlp update with rollback (2.8.1).
 *
 * YouTube changes often and yt-dlp follows within days. Once a day (Wi-Fi, not while a
 * video plays, enough battery) the app reads yt-dlp's official SHA2-256SUMS from its
 * latest GitHub release; when the Linux ARM64 build differs from the one installed it
 *   1. downloads yt-dlp_linux_aarch64.zip (slowly while a video plays) and checks its SHA-256,
 *   2. unpacks it next to the app (.ota/ytdlp/stage) and tests it there:
 *      "--version", then the app's own helper (start, ping, one real video),
 *   3. swaps it in (yt-dlp-runtime), keeping the old one as yt-dlp-prev.
 * The first uses are watched: if the new one cannot start or keeps failing in ways that are
 * not the network's or the video's fault, the previous one comes back by itself and that
 * build is not tried again. Settings also has "back to the previous yt-dlp".
 * Only TLS-verified downloads from github.com are used; a wrong clock just delays the update.
 * SPDX-License-Identifier: GPL-3.0-only */
#include "app.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <libavformat/avio.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <mbedtls/sha256.h>

bool Ota_unzip(const char *zip, const char *dest);
int Ota_rmTree(const char *p);
bool Ota_busy(void);
char **Yt_env(void);
bool Yt_pauseHelpers(int wait_ms);
void Yt_resumeHelpers(void);

#define REL_BASE "https://github.com/yt-dlp/yt-dlp/releases/latest/download"
#define ASSET "yt-dlp_linux_aarch64.zip"
#define TEST_VIDEO "jNQXAC9IVRw"          /* "Me at the zoo": the oldest, always there */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int ustate = YTDLP_IDLE;
static volatile int uprogress;
static char umsg[200];
static bool running_thread, manual_req, manual_run;
static Uint32 started_at, next_try;
static volatile bool busy_hint;        /* a video plays: download slowly */
/* state file (data/ytdlp-update.txt): key value per line */
static long long last_check;
static char bad_sha[65], probation_sha[65];
static int probation_ok, probation_bad, start_fails;

static void set_msg(int st, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_msg(int st, const char *fmt, ...) {
    pthread_mutex_lock(&lock);
    ustate = st;
    va_list ap; va_start(ap, fmt); vsnprintf(umsg, sizeof(umsg), fmt, ap); va_end(ap);
    pthread_mutex_unlock(&lock);
    Log_msg("yt-dlp update: %s", umsg);
}
static void rt_path(char *p, size_t n, const char *name) { snprintf(p, n, "%s/%s", paths.bin, name); }
static void work_path(char *p, size_t n, const char *name) { snprintf(p, n, "%s/.ota/ytdlp%s%s", paths.app, name ? "/" : "", name ? name : ""); }
static bool read_line(const char *p, char *out, size_t n) {
    FILE *f = fopen(p, "r"); if (!f) return false;
    bool ok = fgets(out, (int)n, f) != NULL; fclose(f);
    if (ok) { size_t l = strlen(out); while (l && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' ')) out[--l] = 0; }
    return ok && *out;
}
static void write_line(const char *p, const char *s) { FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%s\n", s); fclose(f); } }
static bool exists(const char *p) { struct stat st; return !stat(p, &st); }

static void state_path(char *p, size_t n) { snprintf(p, n, "%s/ytdlp-update.txt", paths.data); }
static void state_load(void) {
    char p[1100]; state_path(p, sizeof(p));
    FILE *f = fopen(p, "r"); char line[200];
    while (f && fgets(line, sizeof(line), f)) {
        char k[40], v[100] = "";
        if (sscanf(line, "%39s %99s", k, v) < 1) continue;
        if (!strcmp(k, "last_check")) last_check = atoll(v);
        else if (!strcmp(k, "bad")) snprintf(bad_sha, sizeof(bad_sha), "%s", v);
        else if (!strcmp(k, "probation")) snprintf(probation_sha, sizeof(probation_sha), "%s", v);
        else if (!strcmp(k, "probation_ok")) probation_ok = atoi(v);
        else if (!strcmp(k, "probation_bad")) probation_bad = atoi(v);
    }
    if (f) fclose(f);
}
static void state_save(void) {
    char p[1100]; state_path(p, sizeof(p));
    FILE *f = fopen(p, "w"); if (!f) return;
    fprintf(f, "last_check %lld\nbad %s\nprobation %s\nprobation_ok %d\nprobation_bad %d\n",
            last_check, bad_sha[0] ? bad_sha : "-", probation_sha[0] ? probation_sha : "-", probation_ok, probation_bad);
    fclose(f);
}
static void norm(char *s) { if (!strcmp(s, "-")) *s = 0; }

/* version / SHA-256 of a runtime directory */
static void rt_info(const char *dir, char *ver, size_t vn, char *sha, size_t sn) {
    char p[1300];
    if (ver) { snprintf(p, sizeof(p), "%s/.nxt-version", dir); if (!read_line(p, ver, vn)) snprintf(ver, vn, "?"); }
    if (sha) { snprintf(p, sizeof(p), "%s/.nxt-sha", dir); if (!read_line(p, sha, sn)) *sha = 0; }
}
const char *Ytdlp_version(void) {
    static char v[40]; char d[1100]; rt_path(d, sizeof(d), "yt-dlp-runtime"); rt_info(d, v, sizeof(v), NULL, 0); return v;
}
const char *Ytdlp_prevVersion(void) {
    static char v[40]; char d[1100]; rt_path(d, sizeof(d), "yt-dlp-prev");
    char x[1300]; snprintf(x, sizeof(x), "%s/yt-dlp", d);
    if (!exists(x)) return NULL;
    rt_info(d, v, sizeof(v), NULL, 0); return v;
}
int Ytdlp_state(void) { return ustate; }
int Ytdlp_progress(void) { return uprogress; }
const char *Ytdlp_message(void) { static char m[200]; pthread_mutex_lock(&lock); snprintf(m, sizeof(m), "%s", umsg); pthread_mutex_unlock(&lock); return m; }

/* ---------- network ---------- */
static AVIOContext *open_https(const char *url) {
    char ca[1200]; snprintf(ca, sizeof(ca), "%s/res/cacert.pem", paths.app);
    AVDictionary *o = NULL;
    av_dict_set(&o, "ca_file", ca, 0);
    av_dict_set(&o, "tls_verify", "1", 0);          /* nothing signs these files but GitHub's TLS */
    av_dict_set(&o, "timeout", "20000000", 0); av_dict_set(&o, "rw_timeout", "20000000", 0);
    av_dict_set(&o, "user_agent", "NXT-Retro-Tube/" APP_VERSION, 0);
    AVIOContext *io = NULL;
    int r = avio_open2(&io, url, AVIO_FLAG_READ, NULL, &o);
    av_dict_free(&o);
    if (r < 0) { Log_msg("yt-dlp update: %s: %s", url, av_err2str(r)); return NULL; }
    return io;
}
/* the SHA-256 of the ARM64 zip in yt-dlp's latest release */
static const char *rel_base(void) { const char *b = getenv("NXT_TUBE_YTDLP_BASE"); return b && *b ? b : REL_BASE; }   /* QA: a local server */
static bool latest_sha(char *sha, size_t n) {
    char u[600]; snprintf(u, sizeof(u), "%s/SHA2-256SUMS", rel_base());
    AVIOContext *io = open_https(u);
    if (!io) return false;
    char buf[16384]; int got = 0;
    for (;;) { int r = avio_read(io, (unsigned char *)buf + got, (int)sizeof(buf) - 1 - got); if (r <= 0) break; got += r; if (got >= (int)sizeof(buf) - 1) break; }
    avio_closep(&io);
    buf[got] = 0;
    for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
        char h[80], f[120];
        if (sscanf(line, "%79s %119s", h, f) == 2 && strlen(h) == 64 && !strcmp(f, ASSET)) { snprintf(sha, n, "%s", h); return true; }
    }
    return false;
}
static bool download(const char *url, const char *out, const char *want_sha) {
    AVIOContext *io = open_https(url);
    if (!io) return false;
    int64_t total = avio_size(io);
    char part[1300]; snprintf(part, sizeof(part), "%s.part", out);
    FILE *f = fopen(part, "wb");
    if (!f) { avio_closep(&io); return false; }
    mbedtls_sha256_context sh; mbedtls_sha256_init(&sh); mbedtls_sha256_starts(&sh, 0);
    static unsigned char buf[65536]; int64_t got = 0; bool ok = true;
    for (;;) {
        int r = avio_read(io, buf, sizeof(buf));
        if (r <= 0) break;
        if (fwrite(buf, 1, r, f) != (size_t)r) { ok = false; break; }
        mbedtls_sha256_update(&sh, buf, r); got += r;
        if (total > 0) uprogress = (int)(got * 100 / total);
        if (got > (200LL << 20)) { ok = false; break; }
        if (busy_hint) usleep(60000);              /* a video plays: about 1 MB/s at most */
    }
    avio_closep(&io);
    if (fclose(f)) ok = false;
    unsigned char d[32]; char hex[65]; mbedtls_sha256_finish(&sh, d); mbedtls_sha256_free(&sh);
    for (int i = 0; i < 32; i++) sprintf(hex + i * 2, "%02x", d[i]);
    if (ok && got > 0 && !strcmp(hex, want_sha)) return !rename(part, out);
    Log_msg("yt-dlp update: download %lld bytes, checksum %s", (long long)got, strcmp(hex, want_sha) ? "wrong" : "ok");
    unlink(part);
    return false;
}

/* ---------- testing a runtime ---------- */
typedef struct { pid_t pid; int in, out; char buf[65536]; size_t len; } Proc;
static bool proc_start(Proc *p, const char *dir, const char *const *args) {
    char exe[1300]; snprintf(exe, sizeof(exe), "%s/yt-dlp", dir);
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC)) return false;
    if (pipe2(out, O_CLOEXEC)) { close(in[0]); close(in[1]); return false; }
    char errp[1100]; snprintf(errp, sizeof(errp), "%s/ytdlp-selftest.txt", paths.cache);
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, errp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    char **env = Yt_env();
    int rc = posix_spawn(&p->pid, exe, &fa, NULL, (char *const *)args, env);
    posix_spawn_file_actions_destroy(&fa); free(env);
    close(in[0]); close(out[1]);
    if (rc) { close(in[1]); close(out[0]); p->pid = 0; return false; }
    setpriority(PRIO_PROCESS, p->pid, 10);          /* the test never makes the app stutter */
    p->in = in[1]; p->out = out[0]; p->len = 0;
    return true;
}
/* next line starting with prefix (or any line when prefix is NULL), within timeout */
static bool proc_line(Proc *p, const char *prefix, int timeout_ms, char *line, size_t ln) {
    Uint32 until = SDL_GetTicks() + timeout_ms;
    for (;;) {
        char *nl;
        while ((nl = memchr(p->buf, '\n', p->len))) {
            size_t n = nl - p->buf; *nl = 0;
            bool hit = !prefix || !strncmp(p->buf, prefix, strlen(prefix));
            if (hit) snprintf(line, ln, "%s", p->buf + (prefix ? strlen(prefix) : 0));
            memmove(p->buf, nl + 1, p->len - n - 1); p->len -= n + 1;
            if (hit) return true;
        }
        int left = (int)(until - SDL_GetTicks());
        if (left <= 0) return false;
        struct pollfd pf = {p->out, POLLIN, 0};
        if (poll(&pf, 1, left > 500 ? 500 : left) <= 0) continue;
        if (p->len >= sizeof(p->buf) - 1) p->len = 0;
        ssize_t r = read(p->out, p->buf + p->len, sizeof(p->buf) - 1 - p->len);
        if (r > 0) p->len += r; else if (r == 0 || errno != EINTR) return false;
    }
}
static void proc_stop(Proc *p) {
    if (p->pid <= 0) return;
    close(p->in);
    int st; bool gone = false;
    for (int i = 0; i < 40 && !gone; i++) { if (waitpid(p->pid, &st, WNOHANG) == p->pid) gone = true; else usleep(50000); }
    if (!gone) { kill(p->pid, SIGKILL); waitpid(p->pid, &st, 0); }
    close(p->out); p->pid = 0;
}
static bool proc_send(Proc *p, const char *s) { size_t n = strlen(s); return write(p->in, s, n) == (ssize_t)n; }
/* 1 = works, 0 = broken, -1 = could not tell (no network, YouTube busy) */
static int self_test(const char *dir, char *ver, size_t vn) {
    Proc p = {0};
    const char *va[] = {"yt-dlp", "--version", NULL};
    char line[2048] = "";
    if (!proc_start(&p, dir, va)) return 0;
    bool got = proc_line(&p, NULL, 120000, line, sizeof(line));
    proc_stop(&p);
    if (!got || strlen(line) < 8 || line[4] != '.') { Log_msg("yt-dlp update: test: --version gave \"%s\"", line); return 0; }
    snprintf(ver, vn, "%s", line);
    char deno[1200], plugins[1200];
    snprintf(deno, sizeof(deno), "deno:%s/deno", paths.bin);
    snprintf(plugins, sizeof(plugins), "%s/yt-dlp-plugins", paths.bin);
    int fam = Net_mode();     /* the IP family that works with YouTube here (2.8.8) */
    const char *sa[] = {"yt-dlp", "--ignore-config", "--quiet", "--no-warnings", "--no-progress", "--socket-timeout", "15",
                        "--js-runtimes", deno, "--plugin-dirs", plugins, fam == 4 ? "--force-ipv4" : fam == 6 ? "--force-ipv6" : "nxttube:serve",
                        fam ? "nxttube:serve" : NULL, NULL};
    if (!proc_start(&p, dir, sa)) return 0;
    int verdict = 0;
    if (!proc_line(&p, "@@NXT ", 120000, line, sizeof(line)) || !strstr(line, "\"ready\"")) { Log_msg("yt-dlp update: test: helper did not start"); goto out; }
    if (!proc_send(&p, "{\"op\":\"ping\"}\n") || !proc_line(&p, "@@NXT ", 30000, line, sizeof(line)) || !strstr(line, "pong")) { Log_msg("yt-dlp update: test: no answer to ping"); goto out; }
    /* one real video through yt-dlp's own default clients (JS player solved with Deno) */
    if (!proc_send(&p, "{\"op\":\"resolve\",\"id\":\"" TEST_VIDEO "\",\"clients\":[\"default\"],\"budget\":90}\n") ||
        !proc_line(&p, "@@NXT ", 150000, line, sizeof(line))) { Log_msg("yt-dlp update: test: no answer for the test video"); verdict = -1; goto out; }
    if (strstr(line, "\"ok\":true") && strstr(line, "\"formats\"")) verdict = 1;
    else {
        bool net = strstr(line, "429") || strstr(line, "Unable to download") || strstr(line, "timed out") || strstr(line, "Network") ||
                   strstr(line, "resolve") || strstr(line, "connect") || strstr(line, "Sign in to confirm") || strstr(line, "SSL");
        Log_msg("yt-dlp update: test video: %.200s", line);
        verdict = net ? -1 : 0;
    }
out:
    proc_stop(&p);
    return verdict;
}

/* ---------- swapping ---------- */
/* stage -> yt-dlp-runtime, the current one -> yt-dlp-prev (older prev deleted) */
static bool swap_in(const char *stage) {
    char rt[1100], prev[1100];
    rt_path(rt, sizeof(rt), "yt-dlp-runtime"); rt_path(prev, sizeof(prev), "yt-dlp-prev");
    Ota_rmTree(prev);
    if (exists(rt) && rename(rt, prev)) { Log_msg("yt-dlp update: cannot move the old runtime: %s", strerror(errno)); return false; }
    if (rename(stage, rt)) { Log_msg("yt-dlp update: cannot move the new runtime: %s", strerror(errno)); rename(prev, rt); return false; }
    sync();
    return true;
}
/* yt-dlp-prev <-> yt-dlp-runtime */
static bool swap_back(void) {
    char rt[1100], prev[1100], tmp[1100];
    rt_path(rt, sizeof(rt), "yt-dlp-runtime"); rt_path(prev, sizeof(prev), "yt-dlp-prev"); rt_path(tmp, sizeof(tmp), "yt-dlp-swap");
    Ota_rmTree(tmp);
    if (rename(rt, tmp)) return false;
    if (rename(prev, rt)) { rename(tmp, rt); return false; }
    if (rename(tmp, prev)) Log_msg("yt-dlp update: could not keep the replaced runtime");
    sync();
    return true;
}
static bool apply_live(bool (*fn)(void *), void *arg) {
    if (Download_busy()) return false;
    if (!Yt_pauseHelpers(20000)) return false;
    bool ok = fn(arg);
    Yt_resumeHelpers();
    return ok;
}
static bool do_swap_in(void *stage) { return swap_in((const char *)stage); }
static bool do_swap_back(void *unused) { (void)unused; return swap_back(); }
static void start_probation(void) {
    char d[1100], sha[65]; rt_path(d, sizeof(d), "yt-dlp-runtime"); rt_info(d, NULL, 0, sha, sizeof(sha));
    pthread_mutex_lock(&lock);
    snprintf(probation_sha, sizeof(probation_sha), "%s", sha[0] ? sha : "new");
    probation_ok = probation_bad = start_fails = 0;
    state_save();
    pthread_mutex_unlock(&lock);
}

/* ---------- the update thread ---------- */
static void *update_thread(void *arg) {
    (void)arg;
    char top[1100], zip[1100], stage[1100], ready[1100], rt[1100];
    work_path(top, sizeof(top), NULL); work_path(zip, sizeof(zip), "new.zip");
    work_path(stage, sizeof(stage), "stage"); work_path(ready, sizeof(ready), "ready");
    rt_path(rt, sizeof(rt), "yt-dlp-runtime");
    char dotota[1100]; snprintf(dotota, sizeof(dotota), "%s/.ota", paths.app); mkdir(dotota, 0755); mkdir(top, 0755);
    set_msg(YTDLP_CHECKING, "%s", T("Đang kiểm tra yt-dlp mới…"));
    char want[65] = "", have[65] = "", ver[40];
    rt_info(rt, ver, sizeof(ver), have, sizeof(have));
    if (!latest_sha(want, sizeof(want))) { set_msg(YTDLP_ERROR, "%s", T("Chưa kiểm tra được yt-dlp mới (mạng / giờ máy) · thử lại sau")); goto out; }
    pthread_mutex_lock(&lock); last_check = time(NULL); state_save(); pthread_mutex_unlock(&lock);
    if (!strcmp(want, have)) { set_msg(YTDLP_UPTODATE, T("yt-dlp %s là bản mới nhất"), ver); goto out; }
    /* a version marked bad is skipped by the daily check; asking in Settings tries it again (2.8.7) */
    if (!strcmp(want, bad_sha) && !manual_run) { set_msg(YTDLP_UPTODATE, "%s", T("Bản yt-dlp mới nhất đã thử không chạy được · giữ bản đang dùng")); goto out; }
    {   char rsha[65] = ""; char rp[1300]; snprintf(rp, sizeof(rp), "%s/.nxt-sha", ready);
        if (read_line(rp, rsha, sizeof(rsha)) && !strcmp(rsha, want)) { set_msg(YTDLP_READY, "%s", T("yt-dlp mới đã sẵn sàng · dùng từ lần mở app sau")); goto out; } }
    struct statvfs vs;
    if (!statvfs(paths.app, &vs) && (unsigned long long)vs.f_bavail * vs.f_frsize < (180ULL << 20)) {
        set_msg(YTDLP_ERROR, "%s", T("Thẻ nhớ còn ít chỗ (cần ~180 MB) · chưa cập nhật yt-dlp")); goto out;
    }
    set_msg(YTDLP_DOWNLOADING, "%s", T("Đang tải yt-dlp mới…"));
    uprogress = 0;
    Ota_rmTree(stage); Ota_rmTree(ready); unlink(zip);
    char zurl[600]; snprintf(zurl, sizeof(zurl), "%s/" ASSET, rel_base());
    if (!download(zurl, zip, want)) { set_msg(YTDLP_ERROR, "%s", T("Tải yt-dlp lỗi · thử lại sau")); goto out; }
    mkdir(stage, 0755);
    bool unz = Ota_unzip(zip, stage);
    unlink(zip);
    if (!unz) { Ota_rmTree(stage); set_msg(YTDLP_ERROR, "%s", T("Giải nén yt-dlp lỗi (thẻ nhớ đầy?)")); goto out; }
    {   char a[1300], b[1300]; snprintf(a, sizeof(a), "%s/yt-dlp_linux_aarch64", stage); snprintf(b, sizeof(b), "%s/yt-dlp", stage);
        if (rename(a, b)) { Ota_rmTree(stage); set_msg(YTDLP_ERROR, "%s", T("Gói yt-dlp lạ · bỏ qua")); goto out; }
        chmod(b, 0755);
        snprintf(a, sizeof(a), "%s/.nxt-sha", stage); write_line(a, want); }
    set_msg(YTDLP_TESTING, "%s", T("Đang chạy thử yt-dlp mới…"));
    char nver[40] = "";
    int t = self_test(stage, nver, sizeof(nver));
    /* the test video failing says little when YouTube refuses this network or device right now
     * (bot check, no playable formats): the yt-dlp in use answers the same test; if it fails too,
     * nothing is marked bad and nothing is swapped, the check runs again later (2.8.7) */
    if (t != 1) {
        char cver[40] = "";
        int c = self_test(rt, cver, sizeof(cver));
        Log_msg("yt-dlp update: new %s test %d, current %s test %d", nver[0] ? nver : "?", t, cver[0] ? cver : "?", c);
        if (c != 1) {
            Ota_rmTree(stage);
            pthread_mutex_lock(&lock); last_check = 0; if (!strcmp(bad_sha, want)) bad_sha[0] = 0; state_save(); pthread_mutex_unlock(&lock);
            set_msg(YTDLP_ERROR, "%s", T("YouTube đang chặn video mẫu · chưa thử được yt-dlp mới, thử lại sau"));
            goto out;
        }
        if (t < 0) {
            Ota_rmTree(stage);
            set_msg(YTDLP_ERROR, "%s", T("Chưa thử được yt-dlp mới (mạng) · thử lại sau"));
            goto out;
        }
    }
    if (t == 0) {
        Ota_rmTree(stage);
        pthread_mutex_lock(&lock); snprintf(bad_sha, sizeof(bad_sha), "%s", want); state_save(); pthread_mutex_unlock(&lock);
        set_msg(YTDLP_ERROR, "%s", T("yt-dlp mới chạy thử không được · giữ bản đang dùng"));
        goto out;
    }
    {   char a[1300]; snprintf(a, sizeof(a), "%s/.nxt-version", stage); write_line(a, nver); }
    if (rename(stage, ready)) { Ota_rmTree(stage); set_msg(YTDLP_ERROR, "%s", T("Không chuẩn bị được yt-dlp mới")); goto out; }
    if (apply_live(do_swap_in, ready)) {
        start_probation();
        set_msg(YTDLP_DONE, T("Đã cập nhật yt-dlp %s → %s"), ver, nver);
    } else set_msg(YTDLP_READY, T("yt-dlp %s sẵn sàng · dùng từ lần mở app sau"), nver);
out:
    pthread_mutex_lock(&lock); running_thread = false; pthread_mutex_unlock(&lock);
    return NULL;
}
static bool spawn_thread(void *(*fn)(void *)) {
    pthread_mutex_lock(&lock);
    if (running_thread) { pthread_mutex_unlock(&lock); return false; }
    running_thread = true;
    pthread_mutex_unlock(&lock);
    pthread_t t;
    if (pthread_create(&t, NULL, fn, NULL)) { pthread_mutex_lock(&lock); running_thread = false; pthread_mutex_unlock(&lock); return false; }
    pthread_detach(t);
    return true;
}
bool Ytdlp_checkNow(void) { manual_req = true; return true; }

/* ---------- rollback ---------- */
static volatile bool rollback_req; static char rollback_why[120];
static void *rollback_thread(void *arg) {
    (void)arg;
    char rt[1100], sha[65], ver[40], pv[40];
    rt_path(rt, sizeof(rt), "yt-dlp-runtime"); rt_info(rt, ver, sizeof(ver), sha, sizeof(sha));
    const char *p = Ytdlp_prevVersion(); snprintf(pv, sizeof(pv), "%s", p ? p : "?");
    bool ok = false;
    for (int i = 0; i < 30 && !ok; i++) { ok = apply_live(do_swap_back, NULL); if (!ok) sleep(10); }
    pthread_mutex_lock(&lock);
    if (ok) { if (sha[0]) snprintf(bad_sha, sizeof(bad_sha), "%s", sha); probation_sha[0] = 0; probation_ok = probation_bad = start_fails = 0; state_save(); }
    running_thread = false;
    pthread_mutex_unlock(&lock);
    if (ok) set_msg(YTDLP_ROLLEDBACK, T("Đã quay về yt-dlp %s (%s không dùng được: %s)"), pv, ver, rollback_why);
    else set_msg(YTDLP_ERROR, "%s", T("Chưa quay về được bản yt-dlp trước · thử lại sau"));
    return NULL;
}
bool Ytdlp_rollback(const char *why) {
    if (!Ytdlp_prevVersion()) return false;
    snprintf(rollback_why, sizeof(rollback_why), "%s", why ? why : "");
    return spawn_thread(rollback_thread);
}
/* the helpers say how the current runtime does (yt.c) */
void Ytdlp_report(int what, const char *detail) {
    pthread_mutex_lock(&lock);
    bool watching = probation_sha[0] != 0, roll = false;
    if (watching) {
        if (what == YTDLP_WORKS) {
            if (++probation_ok >= 5) { Log_msg("yt-dlp update: the new yt-dlp works (5 answers): kept"); probation_sha[0] = 0; state_save(); }
        } else {
            if (!strcmp(detail, "start")) start_fails++; else probation_bad++;
            Log_msg("yt-dlp update: new yt-dlp failed (%s): %d start failures, %d errors, %d good answers", detail, start_fails, probation_bad, probation_ok);
            state_save();
            if (start_fails >= 2 || (probation_bad >= 3 && probation_ok == 0)) roll = true;
        }
    }
    pthread_mutex_unlock(&lock);
    if (roll) Ytdlp_rollback(start_fails >= 2 ? T("không khởi động") : T("lỗi liên tục"));
}

/* ---------- life cycle ---------- */
void Ytdlp_init(void) {
    started_at = SDL_GetTicks();
    state_load(); norm(bad_sha); norm(probation_sha);
    /* a tested runtime left for this start */
    char ready[1100], x[1300]; work_path(ready, sizeof(ready), "ready"); snprintf(x, sizeof(x), "%s/yt-dlp", ready);
    if (exists(x)) {
        char v[40]; rt_info(ready, v, sizeof(v), NULL, 0);
        if (swap_in(ready)) { Log_msg("yt-dlp update: now using %s", v); start_probation(); snprintf(umsg, sizeof(umsg), T("Đã cập nhật yt-dlp lên %s"), v); ustate = YTDLP_DONE; }
    } else Ota_rmTree(ready);
    char st[1100]; work_path(st, sizeof(st), "stage"); Ota_rmTree(st);   /* half-done work of a killed app */
    Log_msg("yt-dlp %s%s%s, automatic update %s", Ytdlp_version(), probation_sha[0] ? " (new, under watch)" : "",
            Ytdlp_prevVersion() ? ", previous kept" : "", S.ytdlp_auto ? "on" : "off");
    if (getenv("NXT_TUBE_YTDLP_NOW")) manual_req = true;   /* QA */
}
void Ytdlp_tick(Uint32 now, bool video_busy) {
    busy_hint = video_busy;
    if (running_thread) return;
    if (rollback_req) { rollback_req = false; return; }
    bool manual = manual_req;
    if (!manual && !S.ytdlp_auto) return;
    if (!manual && (now - started_at < 4 * 60000u || video_busy)) return;   /* settled, and not during a video */
    if (next_try && (Sint32)(now - next_try) < 0 && !manual) return;
    next_try = now + 15 * 60000u;
    long long t = time(NULL);
    if (!manual && last_check > 1600000000LL && t > last_check && t - last_check < 20 * 3600) return;   /* once a day */
    SysStatus ss; Sys_status(&ss);
    if (ss.wifi <= 0 && !getenv("NXT_TUBE_YTDLP_BASE")) return;
    if (!manual && ss.battery >= 0 && ss.battery < 25 && !ss.charging) return;
    if (Ota_busy()) return;
    manual_req = false;
    manual_run = manual;
    spawn_thread(update_thread);
}
