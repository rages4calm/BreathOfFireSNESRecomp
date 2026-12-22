/* WebSocket client with permessage-deflate: see bof_ws.h.
 *
 * Handshake (RFC 6455 section 4): a random 16-byte key, "Sec-WebSocket-Extensions: permessage-deflate;
 * client_max_window_bits" when compression is wanted, and a check of the 101 answer: Upgrade, Connection, the
 * Sec-WebSocket-Accept hash, and that every extension the server names is the one offered, with parameters
 * RFC 7692 section 7 allows. A server that answers without the extension gets an uncompressed connection.
 *
 * Frames: the client masks every frame with a fresh random key; the server's frames must be unmasked. A message
 * may come in fragments (continuation frames, with control frames between them); pings are answered with the
 * same payload; the server's close is echoed and ends the connection. RSV1 marks a compressed message (first
 * frame only); RSV2/RSV3 and unknown opcodes are protocol errors.
 *
 * Compression (RFC 7692 section 7.2): raw deflate, each message flushed with Z_SYNC_FLUSH and its trailing
 * 00 00 FF FF removed; on receipt the four bytes are put back before inflating. The window the client may use is
 * what the server answers in client_max_window_bits (Archipelago's server says 11); zlib cannot write an 8-bit raw
 * window, so at 8 the client sends its messages uncompressed (RSV1 clear), which the extension allows. With
 * *_no_context_takeover the matching stream is reset after each message. */
#include "bof_ws.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <zlib.h>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <mbedtls/sha1.h>
#include <sys/select.h>
#endif

enum {
    kMaxMessage = 128 << 20,     /* the largest message accepted, compressed or not (a big DataPackage is a few MB) */
    kHandshakeMs = 10000,
    kSendMs = 10000,
    kMaxHeader = 16384,
};

static char s_test_ca[512];

void bof_ws_test_ca_file(const char *path) { snprintf(s_test_ca, sizeof s_test_ca, "%s", path ? path : ""); }

struct BofWs {
    CURL *curl;
    curl_socket_t sock;
    int deflate, srv_no_ctx, cli_no_ctx, cli_bits, srv_bits;
    int inf_ok, def_ok;
    z_stream inf, def;
    unsigned char *in; size_t in_off, in_n, in_cap;      /* received bytes not yet parsed: in[in_off .. in_n) */
    unsigned char *msg; size_t msg_n, msg_cap;           /* the message being reassembled */
    int in_msg, msg_op, msg_compressed;
    unsigned char *out; size_t out_cap;                  /* inflated message / deflated or framed outgoing */
    unsigned char *frame; size_t frame_cap;
    int close_sent, close_recv, failed;
    char ext[256], err[256];
};

/* ---------------------------------------------------------------- small helpers */

static int fail(BofWs *ws, const char *fmt, const char *arg)
{
    if (!ws->failed) snprintf(ws->err, sizeof ws->err, fmt, arg ? arg : "");
    ws->failed = 1;
    return 0;
}

static int grow(unsigned char **p, size_t *cap, size_t need)
{
    if (need <= *cap) return 1;
    size_t c = *cap ? *cap : 4096;
    while (c < need) c *= 2;
    unsigned char *q = (unsigned char *)realloc(*p, c);
    if (!q) return 0;
    *p = q; *cap = c;
    return 1;
}

static uint64_t now_ms(void) { return GetTickCount64(); }

static int random_bytes(unsigned char *out, size_t n)
{
#ifdef _WIN32
    return BCryptGenRandom(NULL, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    const int ok = f && fread(out, 1, n, f) == n;
    if (f) fclose(f);
    return ok;
#endif
}

static void base64(const unsigned char *in, size_t n, char *out)
{
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = k[v >> 18 & 63];
        out[o++] = k[v >> 12 & 63];
        out[o++] = i + 1 < n ? k[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? k[v & 63] : '=';
    }
    out[o] = 0;
}

static int sha1(const void *data, size_t n, unsigned char out[20])
{
#ifndef _WIN32
    return mbedtls_sha1((const unsigned char *)data, n, out) == 0;
#else
    BCRYPT_ALG_HANDLE alg = NULL;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, NULL, 0) != 0) return 0;
    BCRYPT_HASH_HANDLE h = NULL;
    int ok = BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) == 0;
    ok = ok && BCryptHashData(h, (PUCHAR)data, (ULONG)n, 0) == 0;
    ok = ok && BCryptFinishHash(h, out, 20, 0) == 0;
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
#endif
}

