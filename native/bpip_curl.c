#include <curl/curl.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Lazy-loaded libcurl function pointers via dlopen(3).
 * Keeping libcurl out of DT_NEEDED / LC_LOAD_DYLIB avoids ~2.5 ms and ~3.5 MiB
 * of dynamic linker / TLS / Kerberos load overhead on local and warm-cache commands
 * (`list`, `freeze`, `check`, warm `install`, warm `resolve`), while giving full
 * native HTTP/2 multiplexing + zlib gzip + OS TLS roots on the very first cold miss.
 */
typedef CURLcode (*fn_curl_global_init)(long);
typedef CURL *(*fn_curl_easy_init)(void);
typedef CURLcode (*fn_curl_easy_setopt)(CURL *, CURLoption, ...);
typedef CURLcode (*fn_curl_easy_getinfo)(CURL *, CURLINFO, ...);
typedef void (*fn_curl_easy_cleanup)(CURL *);
typedef struct curl_slist *(*fn_curl_slist_append)(struct curl_slist *, const char *);
typedef void (*fn_curl_slist_free_all)(struct curl_slist *);
typedef CURLM *(*fn_curl_multi_init)(void);
typedef CURLMcode (*fn_curl_multi_setopt)(CURLM *, CURLMoption, ...);
typedef CURLMcode (*fn_curl_multi_add_handle)(CURLM *, CURL *);
typedef CURLMcode (*fn_curl_multi_remove_handle)(CURLM *, CURL *);
typedef CURLMcode (*fn_curl_multi_perform)(CURLM *, int *);
typedef CURLMsg *(*fn_curl_multi_info_read)(CURLM *, int *);
typedef CURLMcode (*fn_curl_multi_poll)(CURLM *, struct curl_waitfd *, unsigned int, int, int *);
typedef CURLMcode (*fn_curl_multi_wakeup)(CURLM *);

static fn_curl_global_init p_curl_global_init;
static fn_curl_easy_init p_curl_easy_init;
static fn_curl_easy_setopt p_curl_easy_setopt;
static fn_curl_easy_getinfo p_curl_easy_getinfo;
static fn_curl_easy_cleanup p_curl_easy_cleanup;
static fn_curl_slist_append p_curl_slist_append;
static fn_curl_slist_free_all p_curl_slist_free_all;
static fn_curl_multi_init p_curl_multi_init;
static fn_curl_multi_setopt p_curl_multi_setopt;
static fn_curl_multi_add_handle p_curl_multi_add_handle;
static fn_curl_multi_remove_handle p_curl_multi_remove_handle;
static fn_curl_multi_perform p_curl_multi_perform;
static fn_curl_multi_info_read p_curl_multi_info_read;
static fn_curl_multi_poll p_curl_multi_poll;
static fn_curl_multi_wakeup p_curl_multi_wakeup;

static int load_libcurl_symbols(void) {
    static const char *candidates[] = {
#if defined(__APPLE__)
        "/usr/lib/libcurl.4.dylib",
        "libcurl.4.dylib",
        "libcurl.dylib",
#else
        "libcurl.so.4",
        "libcurl.so",
#endif
        NULL
    };
    void *h = NULL;
    for (int i = 0; candidates[i] != NULL; i++) {
        h = dlopen(candidates[i], RTLD_NOW | RTLD_LOCAL);
        if (h) break;
    }
    if (!h) return -1;

#define LOAD_SYM(name)                                      \
    do {                                                    \
        p_##name = (fn_##name)dlsym(h, #name);              \
        if (!p_##name) return -1;                           \
    } while (0)

    LOAD_SYM(curl_global_init);
    LOAD_SYM(curl_easy_init);
    LOAD_SYM(curl_easy_setopt);
    LOAD_SYM(curl_easy_getinfo);
    LOAD_SYM(curl_easy_cleanup);
    LOAD_SYM(curl_slist_append);
    LOAD_SYM(curl_slist_free_all);
    LOAD_SYM(curl_multi_init);
    LOAD_SYM(curl_multi_setopt);
    LOAD_SYM(curl_multi_add_handle);
    LOAD_SYM(curl_multi_remove_handle);
    LOAD_SYM(curl_multi_perform);
    LOAD_SYM(curl_multi_info_read);
    LOAD_SYM(curl_multi_poll);
    LOAD_SYM(curl_multi_wakeup);
#undef LOAD_SYM
    return 0;
}

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
    uint64_t max_bytes;
    int overflow;
} MemBuf;

