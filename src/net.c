/* NXT Retro Tube — network family (2.8.8).
 * Since December 2026 YouTube answers 403 to every player request from some addresses
 * ("Unable to download API page: HTTP Error 403"), for all token-less clients, and a new yt-dlp
 * does not change that: the address is refused, not the program. A home connection usually has
 * two addresses, an IPv4 one (often shared by many customers) and an IPv6 one; when one of them is
 * refused, the other one often is not. Every lookup in the app (our HTTPS client and FFmpeg, both
 * linked in) goes through getaddrinfo, wrapped here (-Wl,--wrap=getaddrinfo): with a family chosen,
 * only addresses of that family are used. yt-dlp gets --force-ipv4 / --force-ipv6 (yt.c).
 * The family that worked is kept in data/network-mode.txt for the next start.
 * SPDX-License-Identifier: GPL-3.0-only */
#include "app.h"
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static int net_mode;          /* 0 = as the system chooses, 4 = IPv4 only, 6 = IPv6 only */
static int net_gen;           /* changes with the mode: yt-dlp helpers restart on it */

int __real_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);
int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res) {
    int m = __atomic_load_n(&net_mode, __ATOMIC_RELAXED);
    if (m && node && strcmp(node, "localhost") && strncmp(node, "127.", 4) && (!hints || hints->ai_family == AF_UNSPEC)) {
        struct addrinfo h;
        if (hints) h = *hints; else { memset(&h, 0, sizeof(h)); h.ai_flags = AI_V4MAPPED | AI_ADDRCONFIG; }
        h.ai_family = m == 6 ? AF_INET6 : AF_INET;
        int r = __real_getaddrinfo(node, service, &h, res);
        if (!r) return 0;
    }
    return __real_getaddrinfo(node, service, hints, res);
}

int Net_mode(void) { return __atomic_load_n(&net_mode, __ATOMIC_RELAXED); }
int Net_gen(void) { return __atomic_load_n(&net_gen, __ATOMIC_RELAXED); }
const char *Net_label(int m) { return m == 4 ? "IPv4" : m == 6 ? "IPv6" : "IPv4/IPv6 (system)"; }
void Net_setMode(int m) {
    if (m != 4 && m != 6) m = 0;
    __atomic_store_n(&net_mode, m, __ATOMIC_RELAXED);
    __atomic_add_fetch(&net_gen, 1, __ATOMIC_RELAXED);
}
static void mode_path(char *p, size_t n) { snprintf(p, n, "%s/network-mode.txt", paths.data); }
void Net_save(void) {
    char p[1100]; mode_path(p, sizeof(p));
    int m = Net_mode();
    if (!m) { unlink(p); return; }
    FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%d\n", m); fclose(f); }
}
/* can this device reach YouTube over that family at all (a connect, nothing sent)? */
static bool family_works(int fam) {
    struct addrinfo h, *res = NULL; memset(&h, 0, sizeof(h)); h.ai_family = fam; h.ai_socktype = SOCK_STREAM;
    if (__real_getaddrinfo("www.youtube.com", "443", &h, &res) || !res) return false;
    bool ok = false;
    for (struct addrinfo *a = res; a && !ok; a = a->ai_next) {
        int s = socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0); if (s < 0) continue;
        if (!connect(s, a->ai_addr, a->ai_addrlen)) ok = true;
        else if (errno == EINPROGRESS) {
            struct pollfd pf = {s, POLLOUT, 0};
            int e = 0; socklen_t el = sizeof(e);
            if (poll(&pf, 1, 3000) == 1 && !getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &el) && !e) ok = true;
        }
        close(s);
    }
    freeaddrinfo(res);
    return ok;
}
static void *check_saved(void *arg) {
    int m = (int)(intptr_t)arg;
    if (family_works(m == 6 ? AF_INET6 : AF_INET)) { Net_setMode(m); Log_msg("network: using %s (it worked with YouTube before)", Net_label(m)); }
    else Log_msg("network: %s saved but not reachable here, using the system's choice", Net_label(m));
    return NULL;
}
/* at start: the family that worked last time, once this network is seen to have it */
void Net_init(void) {
    char p[1100], line[16] = ""; mode_path(p, sizeof(p));
    FILE *f = fopen(p, "r"); if (!f) return;
    if (!fgets(line, sizeof(line), f)) line[0] = 0;
    fclose(f);
    int m = atoi(line); if (m != 4 && m != 6) return;
    pthread_t t;
    if (!pthread_create(&t, NULL, check_saved, (void *)(intptr_t)m)) pthread_detach(t);
}