static int wait_socket(BofWs *ws, int for_write, int ms)
{
    if (ws->sock == CURL_SOCKET_BAD) { Sleep((DWORD)ms); return 1; }
    fd_set set;
    FD_ZERO(&set);
    FD_SET(ws->sock, &set);
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    return select((int)ws->sock + 1, for_write ? NULL : &set, for_write ? &set : NULL, NULL, &tv) >= 0;
}

static int send_all(BofWs *ws, const unsigned char *p, size_t n)
{
    const uint64_t end = now_ms() + kSendMs;
    size_t off = 0;
    while (off < n) {
        size_t sent = 0;
        const CURLcode r = curl_easy_send(ws->curl, p + off, n - off, &sent);
        off += sent;
        if (r == CURLE_AGAIN) {
            if (now_ms() > end) return fail(ws, "send timed out%s", NULL);
            wait_socket(ws, 1, 50);
            continue;
        }
        if (r != CURLE_OK) return fail(ws, "send failed: %s", curl_easy_strerror(r));
    }
    return 1;
}

/* Reads what the connection has into ws->in. 1 = got bytes, 0 = nothing now (CURLE_AGAIN), -1 = closed/failed. */
static int recv_some(BofWs *ws)
{
    if (ws->in_off && ws->in_off == ws->in_n) ws->in_off = ws->in_n = 0;
    if (ws->in_off > (1u << 20)) {   /* compact once the parsed prefix is large */
        memmove(ws->in, ws->in + ws->in_off, ws->in_n - ws->in_off);
        ws->in_n -= ws->in_off; ws->in_off = 0;
    }
    if (!grow(&ws->in, &ws->in_cap, ws->in_n + 65536)) return fail(ws, "out of memory%s", NULL), -1;
    size_t got = 0;
    const CURLcode r = curl_easy_recv(ws->curl, ws->in + ws->in_n, 65536, &got);
    if (r == CURLE_AGAIN) return 0;
    if (r != CURLE_OK) return fail(ws, "connection lost: %s", curl_easy_strerror(r)), -1;
    if (got == 0) return fail(ws, "the server dropped the connection%s", NULL), -1;
    ws->in_n += got;
    return 1;
}

/* ---------------------------------------------------------------- frames out */

static int send_frame(BofWs *ws, int op, const unsigned char *payload, size_t n, int rsv1)
{
    if (ws->failed || ws->close_sent) return 0;
    if (!grow(&ws->frame, &ws->frame_cap, n + 14)) return fail(ws, "out of memory%s", NULL);
    unsigned char *f = ws->frame;
    size_t h = 0;
    f[h++] = (unsigned char)(0x80 | (rsv1 ? 0x40 : 0) | op);
    if (n < 126) f[h++] = (unsigned char)(0x80 | n);
    else if (n < 65536) { f[h++] = 0x80 | 126; f[h++] = (unsigned char)(n >> 8); f[h++] = (unsigned char)n; }
    else { f[h++] = 0x80 | 127; for (int i = 7; i >= 0; i--) f[h++] = (unsigned char)((uint64_t)n >> (8 * i)); }
    unsigned char *mask = f + h;
    if (!random_bytes(mask, 4)) return fail(ws, "no random bytes for the frame mask%s", NULL);
    h += 4;
    for (size_t i = 0; i < n; i++) f[h + i] = payload[i] ^ mask[i & 3];
    if (op == 8) ws->close_sent = 1;
    return send_all(ws, f, h + n);
}