static size_t mem_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t n = size * nmemb;
    if (n == 0) return 0;
    MemBuf *b = (MemBuf *)userdata;
    if (b->max_bytes > 0 && (uint64_t)b->len + (uint64_t)n > b->max_bytes) {
        b->overflow = 1;
        return 0;
    }
    if (b->len + n > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 32768;
        while (ncap < b->len + n) ncap *= 2;
        uint8_t *nb = (uint8_t *)realloc(b->data, ncap);
        if (!nb) {
            b->overflow = 1;
            return 0;
        }
        b->data = nb;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    return n;
}

typedef struct CurlBatch CurlBatch;

typedef struct CurlJob {
    CURL *easy;
    struct curl_slist *headers;
    MemBuf mem;
    int32_t status;
    char content_type[256];
    char final_url[4096];
    char req_url[4096];
    char accept[256];
    char user_agent[256];
    char extra_headers[4096];
    char proxy[512];
    char cert[512];
    char client_cert[512];
    int32_t insecure;
    int64_t connect_timeout_ms;
    int64_t total_timeout_ms;
    int redirect_count;

    /* Sync mode (batch == NULL) */
    pthread_mutex_t mu;
    pthread_cond_t cond;
    int done;

    /* Async batch mode (batch != NULL) or fire-and-forget preconnect (detached == 1) */
    CurlBatch *batch;
    uint64_t tag;
    int detached;

    struct CurlJob *next;
} CurlJob;

struct CurlBatch {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    CurlJob *done_head;
    CurlJob *done_tail;
    int closed;
};

static void copy_str_safe(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0 || dst == src) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static int setup_easy_for_job(
    CurlJob *job,
    const char *url,
    const char *accept,
    const char *user_agent,
    const char *extra_headers,
    const char *proxy,
    const char *cert,
    const char *client_cert,
    int32_t insecure,
    int64_t connect_timeout_ms,
    int64_t total_timeout_ms,
    uint64_t max_bytes
);

static pthread_once_t g_reactor_once = PTHREAD_ONCE_INIT;
static CURLM *g_multi = NULL;
static pthread_mutex_t g_q_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_q_cond = PTHREAD_COND_INITIALIZER;
static CurlJob *g_pending_head = NULL;
static CurlJob *g_pending_tail = NULL;
static int g_reactor_ok = 0;

static void finish_job(CurlJob *j, int32_t status) {
    if (j->detached) {
        free(j->mem.data);
        free(j);
        return;
    }
    j->status = status;
    if (j->batch) {
        CurlBatch *b = j->batch;
        j->next = NULL;
        pthread_mutex_lock(&b->mu);
        if (b->done_tail) {
            b->done_tail->next = j;
            b->done_tail = j;
        } else {
            b->done_head = b->done_tail = j;
        }
        pthread_cond_signal(&b->cond);
        pthread_mutex_unlock(&b->mu);
    } else {
        pthread_mutex_lock(&j->mu);
        j->done = 1;
        pthread_cond_signal(&j->cond);
        pthread_mutex_unlock(&j->mu);
    }
}

static int ascii_ieq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

static int ascii_istarts(const char *s, const char *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix) {
        unsigned char ca = (unsigned char)*s++;
        unsigned char cb = (unsigned char)*prefix++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return 0;
    }
    return 1;
}