static int send_close(BofWs *ws, int code)
{
    const unsigned char p[2] = { (unsigned char)(code >> 8), (unsigned char)code };
    return send_frame(ws, 8, p, 2, 0);
}

int bof_ws_send_text(BofWs *ws, const char *text, size_t n)
{
    if (!ws || ws->failed || ws->close_sent) return 0;
    if (!ws->def_ok) return send_frame(ws, 1, (const unsigned char *)text, n, 0);
    z_stream *z = &ws->def;
    z->next_in = (Bytef *)text;
    z->avail_in = (uInt)n;
    size_t out_n = 0;
    for (;;) {
        if (!grow(&ws->out, &ws->out_cap, out_n + n / 2 + 1024)) return fail(ws, "out of memory%s", NULL);
        z->next_out = ws->out + out_n;
        z->avail_out = (uInt)(ws->out_cap - out_n);
        const int r = deflate(z, Z_SYNC_FLUSH);
        out_n = ws->out_cap - z->avail_out;
        if (r != Z_OK && r != Z_BUF_ERROR) return fail(ws, "deflate failed%s", NULL);
        if (z->avail_in == 0 && z->avail_out != 0) break;   /* all input taken and the flush is complete */
    }
    if (out_n < 4 || memcmp(ws->out + out_n - 4, "\x00\x00\xff\xff", 4)) return fail(ws, "deflate flush has no tail%s", NULL);
    out_n -= 4;
    if (ws->cli_no_ctx) deflateReset(z);
    return send_frame(ws, 1, ws->out, out_n, 1);
}

/* ---------------------------------------------------------------- frames in */

static int deliver(BofWs *ws, BofWsMessageFn fn, void *ud)
{
    const int binary = ws->msg_op == 2;
    ws->in_msg = 0;
    if (!ws->msg_compressed) return fn ? fn(ud, (const char *)ws->msg, ws->msg_n, binary) : 1;
    if (!grow(&ws->msg, &ws->msg_cap, ws->msg_n + 4)) return fail(ws, "out of memory%s", NULL);
    memcpy(ws->msg + ws->msg_n, "\x00\x00\xff\xff", 4);
    z_stream *z = &ws->inf;
    z->next_in = ws->msg;
    z->avail_in = (uInt)(ws->msg_n + 4);
    size_t out_n = 0;
    for (;;) {
        if (!grow(&ws->out, &ws->out_cap, out_n + 65536)) return fail(ws, "out of memory%s", NULL);
        z->next_out = ws->out + out_n;
        z->avail_out = (uInt)(ws->out_cap - out_n);
        const int r = inflate(z, Z_SYNC_FLUSH);
        out_n = ws->out_cap - z->avail_out;
        if (out_n > kMaxMessage) { send_close(ws, 1009); return fail(ws, "a message is too large%s", NULL); }
        if (r == Z_STREAM_END) {   /* the sender ended its stream (BFINAL): the next message starts a new one */
            inflateReset(z);
            if (z->avail_in == 0) break;
            continue;
        }
        if (r != Z_OK && r != Z_BUF_ERROR) { send_close(ws, 1007); return fail(ws, "bad compressed data: %s", z->msg); }
        if (z->avail_in == 0 && z->avail_out != 0) break;
        if (r == Z_BUF_ERROR && z->avail_out != 0) { send_close(ws, 1007); return fail(ws, "truncated compressed data%s", NULL); }
    }
    if (ws->srv_no_ctx) inflateReset(z);
    return fn ? fn(ud, (const char *)ws->out, out_n, binary) : 1;
}

/* Parses one frame from ws->in. 1 = handled one, 0 = need more bytes, -1 = closed or failed. */
static int parse_frame(BofWs *ws, BofWsMessageFn fn, void *ud)
{
    const unsigned char *p = ws->in + ws->in_off;
    const size_t avail = ws->in_n - ws->in_off;
    if (avail < 2) return 0;
    const int fin = p[0] & 0x80, rsv1 = p[0] & 0x40, rsv23 = p[0] & 0x30, op = p[0] & 0x0F;
    const int masked = p[1] & 0x80;
    size_t h = 2;
    uint64_t len = p[1] & 0x7F;
    if (len == 126) { if (avail < 4) return 0; len = (uint64_t)p[2] << 8 | p[3]; h = 4; }
    else if (len == 127) {
        if (avail < 10) return 0;
        len = 0;
        for (int i = 0; i < 8; i++) len = len << 8 | p[2 + i];
        h = 10;
    }
    if (masked) { send_close(ws, 1002); return fail(ws, "the server masked a frame%s", NULL), -1; }
    if (rsv23) { send_close(ws, 1002); return fail(ws, "a frame has RSV2/RSV3 set%s", NULL), -1; }
    if (len > kMaxMessage) { send_close(ws, 1009); return fail(ws, "a frame is too large%s", NULL), -1; }
    if (avail < h + len) return 0;
    const unsigned char *pay = p + h;
    const size_t n = (size_t)len;

    if (op & 8) {   /* control frame */
        if (!fin || n > 125 || rsv1 || (op != 8 && op != 9 && op != 10)) {
            send_close(ws, 1002);
            return fail(ws, "a bad control frame%s", NULL), -1;
        }
        ws->in_off += h + n;
        if (op == 9) { if (!ws->close_sent && !send_frame(ws, 10, pay, n, 0)) return -1; return 1; }
        if (op == 10) return 1;
        /* close: echo the code (RFC 6455 5.5.1) and stop */
        int code = n >= 2 ? (pay[0] << 8 | pay[1]) : 1005;
        if (!ws->close_sent) { if (n >= 2) send_close(ws, code); else send_frame(ws, 8, NULL, 0, 0); }
        ws->close_recv = 1;
        char why[160];
        snprintf(why, sizeof why, "%d%s%.*s", code, n > 2 ? " " : "", n > 2 ? (int)(n - 2) : 0, n > 2 ? (const char *)pay + 2 : "");
        snprintf(ws->err, sizeof ws->err, "the server closed the connection (%s)", why);
        ws->failed = 1;
        return -1;
    }
    if (op == 1 || op == 2) {
        if (ws->in_msg) { send_close(ws, 1002); return fail(ws, "a new message inside a fragmented one%s", NULL), -1; }
        if (rsv1 && !ws->deflate) { send_close(ws, 1002); return fail(ws, "RSV1 set without permessage-deflate%s", NULL), -1; }
        ws->in_msg = 1; ws->msg_op = op; ws->msg_compressed = rsv1 != 0; ws->msg_n = 0;
    } else if (op == 0) {
        if (!ws->in_msg) { send_close(ws, 1002); return fail(ws, "a continuation frame with no message%s", NULL), -1; }
        if (rsv1) { send_close(ws, 1002); return fail(ws, "RSV1 set on a continuation frame%s", NULL), -1; }
    } else {
        send_close(ws, 1002);
        return fail(ws, "an unknown opcode%s", NULL), -1;
    }
    if (ws->msg_n + n > kMaxMessage) { send_close(ws, 1009); return fail(ws, "a message is too large%s", NULL), -1; }
    if (!grow(&ws->msg, &ws->msg_cap, ws->msg_n + n + 4)) return fail(ws, "out of memory%s", NULL), -1;
    memcpy(ws->msg + ws->msg_n, pay, n);
    ws->msg_n += n;
    ws->in_off += h + n;
    if (fin && !deliver(ws, fn, ud)) return -1;
    return 1;
}

int bof_ws_poll(BofWs *ws, BofWsMessageFn fn, void *ud)
{
    if (!ws || ws->failed) return 0;
    for (;;) {
        int r;
        while ((r = parse_frame(ws, fn, ud)) > 0) {}
        if (r < 0) return 0;
        r = recv_some(ws);
        if (r < 0) return 0;
        if (r == 0) return 1;
    }
}

/* ---------------------------------------------------------------- handshake */