/* Parse scheme/host/port from an absolute URL. Returns 0 on success. */
static int url_origin(const char *url, char *scheme, size_t scheme_cap,
                      char *host, size_t host_cap, int *port) {
    if (!url || !scheme || !host || !port) return -1;
    scheme[0] = '\0';
    host[0] = '\0';
    *port = 0;
    const char *p = strstr(url, "://");
    if (!p) return -1;
    size_t slen = (size_t)(p - url);
    if (slen == 0 || slen + 1 > scheme_cap) return -1;
    memcpy(scheme, url, slen);
    scheme[slen] = '\0';
    p += 3;
    const char *auth_end = p;
    while (*auth_end && *auth_end != '/' && *auth_end != '?' && *auth_end != '#') auth_end++;
    const char *at = NULL;
    for (const char *q = p; q < auth_end; q++) {
        if (*q == '@') at = q;
    }
    const char *host_start = at ? at + 1 : p;
    if (host_start >= auth_end) return -1;
    if (*host_start == '[') {
        const char *rb = host_start + 1;
        while (rb < auth_end && *rb != ']') rb++;
        size_t hlen = (size_t)(rb - host_start + (rb < auth_end ? 1 : 0));
        if (hlen + 1 > host_cap) hlen = host_cap - 1;
        memcpy(host, host_start, hlen);
        host[hlen] = '\0';
        if (rb < auth_end && rb + 1 < auth_end && rb[1] == ':') {
            *port = atoi(rb + 2);
        }
    } else {
        const char *colon = NULL;
        for (const char *q = host_start; q < auth_end; q++) {
            if (*q == ':') colon = q;
        }
        const char *hend = colon ? colon : auth_end;
        size_t hlen = (size_t)(hend - host_start);
        if (hlen + 1 > host_cap) hlen = host_cap - 1;
        memcpy(host, host_start, hlen);
        host[hlen] = '\0';
        if (colon && colon + 1 < auth_end) {
            *port = atoi(colon + 1);
        }
    }
    for (char *h = host; *h; h++) {
        if (*h >= 'A' && *h <= 'Z') *h = (char)(*h + 32);
    }
    for (char *s = scheme; *s; s++) {
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);
    }
    if (*port == 0) {
        if (strcmp(scheme, "http") == 0) *port = 80;
        else if (strcmp(scheme, "https") == 0) *port = 443;
    }
    return host[0] ? 0 : -1;
}

static int should_strip_auth_redirect(const char *old_url, const char *new_url) {
    char oscheme[16], nscheme[16], ohost[256], nhost[256];
    int oport = 0, nport = 0;
    if (url_origin(old_url, oscheme, sizeof(oscheme), ohost, sizeof(ohost), &oport) != 0) return 1;
    if (url_origin(new_url, nscheme, sizeof(nscheme), nhost, sizeof(nhost), &nport) != 0) return 1;
    if (!ascii_ieq(ohost, nhost)) return 1;
    if (strcmp(oscheme, "http") == 0 && strcmp(nscheme, "https") == 0 && oport == 80 && nport == 443) {
        return 0;
    }
    if (strcmp(oscheme, nscheme) != 0) return 1;
    if (oport != nport) return 1;
    return 0;
}

static void strip_authorization_headers(char *headers, size_t cap) {
    if (!headers || cap == 0 || !headers[0]) return;
    char out[4096];
    size_t o = 0;
    const char *p = headers;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        int drop = (l >= 14 && ascii_istarts(p, "authorization:"));
        if (!drop && l > 0) {
            if (o > 0 && o + 1 < sizeof(out)) out[o++] = '\n';
            if (o + l >= sizeof(out)) l = sizeof(out) - 1 - o;
            memcpy(out + o, p, l);
            o += l;
        }
        if (!nl) break;
        p = nl + 1;
    }
    out[o] = '\0';
    snprintf(headers, cap, "%s", out);
}

static int is_redirect_status(long code) {
    return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
}