static int ieq(const char *a, const char *b, size_t n) { return _strnicmp(a, b, n) == 0; }
static const char *skip_ws(const char *s, const char *e) { while (s < e && (*s == ' ' || *s == '\t')) s++; return s; }
static const char *trim_end(const char *s, const char *e) { while (e > s && (e[-1] == ' ' || e[-1] == '\t')) e--; return e; }

/* True when the comma-separated header value has the token (case-insensitive). */
static int has_token(const char *v, const char *tok)
{
    const size_t tn = strlen(tok);
    while (*v) {
        const char *e = strchr(v, ',');
        if (!e) e = v + strlen(v);
        const char *a = skip_ws(v, e), *b = trim_end(a, e);
        if ((size_t)(b - a) == tn && ieq(a, tok, tn)) return 1;
        v = *e ? e + 1 : e;
    }
    return 0;
}

static int parse_bits(const char *a, const char *b)
{
    if (b - a >= 2 && *a == '"' && b[-1] == '"') { a++; b--; }
    if (b - a < 1 || b - a > 2) return -1;
    int v = 0;
    for (; a < b; a++) { if (*a < '0' || *a > '9') return -1; v = v * 10 + (*a - '0'); }
    return v >= 8 && v <= 15 ? v : -1;
}

/* The server's Sec-WebSocket-Extensions answer. Only permessage-deflate, once, was offered. */
static int accept_extensions(BofWs *ws, const char *v, int offered)
{
    snprintf(ws->ext, sizeof ws->ext, "%s", v);
    const char *s = v;
    int seen = 0;
    while (*s) {
        const char *e = strchr(s, ',');
        if (!e) e = s + strlen(s);
        const char *t = skip_ws(s, e);
        if (t < e) {
            const char *semi = memchr(t, ';', (size_t)(e - t));
            const char *ne = trim_end(t, semi ? semi : e);
            if ((size_t)(ne - t) != 18 || !ieq(t, "permessage-deflate", 18) || !offered || seen)
                return fail(ws, "the server answered an extension that was not offered: %s", v);
            seen = 1;
            ws->cli_bits = 15; ws->srv_bits = 15;
            int got_snct = 0, got_cnct = 0, got_smwb = 0, got_cmwb = 0;
            for (const char *q = semi; q && q < e;) {
                const char *pa = skip_ws(q + 1, e);
                const char *pe = memchr(pa, ';', (size_t)(e - pa));
                if (!pe) pe = e;
                const char *eq = memchr(pa, '=', (size_t)(pe - pa));
                const char *ke = trim_end(pa, eq ? eq : pe);
                const char *va = eq ? skip_ws(eq + 1, pe) : NULL, *ve = eq ? trim_end(va, pe) : NULL;
                const size_t kn = (size_t)(ke - pa);
                if (kn == 26 && ieq(pa, "server_no_context_takeover", kn) && !eq && !got_snct) { ws->srv_no_ctx = 1; got_snct = 1; }
                else if (kn == 26 && ieq(pa, "client_no_context_takeover", kn) && !eq && !got_cnct) { ws->cli_no_ctx = 1; got_cnct = 1; }
                else if (kn == 22 && ieq(pa, "server_max_window_bits", kn) && eq && !got_smwb && (ws->srv_bits = parse_bits(va, ve)) > 0) got_smwb = 1;
                else if (kn == 22 && ieq(pa, "client_max_window_bits", kn) && eq && !got_cmwb && (ws->cli_bits = parse_bits(va, ve)) > 0) got_cmwb = 1;
                else return fail(ws, "bad permessage-deflate parameters: %s", v);
                q = pe < e ? pe : NULL;
            }
        }
        s = *e ? e + 1 : e;
    }
    ws->deflate = seen;
    return 1;
}