static void reset_job_body(CurlJob *j) {
    free(j->mem.data);
    j->mem.data = NULL;
    j->mem.len = 0;
    j->mem.cap = 0;
    j->mem.overflow = 0;
    j->content_type[0] = '\0';
}

static void *reactor_thread_main(void *arg) {
    (void)arg;
    size_t active = 0;

    for (;;) {
        pthread_mutex_lock(&g_q_mu);
        CurlJob *batch = g_pending_head;
        g_pending_head = g_pending_tail = NULL;
        pthread_mutex_unlock(&g_q_mu);

        while (batch) {
            CurlJob *j = batch;
            batch = j->next;
            j->next = NULL;
            if (j->easy) {
                CURLMcode mc = p_curl_multi_add_handle(g_multi, j->easy);
                if (mc == CURLM_OK) {
                    active++;
                } else {
                    p_curl_easy_cleanup(j->easy);
                    j->easy = NULL;
                    if (j->headers) {
                        p_curl_slist_free_all(j->headers);
                        j->headers = NULL;
                    }
                    finish_job(j, -1002);
                }
            } else {
                finish_job(j, -1002);
            }
        }

        if (active == 0) {
            pthread_mutex_lock(&g_q_mu);
            while (!g_pending_head) {
                pthread_cond_wait(&g_q_cond, &g_q_mu);
            }
            pthread_mutex_unlock(&g_q_mu);
            continue;
        }

        int still_running = 0;
        p_curl_multi_perform(g_multi, &still_running);

        int msgs_left = 0;
        CURLMsg *msg;
        while ((msg = p_curl_multi_info_read(g_multi, &msgs_left))) {
            if (msg->msg == CURLMSG_DONE) {
                CURL *e = msg->easy_handle;
                CurlJob *j = NULL;
                p_curl_easy_getinfo(e, CURLINFO_PRIVATE, &j);
                CURLcode rc = msg->data.result;
                int32_t final_status = -1;

                if (j) {
                    if (rc == CURLE_OK) {
                        long code = 0;
                        char *ct = NULL;
                        char *eff = NULL;
                        char *redir = NULL;
                        p_curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &code);
                        p_curl_easy_getinfo(e, CURLINFO_CONTENT_TYPE, &ct);
                        p_curl_easy_getinfo(e, CURLINFO_EFFECTIVE_URL, &eff);
                        p_curl_easy_getinfo(e, CURLINFO_REDIRECT_URL, &redir);
                        if (is_redirect_status(code) && redir && redir[0] && j->redirect_count < 10) {
                            char next_url[4096];
                            snprintf(next_url, sizeof(next_url), "%s", redir);
                            int strip = should_strip_auth_redirect(j->req_url, next_url);
                            p_curl_multi_remove_handle(g_multi, e);
                            if (j->headers) {
                                p_curl_slist_free_all(j->headers);
                                j->headers = NULL;
                            }
                            p_curl_easy_cleanup(e);
                            j->easy = NULL;
                            reset_job_body(j);
                            if (strip) {
                                strip_authorization_headers(j->extra_headers, sizeof(j->extra_headers));
                            }
                            j->redirect_count += 1;
                            if (setup_easy_for_job(
                                    j, next_url, j->accept, j->user_agent, j->extra_headers,
                                    j->proxy, j->cert, j->client_cert, j->insecure,
                                    j->connect_timeout_ms, j->total_timeout_ms, j->mem.max_bytes) == 0) {
                                CURLMcode mc2 = p_curl_multi_add_handle(g_multi, j->easy);
                                if (mc2 == CURLM_OK) {
                                    continue;
                                }
                            }
                            if (j->easy) {
                                p_curl_easy_cleanup(j->easy);
                                j->easy = NULL;
                            }
                            finish_job(j, -1002);
                            if (active > 0) active--;
                            continue;
                        }
                        final_status = (int32_t)code;
                        if (ct) snprintf(j->content_type, sizeof(j->content_type), "%s", ct);
                        if (eff) snprintf(j->final_url, sizeof(j->final_url), "%s", eff);
                    } else if (j->mem.overflow) {
                        final_status = -1003;
                    } else if (rc == CURLE_OPERATION_TIMEDOUT) {
                        curl_off_t conn_us = 0;
                        curl_off_t appconn_us = 0;
                        p_curl_easy_getinfo(e, CURLINFO_CONNECT_TIME_T, &conn_us);
                        p_curl_easy_getinfo(e, CURLINFO_APPCONNECT_TIME_T, &appconn_us);
                        if (conn_us == 0 || appconn_us == 0) {
                            final_status = -1001;
                        } else {
                            final_status = -(int32_t)rc;
                        }
                    } else {
                        final_status = -(int32_t)rc;
                    }
                }

                p_curl_multi_remove_handle(g_multi, e);
                p_curl_easy_cleanup(e);
                if (active > 0) active--;

                if (j) {
                    j->easy = NULL;
                    if (j->headers) {
                        p_curl_slist_free_all(j->headers);
                        j->headers = NULL;
                    }
                    finish_job(j, final_status);
                }
            }
        }

        if (active > 0) {
            int has_pending = 0;
            pthread_mutex_lock(&g_q_mu);
            has_pending = (g_pending_head != NULL);
            pthread_mutex_unlock(&g_q_mu);
            if (!has_pending) {
                p_curl_multi_poll(g_multi, NULL, 0, 100, NULL);
            }
        }
    }
    return NULL;
}