static int handshake(BofWs *ws, const char *host_header, const char *path, int offer, const char *ua)
{
    unsigned char raw[16];
    char key[32], req[1024];
    if (!random_bytes(raw, sizeof raw)) return fail(ws, "no random bytes for the key%s", NULL);
    base64(raw, sizeof raw, key);
    const int n = snprintf(req, sizeof req,
        "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n%s%s%s%s\r\n",
        path, host_header, key,
        offer ? "Sec-WebSocket-Extensions: permessage-deflate; client_max_window_bits\r\n" : "",
        ua ? "User-Agent: " : "", ua ? ua : "", ua ? "\r\n" : "");
    if (n <= 0 || (size_t)n >= sizeof req) return fail(ws, "the address is too long%s", NULL);
    if (!send_all(ws, (const unsigned char *)req, strlen(req))) return 0;

    const uint64_t end = now_ms() + kHandshakeMs;
    char *head_end = NULL;
    for (;;) {
        if (ws->in_n) {
            if (!grow(&ws->in, &ws->in_cap, ws->in_n + 1)) return fail(ws, "out of memory%s", NULL);
            ws->in[ws->in_n] = 0;
            head_end = strstr((char *)ws->in, "\r\n\r\n");
            if (head_end) break;
            if (ws->in_n > kMaxHeader) return fail(ws, "the server's answer is too long%s", NULL);
        }
        const int r = recv_some(ws);
        if (r < 0) return 0;
        if (r == 0) {
            if (now_ms() > end) return fail(ws, "no answer to the WebSocket upgrade%s", NULL);
            wait_socket(ws, 0, 50);
        }
    }
    *head_end = 0;
    ws->in_off = (size_t)(head_end + 4 - (char *)ws->in);
    char *line = (char *)ws->in;
    char *nl = strstr(line, "\r\n");
    if (nl) *nl = 0;
    if (strncmp(line, "HTTP/1.1 101", 12) != 0) return fail(ws, "the server refused the WebSocket upgrade: %s", line);

    char accept[64] = "", upgrade[64] = "", connection[128] = "", ext[256] = "", proto[64] = "";
    for (char *h = nl ? nl + 2 : NULL; h && *h;) {
        char *e = strstr(h, "\r\n");
        if (e) *e = 0;
        char *colon = strchr(h, ':');
        if (colon) {
            const char *v = skip_ws(colon + 1, colon + 1 + strlen(colon + 1));
            const size_t kn = (size_t)(colon - h);
#define TAKE(name, dst) if (kn == strlen(name) && ieq(h, name, kn)) { \
                const size_t have = strlen(dst); \
                snprintf(dst + have, sizeof dst - have, "%s%s", have ? ", " : "", v); }
            TAKE("Sec-WebSocket-Accept", accept)
            TAKE("Upgrade", upgrade)
            TAKE("Connection", connection)
            TAKE("Sec-WebSocket-Extensions", ext)
            TAKE("Sec-WebSocket-Protocol", proto)
#undef TAKE
        }
        h = e ? e + 2 : NULL;
    }
    if (!has_token(upgrade, "websocket")) return fail(ws, "the upgrade answer has no Upgrade: websocket%s", NULL);
    if (!has_token(connection, "upgrade")) return fail(ws, "the upgrade answer has no Connection: Upgrade%s", NULL);
    if (proto[0]) return fail(ws, "the server chose a subprotocol that was not offered: %s", proto);
    char cat[96], want[32];
    unsigned char digest[20];
    snprintf(cat, sizeof cat, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    if (!sha1(cat, strlen(cat), digest)) return fail(ws, "SHA-1 unavailable%s", NULL);
    base64(digest, sizeof digest, want);
    *(char *)trim_end(accept, accept + strlen(accept)) = 0;
    if (strcmp(accept, want) != 0)
        return fail(ws, "the server's Sec-WebSocket-Accept is wrong: %s", accept);
    if (ext[0] && !accept_extensions(ws, ext, offer)) return 0;

    if (ws->deflate) {
        if (inflateInit2(&ws->inf, -15) != Z_OK) return fail(ws, "inflateInit failed%s", NULL);
        ws->inf_ok = 1;
        if (ws->cli_bits >= 9) {
            if (deflateInit2(&ws->def, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -ws->cli_bits, 8, Z_DEFAULT_STRATEGY) != Z_OK)
                return fail(ws, "deflateInit failed%s", NULL);
            ws->def_ok = 1;
        }
    }
    return 1;
}

BofWs *bof_ws_open(const char *url, int flags, const char *user_agent, char *err, size_t errcap)
{
    if (err && errcap) err[0] = 0;
    const int tls = !strncmp(url, "wss://", 6);
    if (!tls && strncmp(url, "ws://", 5)) { if (err) snprintf(err, errcap, "not a ws:// or wss:// address: %s", url); return NULL; }
    const char *auth = url + (tls ? 6 : 5);
    const char *slash = strchr(auth, '/');
    char hostport[300], path[512], curl_url[900];
    snprintf(hostport, sizeof hostport, "%.*s", slash ? (int)(slash - auth) : (int)strlen(auth), auth);
    snprintf(path, sizeof path, "%s", slash ? slash : "/");
    /* the Host header: drop the port when it is the scheme's default */
    char host_header[300];
    snprintf(host_header, sizeof host_header, "%s", hostport);
    const char *close_br = strrchr(host_header, ']');
    char *colon = strrchr(host_header, ':');
    if (colon && (!close_br || colon > close_br) && !strcmp(colon + 1, tls ? "443" : "80")) *colon = 0;
    snprintf(curl_url, sizeof curl_url, "%s://%s/", tls ? "https" : "http", hostport);

    BofWs *ws = (BofWs *)calloc(1, sizeof *ws);
    if (!ws) return NULL;
    ws->sock = CURL_SOCKET_BAD;
    ws->curl = curl_easy_init();
    if (!ws->curl) { free(ws); if (err) snprintf(err, errcap, "curl_easy_init failed"); return NULL; }
    curl_easy_setopt(ws->curl, CURLOPT_URL, curl_url);
    curl_easy_setopt(ws->curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(ws->curl, CURLOPT_CONNECTTIMEOUT, 10L);
    if (s_test_ca[0]) {   /* tools/test/ws only: a local CA for a wss:// test server */
        curl_easy_setopt(ws->curl, CURLOPT_CAINFO, s_test_ca);
        curl_easy_setopt(ws->curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NO_REVOKE);
    }
    const CURLcode r = curl_easy_perform(ws->curl);
    if (r != CURLE_OK) fail(ws, "%s", curl_easy_strerror(r));
    else {
        curl_easy_getinfo(ws->curl, CURLINFO_ACTIVESOCKET, &ws->sock);
        handshake(ws, host_header, path, flags & kBofWs_OfferDeflate, user_agent);
    }
    if (ws->failed) {
        if (err) snprintf(err, errcap, "%s", ws->err);
        ws->close_sent = 1;   /* nothing to close politely: the upgrade never finished */
        bof_ws_close(ws, 0);
        return NULL;
    }
    return ws;
}

void bof_ws_close(BofWs *ws, int wait_ms)
{
    if (!ws) return;
    if (!ws->failed && !ws->close_sent && ws->curl) {
        send_close(ws, 1000);
        const uint64_t end = now_ms() + (uint64_t)(wait_ms > 0 ? wait_ms : 0);
        while (!ws->failed && !ws->close_recv && now_ms() < end) {
            if (!bof_ws_poll(ws, NULL, NULL)) break;
            wait_socket(ws, 0, 20);
        }
    }
    if (ws->curl) curl_easy_cleanup(ws->curl);
    if (ws->inf_ok) inflateEnd(&ws->inf);
    if (ws->def_ok) deflateEnd(&ws->def);
    free(ws->in); free(ws->msg); free(ws->out); free(ws->frame);
    free(ws);
}

const char *bof_ws_extensions(const BofWs *ws) { return ws ? ws->ext : ""; }
int bof_ws_deflate(const BofWs *ws) { return ws && ws->deflate; }
const char *bof_ws_error(const BofWs *ws) { return ws ? ws->err : ""; }