static void init_reactor(void) {
    if (load_libcurl_symbols() != 0) return;
    if (p_curl_global_init(CURL_GLOBAL_DEFAULT) != 0) return;
    g_multi = p_curl_multi_init();
    if (!g_multi) return;

    p_curl_multi_setopt(g_multi, CURLMOPT_PIPELINING, CURLPIPE_MULTIPLEX);
    p_curl_multi_setopt(g_multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, 48L);
    p_curl_multi_setopt(g_multi, CURLMOPT_MAX_HOST_CONNECTIONS, 6L);
    p_curl_multi_setopt(g_multi, CURLMOPT_MAXCONNECTS, 24L);

    pthread_t tid;
    if (pthread_create(&tid, NULL, reactor_thread_main, NULL) == 0) {
        pthread_detach(tid);
        g_reactor_ok = 1;
    }
}

static int setup_easy_for_job(
    CurlJob *job,
    const char *url,
    const char *accept,
    const char *user_agent,
    const char *extra_headers,
    const char *proxy,
    const char *cert,
    const char *client_cert,
    int32_t insecure,
    int64_t connect_timeout_ms,
    int64_t total_timeout_ms,
    uint64_t max_bytes
) {
    CURL *easy = p_curl_easy_init();
    if (!easy) return -1;

    job->easy = easy;
    job->mem.max_bytes = max_bytes;
    copy_str_safe(job->final_url, sizeof(job->final_url), url);
    copy_str_safe(job->req_url, sizeof(job->req_url), url);
    copy_str_safe(job->accept, sizeof(job->accept), accept);
    copy_str_safe(job->user_agent, sizeof(job->user_agent), user_agent);
    copy_str_safe(job->extra_headers, sizeof(job->extra_headers), extra_headers);
    copy_str_safe(job->proxy, sizeof(job->proxy), proxy);
    copy_str_safe(job->cert, sizeof(job->cert), cert);
    copy_str_safe(job->client_cert, sizeof(job->client_cert), client_cert);
    job->insecure = insecure;
    job->connect_timeout_ms = connect_timeout_ms;
    job->total_timeout_ms = total_timeout_ms;

    p_curl_easy_setopt(easy, CURLOPT_URL, url);
    /* Follow redirects in the reactor so Authorization can be stripped on
     * cross-host / cross-port / https→http hops. Custom headers are otherwise
     * replayed by libcurl even when the host changes. */
    p_curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);
    p_curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 10L);
    p_curl_easy_setopt(easy, CURLOPT_UNRESTRICTED_AUTH, 0L);
    p_curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    p_curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2_0);
    // Multiplex small API/metadata requests onto 1 warm HTTP/2 connection (PIPEWAIT=1),
    // while allowing up to 6 parallel HTTP/2 connections for bulk wheel downloads
    // to avoid single-TCP-flow Wi-Fi head-of-line blocking.
    int is_bulk = (!accept || accept[0] == '\0' || strcmp(accept, "*/*") == 0);
    p_curl_easy_setopt(easy, CURLOPT_PIPEWAIT, is_bulk ? 0L : 1L);
    p_curl_easy_setopt(easy, CURLOPT_HAPPY_EYEBALLS_TIMEOUT_MS, 100L);
    p_curl_easy_setopt(easy, CURLOPT_TCP_KEEPALIVE, 1L);
    p_curl_easy_setopt(easy, CURLOPT_TCP_NODELAY, 1L);
    p_curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    p_curl_easy_setopt(easy, CURLOPT_BUFFERSIZE, 131072L);
    p_curl_easy_setopt(easy, CURLOPT_PRIVATE, (void *)job);
    p_curl_easy_setopt(easy, CURLOPT_WRITEDATA, (void *)&job->mem);
    p_curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, mem_write_cb);

    if (user_agent && user_agent[0]) {
        p_curl_easy_setopt(easy, CURLOPT_USERAGENT, user_agent);
    }
    if (connect_timeout_ms > 0) {
        p_curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long)connect_timeout_ms);
    }
    /* Use idle low-speed timeout so large wheels on slow links finish while dead links fail fast. */
    if (total_timeout_ms > 0) {
        long idle_secs = (long)((total_timeout_ms + 999) / 1000);
        if (idle_secs < 1L) idle_secs = 1L;
        p_curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
        p_curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, idle_secs);
    }
    if (proxy && proxy[0]) {
        p_curl_easy_setopt(easy, CURLOPT_PROXY, proxy);
    }
    if (cert && cert[0]) {
        p_curl_easy_setopt(easy, CURLOPT_CAINFO, cert);
    }
    if (client_cert && client_cert[0]) {
        p_curl_easy_setopt(easy, CURLOPT_SSLCERT, client_cert);
    }
    if (insecure) {
        p_curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 0L);
        p_curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    struct curl_slist *hdrs = NULL;
    if (accept && accept[0]) {
        size_t alen = strlen(accept);
        char *h = (char *)malloc(alen + 10);
        if (h) {
            memcpy(h, "Accept: ", 8);
            memcpy(h + 8, accept, alen + 1);
            hdrs = p_curl_slist_append(hdrs, h);
            free(h);
        }
    }
    if (extra_headers && extra_headers[0]) {
        const char *p = extra_headers;
        while (*p) {
            const char *nl = strchr(p, '\n');
            size_t l = nl ? (size_t)(nl - p) : strlen(p);
            if (l > 0) {
                char *h = (char *)malloc(l + 1);
                if (h) {
                    memcpy(h, p, l);
                    h[l] = '\0';
                    hdrs = p_curl_slist_append(hdrs, h);
                    free(h);
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
    }
    if (hdrs) {
        p_curl_easy_setopt(easy, CURLOPT_HTTPHEADER, hdrs);
        job->headers = hdrs;
    }
    return 0;
}

static void enqueue_job(CurlJob *job) {
    pthread_mutex_lock(&g_q_mu);
    if (g_pending_tail) {
        g_pending_tail->next = job;
        g_pending_tail = job;
    } else {
        g_pending_head = g_pending_tail = job;
    }
    pthread_cond_signal(&g_q_cond);
    pthread_mutex_unlock(&g_q_mu);
    p_curl_multi_wakeup(g_multi);
}

static void copy_job_result(
    CurlJob *job,
    const char *fallback_url,
    uint8_t *ct_buf,
    size_t ct_cap,
    uint8_t *url_buf,
    size_t url_cap,
    uint64_t *out_info,
    size_t out_info_len
) {
    if (job->status >= 100) {
        size_t ct_len = strlen(job->content_type);
        if (ct_buf && ct_cap > 0) {
            if (ct_len > ct_cap) ct_len = ct_cap;
            if (ct_len > 0) memcpy(ct_buf, job->content_type, ct_len);
        } else {
            ct_len = 0;
        }

        const char *fu = job->final_url[0] ? job->final_url : (fallback_url ? fallback_url : "");
        size_t fu_len = strlen(fu);
        if (url_buf && url_cap > 0) {
            if (fu_len > url_cap) fu_len = url_cap;
            if (fu_len > 0) memcpy(url_buf, fu, fu_len);
        } else {
            fu_len = 0;
        }

        if (out_info && out_info_len >= 4) {
            out_info[0] = (uint64_t)(uintptr_t)job->mem.data;
            out_info[1] = (uint64_t)job->mem.len;
            out_info[2] = (uint64_t)ct_len;
            out_info[3] = (uint64_t)fu_len;
        } else {
            free(job->mem.data);
        }
    } else {
        free(job->mem.data);
        if (out_info && out_info_len >= 4) {
            out_info[0] = 0;
            out_info[1] = 0;
            out_info[2] = 0;
            out_info[3] = 0;
        }
    }
    if (out_info && out_info_len >= 5) {
        out_info[4] = job->tag;
    }
}

int32_t bpip_curl_get_mem(
    const char *url,
    const char *accept,
    const char *user_agent,
    const char *extra_headers,
    const char *proxy,
    const char *cert,
    const char *client_cert,
    int32_t insecure,
    int64_t connect_timeout_ms,
    int64_t total_timeout_ms,
    uint64_t max_bytes,
    uint8_t *ct_buf,
    size_t ct_cap,
    uint8_t *url_buf,
    size_t url_cap,
    uint64_t *out_info,
    size_t out_info_len
) {
    if (out_info && out_info_len >= 4) {
        out_info[0] = 0;
        out_info[1] = 0;
        out_info[2] = 0;
        out_info[3] = 0;
    }

    pthread_once(&g_reactor_once, init_reactor);
    if (!g_reactor_ok || !g_multi) return -1002;

    CurlJob job;
    memset(&job, 0, sizeof(job));
    pthread_mutex_init(&job.mu, NULL);
    pthread_cond_init(&job.cond, NULL);

    if (setup_easy_for_job(
            &job, url, accept, user_agent, extra_headers, proxy, cert, client_cert,
            insecure, connect_timeout_ms, total_timeout_ms, max_bytes) != 0) {
        pthread_cond_destroy(&job.cond);
        pthread_mutex_destroy(&job.mu);
        return -1002;
    }

    enqueue_job(&job);

    pthread_mutex_lock(&job.mu);
    while (!job.done) {
        pthread_cond_wait(&job.cond, &job.mu);
    }
    pthread_mutex_unlock(&job.mu);

    pthread_cond_destroy(&job.cond);
    pthread_mutex_destroy(&job.mu);

    copy_job_result(&job, url, ct_buf, ct_cap, url_buf, url_cap, out_info, out_info_len);
    return job.status;
}

uint64_t bpip_curl_batch_new(void) {
    pthread_once(&g_reactor_once, init_reactor);
    if (!g_reactor_ok || !g_multi) return 0;
    CurlBatch *b = (CurlBatch *)calloc(1, sizeof(CurlBatch));
    if (!b) return 0;
    pthread_mutex_init(&b->mu, NULL);
    pthread_cond_init(&b->cond, NULL);
    return (uint64_t)(uintptr_t)b;
}

int32_t bpip_curl_batch_submit(
    uint64_t batch_h,
    uint64_t tag,
    const char *url,
    const char *accept,
    const char *user_agent,
    const char *extra_headers,
    const char *proxy,
    const char *cert,
    const char *client_cert,
    int32_t insecure,
    int64_t connect_timeout_ms,
    int64_t total_timeout_ms,
    uint64_t max_bytes
) {
    if (batch_h == 0) return -1002;
    CurlBatch *b = (CurlBatch *)(uintptr_t)batch_h;
    CurlJob *job = (CurlJob *)calloc(1, sizeof(CurlJob));
    if (!job) return -1002;
    job->batch = b;
    job->tag = tag;

    if (setup_easy_for_job(
            job, url, accept, user_agent, extra_headers, proxy, cert, client_cert,
            insecure, connect_timeout_ms, total_timeout_ms, max_bytes) != 0) {
        free(job);
        return -1002;
    }
    enqueue_job(job);
    return 0;
}

int32_t bpip_curl_batch_next(
    uint64_t batch_h,
    uint8_t *ct_buf,
    size_t ct_cap,
    uint8_t *url_buf,
    size_t url_cap,
    uint64_t *out_info,
    size_t out_info_len
) {
    if (batch_h == 0) return 0;
    CurlBatch *b = (CurlBatch *)(uintptr_t)batch_h;

    pthread_mutex_lock(&b->mu);
    while (!b->done_head && !b->closed) {
        pthread_cond_wait(&b->cond, &b->mu);
    }
    CurlJob *job = b->done_head;
    if (job) {
        b->done_head = job->next;
        if (!b->done_head) b->done_tail = NULL;
    }
    pthread_mutex_unlock(&b->mu);

    if (!job) return 0;

    int32_t st = job->status;
    copy_job_result(job, "", ct_buf, ct_cap, url_buf, url_cap, out_info, out_info_len);
    free(job);
    return st;
}

int32_t bpip_curl_batch_close(uint64_t batch_h) {
    if (batch_h == 0) return 0;
    CurlBatch *b = (CurlBatch *)(uintptr_t)batch_h;
    pthread_mutex_lock(&b->mu);
    b->closed = 1;
    pthread_cond_broadcast(&b->cond);
    pthread_mutex_unlock(&b->mu);
    return 0;
}

int32_t bpip_curl_batch_free(uint64_t batch_h) {
    if (batch_h == 0) return 0;
    CurlBatch *b = (CurlBatch *)(uintptr_t)batch_h;
    CurlJob *j = b->done_head;
    while (j) {
        CurlJob *nx = j->next;
        free(j->mem.data);
        free(j);
        j = nx;
    }
    pthread_cond_destroy(&b->cond);
    pthread_mutex_destroy(&b->mu);
    free(b);
    return 0;
}

int32_t bpip_curl_preconnect(
    const char *url,
    const char *user_agent,
    const char *proxy,
    const char *cert,
    const char *client_cert,
    int32_t insecure
) {
    pthread_once(&g_reactor_once, init_reactor);
    if (!g_reactor_ok || !g_multi || !url || !url[0]) return -1;

    CurlJob *job = (CurlJob *)calloc(1, sizeof(CurlJob));
    if (!job) return -1;
    job->detached = 1;

    if (setup_easy_for_job(
            job, url, "*/*", user_agent, "", proxy, cert, client_cert,
            insecure, 2000, 5000, 1024) != 0) {
        free(job);
        return -1;
    }
    p_curl_easy_setopt(job->easy, CURLOPT_NOBODY, 1L);
    enqueue_job(job);
    return 0;
}

int32_t bpip_curl_copy_chunk(uint64_t handle, uint64_t offset, uint8_t *dst, size_t dst_len) {
    if (handle == 0 || !dst || dst_len == 0) return 0;
    uint8_t *src = (uint8_t *)(uintptr_t)handle;
    memcpy(dst, src + offset, dst_len);
    return 0;
}

int32_t bpip_curl_free_buf(uint64_t handle) {
    if (handle == 0) return 0;
    free((void *)(uintptr_t)handle);
    return 0;
}
