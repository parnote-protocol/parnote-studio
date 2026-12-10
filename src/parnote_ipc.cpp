// Parnote Studio's parnote-walletd client (WP4), as walletd/README.md has
// the wire: a frame is a big-endian u32 length and that many bytes (1 to
// 65536) of one UTF-8 JSON object. Requests are {"v":1,"id":N,"method":M,
// "params":{...}}, with "idem" on swap.prepare and swap.cancel; responses
// carry the request's id and "ok" or "err"; pushes carry "event". Zero
// STL, zero exceptions.
//
// Three layers, bottom up:
//   1. Framing, pure: parnote_frame_next finds whole frames in a buffer,
//      refusing a zero or oversized length from the header alone.
//   2. Transport, the platform's: a POSIX AF_UNIX socket whose reader
//      thread blocks in poll on the socket and a wake pipe (no timeout,
//      so an idle connection never wakes anyone), posting each frame to
//      a Mailbox, then the connection's end. Windows names the plan's
//      pipe and stubs the rest until the Win32 walletd lands.
//   3. Protocol, portable, on the GUI thread: hello, subscribe, status,
//      the pill's net.state, swap.state timelines, and the independent
//      check of every spend summary walletd returns, which Studio refuses
//      to show unless its own digest and confirm code agree.
//
// The transport's memory is the C library's (malloc, free), as the HTTP
// edge's is, since its reader thread may outlive the caller's interest:
// closing never waits for the thread, which may be posting to a full
// mailbox that only the closing thread drains. A reference count frees
// the connection once both are done with it.

// Framing

// The frame at the front of p (len bytes): its payload in *frame and
// the bytes it takes, header included, in *used.
static i32 parnote_frame_next(u8 *p, iz len, Str *frame, iz *used)
{
    if (len < PIPC_HEADER) {
        return PFRAME_NEED;
    }
    u32 n = (u32)p[0]<<24 | (u32)p[1]<<16 | (u32)p[2]<<8 | (u32)p[3];
    if (!n) {
        return PFRAME_EMPTY;
    } else if (n > PIPC_MAXFRAME) {
        return PFRAME_OVERSIZED;
    } else if (len-PIPC_HEADER < (iz)n) {
        return PFRAME_NEED;
    }
    *frame = {p+PIPC_HEADER, (iz)n};
    *used  = PIPC_HEADER + (iz)n;
    return PFRAME_OK;
}

// A payload framed for the wire, or a null string for an empty or
// oversized one, which no peer may send.
static Str parnote_frame_encode(Arena *a, Str payload)
{
    if (payload.len<1 || payload.len>PIPC_MAXFRAME) {
        return {};
    }
    u32 n = (u32)payload.len;
    Str r = {alloc<u8>(a, PIPC_HEADER+payload.len), PIPC_HEADER+payload.len};
    r.data[0] = (u8)(n >> 24);
    r.data[1] = (u8)(n >> 16);
    r.data[2] = (u8)(n >> 8);
    r.data[3] = (u8)n;
    copybytes(r.data+PIPC_HEADER, payload.data, payload.len);
    return r;
}


// Canonical form (JCS) and the summary digest
//
// The integer-only RFC 8785 subset walletd and parnote-maker share
// (walletd/src/jcs.rs): keys ASCII, sorted bytewise, no number with a
// fraction or exponent, strings escaped minimally and otherwise verbatim.
// A repeated key, which walletd's strict parser never lets through, is
// refused here too rather than resolved.

static void parnote_jcsstr(Buf *b, Str s)
{
    static char const hex[] = "0123456789abcdef";
    putbyte(b, '"');
    for (iz i = 0; i < s.len; i++) {
        u8 c = s.data[i];
        switch (c) {
        case '"':  print(b, "\\\""); break;
        case '\\': print(b, "\\\\"); break;
        case '\b': print(b, "\\b");  break;
        case '\f': print(b, "\\f");  break;
        case '\n': print(b, "\\n");  break;
        case '\r': print(b, "\\r");  break;
        case '\t': print(b, "\\t");  break;
        default:
            if (c < 0x20) {
                print(b, "\\u00");
                putbyte(b, (u8)hex[c>>4]);
                putbyte(b, (u8)hex[c&15]);
            } else {
                putbyte(b, c);
            }
        }
    }
    putbyte(b, '"');
}

// Bytewise order of two keys.
static b32 parnote_keybefore(Str x, Str y)
{
    iz n = x.len<y.len ? x.len : y.len;
    for (iz i = 0; i < n; i++) {
        if (x.data[i] != y.data[i]) {
            return x.data[i] < y.data[i];
        }
    }
    return x.len < y.len;
}

static b32 parnote_jcsvalue(Buf *b, Json *j, i32 depth)
{
    if (depth > JSON_MAXDEPTH) {
        return 0;
    }
    switch (j->type) {
    case JSON_NULL:
        print(b, "null");
        return 1;
    case JSON_BOOL:
        print(b, j->boolean ? Str("true") : Str("false"));
        return 1;
    case JSON_NUMBER: {
        Str r = j->raw;
        for (iz i = 0; i < r.len; i++) {
            if (r.data[i]=='.' || r.data[i]=='e' || r.data[i]=='E') {
                return 0;  // no canonical form in the integer-only subset
            }
        }
        if (r == Str("-0")) {
            return 0;
        }
        print(b, r);
        return 1;
    }
    case JSON_STRING:
        parnote_jcsstr(b, j->str);
        return 1;
    case JSON_ARRAY: {
        putbyte(b, '[');
        iz i = 0;
        for (Json *e = j->child; e; e = e->next, i++) {
            if (i) {
                putbyte(b, ',');
            }
            if (!parnote_jcsvalue(b, e, depth+1)) {
                return 0;
            }
        }
        putbyte(b, ']');
        return 1;
    }
    case JSON_OBJECT: {
        // Keys ASCII and each once, then emitted in order by picking the
        // least key past the last one each time: quadratic, allocating
        // nothing, for the dozens of members a summary has
        iz n = 0;
        for (Json *e = j->child; e; e = e->next, n++) {
            for (iz k = 0; k < e->key.len; k++) {
                if (e->key.data[k] >= 0x80) {
                    return 0;
                }
            }
            for (Json *f = e->next; f; f = f->next) {
                if (f->key == e->key) {
                    return 0;  // repeated key
                }
            }
        }
        putbyte(b, '{');
        Json *last = 0;
        for (iz i = 0; i < n; i++) {
            Json *next = 0;
            for (Json *e = j->child; e; e = e->next) {
                b32 past = !last || parnote_keybefore(last->key, e->key);
                if (past && (!next || parnote_keybefore(e->key, next->key))) {
                    next = e;
                }
            }
            if (i) {
                putbyte(b, ',');
            }
            parnote_jcsstr(b, next->key);
            putbyte(b, ':');
            if (!parnote_jcsvalue(b, next, depth+1)) {
                return 0;
            }
            last = next;
        }
        putbyte(b, '}');
        return 1;
    }
    }
    return 0;  // missing
}

// JCS(j) into *out, in perm. 0 if it has none.
static b32 parnote_jcs(Arena *perm, Json *j, Str *out)
{
    Buf b(perm, 1024);
    if (!parnote_jcsvalue(&b, j, 0)) {
        *out = {};
        return 0;
    }
    *out = finish(&b);
    return 1;
}

// SHA-256("parnote-walletd-summary-v1" || 0x00 || jcs), 64 lowercase hex.
static Str parnote_summary_digest(Arena *a, Str jcs)
{
    u8     zero = 0;
    Sha256 h    = sha256init();
    sha256put(&h, Str("parnote-walletd-summary-v1"));
    sha256put(&h, Str(&zero, 1));
    sha256put(&h, jcs);
    return sha256hex(a, h);
}

// The 6-digit code of a digest: its first 8 bytes as a big-endian u64,
// mod 1000000, zero-padded. 0 if hex is no digest.
static b32 parnote_confirm_code(Str hex, char out[7])
{
    if (hex.len != 64) {
        return 0;
    }
    u64 v = 0;
    for (i32 i = 0; i < 64; i++) {
        i32 d = hexval(hex.data[i]);
        if (d<0 || (hex.data[i]>='A' && hex.data[i]<='F')) {
            return 0;
        }
        v = i<16 ? v<<4 | (u64)d : v;
    }
    u64 c = v % 1000000;
    for (i32 i = 5; i >= 0; i--) {
        out[i] = (char)('0' + c%10);
        c /= 10;
    }
    out[6] = 0;
    return 1;
}

static b32 parnote_ishex(Str s, iz len)
{
    if (s.len != len) {
        return 0;
    }
    for (iz i = 0; i < s.len; i++) {
        u8 c = s.data[i];
        if (!digit(c) && !(c>='a' && c<='f')) {
            return 0;
        }
    }
    return 1;
}

// A base58 key as walletd takes maker_id: 32 to 44 characters of the
// Bitcoin alphabet. walletd decodes it; this only keeps junk off the wire.
static b32 parnote_isbase58(Str s)
{
    if (s.len<32 || s.len>44) {
        return 0;
    }
    for (iz i = 0; i < s.len; i++) {
        u8 c = s.data[i];
        b32 ok = (c>='1' && c<='9') || (c>='A' && c<='H') || (c>='J' && c<='N') ||
                 (c>='P' && c<='Z') || (c>='a' && c<='k') || (c>='m' && c<='z');
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

// A base-10 amount string as the wire has it: digits, no sign, no
// leading zero, nonzero unless zero is allowed.
static b32 parnote_isdec(Str s)
{
    if (!s.len || s.len>20 || (s.data[0]=='0' && s.len>1)) {
        return 0;
    }
    for (iz i = 0; i < s.len; i++) {
        if (!digit(s.data[i])) {
            return 0;
        }
    }
    return 1;
}

// A decimal the user typed ("1.5") as atomic units of an asset with that
// many decimals ("1500000000" for SOL's 9), exactly, never through a
// float. 0 for anything else: a sign, an exponent, more fraction digits
// than the asset has, zero, or past an i64.
static b32 parnote_amount_atomic(Str text, i32 decimals, char *out, iz cap)
{
    Str s = trim(text);
    if (!s.len || cap < 21) {
        return 0;
    }
    i64 v    = 0;
    i32 frac = -1;  // fraction digits seen, -1 before the point
    for (iz i = 0; i < s.len; i++) {
        u8 c = s.data[i];
        if (c == '.') {
            if (frac >= 0) {
                return 0;
            }
            frac = 0;
            continue;
        } else if (!digit(c)) {
            return 0;
        } else if (frac >= 0 && ++frac > decimals) {
            return 0;
        }
        if (v > (0x7fffffffffffffff - 9)/10) {
            return 0;
        }
        v = v*10 + (c - '0');
    }
    if (frac == 0 && s.len == 1) {
        return 0;  // "." alone
    }
    for (i32 i = frac<0 ? 0 : frac; i < decimals; i++) {
        if (v > 0x7fffffffffffffff/10) {
            return 0;
        }
        v *= 10;
    }
    if (v <= 0) {
        return 0;
    }
    char tmp[24];
    i32  n = 0;
    for (; v; v /= 10) {
        tmp[n++] = (char)('0' + v%10);
    }
    for (i32 i = 0; i < n; i++) {
        out[i] = tmp[n-1-i];
    }
    out[n] = 0;
    return 1;
}

// The least output a slippage bound allows below an estimate in atomic
// units: floor(estimate * (10000 - bps) / 10000), 0 if none can be had.
static i64 parnote_min_out(f64 estimate, i64 bps)
{
    if (!(estimate > 0) || bps<0 || bps>10000 || estimate > 9.0e18) {
        return 0;
    }
    f64 v = estimate * (f64)(10000 - bps) / 10000.0;
    return v < 1 ? 0 : (i64)v;
}


// Transport

static Str parnote_ipc_path(Arena *a, Str home);
static ParnoteIpc *parnote_ipc_open(Str path, Mailbox *m, u32 rectype, u64 gen,
                                    b32 thread, i32 *donep, char *err, iz errcap);
static b32  parnote_ipc_send(ParnoteIpc *, Str payload);
static void parnote_ipc_close(ParnoteIpc *);
static i32  parnote_ipc_pump(ParnoteIpc *, i32 ms);

static void parnote_seterr(char *err, iz cap, Str msg)
{
    if (err && cap > 0) {
        parnote_copy_cstr(err, cap, msg);
    }
}

// The Win32 errors the Windows reader tells apart (winerror.h).
enum : i32 {
    PIPC_ERR_BROKEN        = 109,  // ERROR_BROKEN_PIPE
    PIPC_ERR_NOT_CONNECTED = 233,  // ERROR_PIPE_NOT_CONNECTED
    PIPC_ERR_ABORTED       = 995,  // ERROR_OPERATION_ABORTED
};

// What the Windows reader does once an overlapped read finished or was
// cancelled (pure, so every platform's tests check it): -1 once the
// opener let go; PIPC_END_IOERR while the stop event is set without that,
// which parnote_ipc_send does when a write failed (the event is manual
// reset, so going on would wake at once, cancel the read and spin); 0 to
// go on, for a read that delivered (ok) or was cancelled by a pump
// timeout; else the end the read's error means.
static i32 parnote_ipc_readend(b32 closing, b32 stopped, b32 ok, i32 err)
{
    if (closing) {
        return -1;
    } else if (stopped) {
        return PIPC_END_IOERR;
    } else if (ok || err==PIPC_ERR_ABORTED) {
        return 0;
    }
    return err==PIPC_ERR_BROKEN || err==PIPC_ERR_NOT_CONNECTED ? PIPC_END_EOF : PIPC_END_IOERR;
}

#if !defined(_WIN32)

struct ParnoteIpc {
    i32      fd;
    i32      wake[2];   // the closing thread writes, the reader polls
    Mailbox *mbox;
    u32      rectype;
    u64      gen;
    i32      refs;      // atomic: the opener's and the reader thread's
    i32      closing;   // atomic: the opener let go
    i32     *donep;     // atomic store of 1 as the reader exits, if given
    b32      broken;    // a send failed (opener's thread only)
    iz       len;
    u8       buf[PIPC_HEADER + PIPC_MAXFRAME];
};

static void parnote_ipc_release(ParnoteIpc *c)
{
    if (__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL)) {
        return;
    }
    close(c->fd);
    close(c->wake[0]);
    close(c->wake[1]);
    free(c);
}

static b32 parnote_cloexec(i32 fd)
{
    i32 f = fcntl(fd, F_GETFD);
    return f>=0 && fcntl(fd, F_SETFD, f|FD_CLOEXEC)==0;
}

// Where walletd listens: run/walletd.sock under the Tier-3 deny root.
static Str parnote_ipc_path(Arena *a, Str home)
{
    if (!home.len) {
        return {};
    }
    return concat(a, home, "/.local/share/parnote/run/walletd.sock");
}

// One round of the reader: wait for bytes (ms milliseconds, forever if
// negative), read what came, and post each whole frame. Returns 0 to go
// on, a PIPC_END_* when the connection ended, or -1 when the opener let
// go (nothing more is posted then).
static i32 parnote_ipc_pump(ParnoteIpc *c, i32 ms)
{
    struct pollfd fds[2] = {};
    fds[0].fd     = c->fd;
    fds[0].events = POLLIN;
    fds[1].fd     = c->wake[0];
    fds[1].events = POLLIN;
    i32 r = poll(fds, 2, ms);
    if (__atomic_load_n(&c->closing, __ATOMIC_ACQUIRE)) {
        return -1;
    } else if (r < 0) {
        return errno==EINTR ? 0 : PIPC_END_IOERR;
    } else if (!r) {
        return 0;
    } else if (fds[1].revents) {
        return -1;
    }
    iz room = (iz)sizeof(c->buf) - c->len;
    ssize_t n = read(c->fd, c->buf+c->len, (size_t)room);
    if (n < 0) {
        return errno==EINTR || errno==EAGAIN ? 0 : PIPC_END_IOERR;
    } else if (!n) {
        return PIPC_END_EOF;
    }
    c->len += (iz)n;
    iz off = 0;
    for (;;) {
        Str frame = {};
        iz  used  = 0;
        i32 st    = parnote_frame_next(c->buf+off, c->len-off, &frame, &used);
        if (st == PFRAME_EMPTY) {
            return PIPC_END_EMPTY;
        } else if (st == PFRAME_OVERSIZED) {
            return PIPC_END_OVERSIZED;
        } else if (st == PFRAME_NEED) {
            break;
        }
        mailpost(c->mbox, c->rectype+PIPC_REC_FRAME, c->gen, frame, 1);
        off += used;
    }
    if (off) {
        __builtin_memmove(c->buf, c->buf+off, (uz)(c->len-off));
        c->len -= off;
    }
    return 0;
}

static void *parnote_ipc_reader(void *arg)
{
    ParnoteIpc *c   = (ParnoteIpc *)arg;
    i32         end = 0;
    while (!(end = parnote_ipc_pump(c, -1))) {}
    if (end > 0 && !__atomic_load_n(&c->closing, __ATOMIC_ACQUIRE)) {
        u8 why = (u8)end;
        mailpost(c->mbox, c->rectype+PIPC_REC_END, c->gen, Str(&why, 1), 1);
    }
    if (c->donep) {
        __atomic_store_n(c->donep, 1, __ATOMIC_RELEASE);
    }
    parnote_ipc_release(c);
    return 0;
}

// Connect to walletd at path. With thread, a detached reader thread then
// posts every frame to m as rectype+PIPC_REC_FRAME and the end as
// rectype+PIPC_REC_END, both with id gen; without it (tests), the caller
// pumps. The peer must run as this user (SO_PEERCRED, getpeereid), as
// walletd checks Studio in turn. Null on failure, with why in err.
static ParnoteIpc *parnote_ipc_open(Str path, Mailbox *m, u32 rectype, u64 gen,
                                    b32 thread, i32 *donep, char *err, iz errcap)
{
    struct sockaddr_un sa = {};
    if (!path.len) {
        parnote_seterr(err, errcap, "no home directory, so no walletd socket");
        return 0;
    } else if (path.len >= (iz)sizeof(sa.sun_path)) {
        parnote_seterr(err, errcap, "the walletd socket's path is too long");
        return 0;
    }
    for (iz i = 0; i < path.len; i++) {
        if (!path.data[i]) {
            parnote_seterr(err, errcap, "the walletd socket's path holds a null byte");
            return 0;
        }
    }
    sa.sun_family = AF_UNIX;
    copybytes(sa.sun_path, path.data, path.len);

    i32 fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || !parnote_cloexec(fd)) {
        if (fd >= 0) {
            close(fd);
        }
        parnote_seterr(err, errcap, "cannot make a socket");
        return 0;
    }
    #ifdef SO_NOSIGPIPE
    i32 one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    #endif
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa))) {
        b32 none = errno==ENOENT || errno==ECONNREFUSED;
        close(fd);
        parnote_seterr(err, errcap, none ? Str("walletd is not running")
                                         : Str("cannot connect to walletd's socket"));
        return 0;
    }

    #if defined(__linux__)
    struct ucred cred = {};
    socklen_t    clen = sizeof(cred);
    b32 same = !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) &&
               clen==sizeof(cred) && cred.uid==geteuid();
    #else
    uid_t uid = 0;
    gid_t gid = 0;
    b32 same = !getpeereid(fd, &uid, &gid) && uid==geteuid();
    #endif
    if (!same) {
        close(fd);
        parnote_seterr(err, errcap, "the walletd socket belongs to another user");
        return 0;
    }

    i32 wake[2] = {-1, -1};
    if (pipe(wake) || !parnote_cloexec(wake[0]) || !parnote_cloexec(wake[1])) {
        if (wake[0] >= 0) {
            close(wake[0]);
            close(wake[1]);
        }
        close(fd);
        parnote_seterr(err, errcap, "cannot make a wake pipe");
        return 0;
    }

    ParnoteIpc *c = (ParnoteIpc *)malloc(sizeof(ParnoteIpc));
    if (!c) {
        close(fd);
        close(wake[0]);
        close(wake[1]);
        parnote_seterr(err, errcap, "out of memory");
        return 0;
    }
    c->fd      = fd;
    c->wake[0] = wake[0];
    c->wake[1] = wake[1];
    c->mbox    = m;
    c->rectype = rectype;
    c->gen     = gen;
    c->refs    = thread ? 2 : 1;
    c->closing = 0;
    c->donep   = donep;
    c->broken  = 0;
    c->len     = 0;
    if (!thread) {
        return c;
    }

    // As os_thread's: detached, small, every signal blocked but faults
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, (size_t)256<<10);
    sigset_t all, old;
    sigfillset(&all);
    sigdelset(&all, SIGTRAP);
    sigdelset(&all, SIGILL);
    sigdelset(&all, SIGSEGV);
    sigdelset(&all, SIGBUS);
    sigdelset(&all, SIGFPE);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_t thr;
    b32 ok = !pthread_create(&thr, &attr, parnote_ipc_reader, c);
    pthread_sigmask(SIG_SETMASK, &old, 0);
    pthread_attr_destroy(&attr);
    if (!ok) {
        c->refs = 1;
        parnote_ipc_release(c);
        parnote_seterr(err, errcap, "cannot start the walletd reader thread");
        return 0;
    }
    return c;
}

// Frame and queue one payload, never waiting long: a request is far
// smaller than the socket's buffer, so a send that cannot finish within
// a second means walletd stopped reading, and the connection is broken.
static b32 parnote_ipc_send(ParnoteIpc *c, Str payload)
{
    if (!c || c->broken || payload.len<1 || payload.len>PIPC_MAXFRAME) {
        return 0;
    }
    u8 head[PIPC_HEADER] = {
        (u8)(payload.len >> 24), (u8)(payload.len >> 16),
        (u8)(payload.len >> 8),  (u8)payload.len,
    };
    #ifdef MSG_NOSIGNAL
    i32 flags = MSG_NOSIGNAL | MSG_DONTWAIT;
    #else
    i32 flags = MSG_DONTWAIT;
    #endif
    iz total = PIPC_HEADER + payload.len;
    iz sent  = 0;
    for (i32 tries = 0; sent < total;) {
        struct iovec iov[2] = {};
        i32 niov = 0;
        if (sent < PIPC_HEADER) {
            iov[niov].iov_base = head + sent;
            iov[niov].iov_len  = (size_t)(PIPC_HEADER - sent);
            niov++;
            iov[niov].iov_base = payload.data;
            iov[niov].iov_len  = (size_t)payload.len;
            niov++;
        } else {
            iov[niov].iov_base = payload.data + (sent - PIPC_HEADER);
            iov[niov].iov_len  = (size_t)(total - sent);
            niov++;
        }
        struct msghdr msg = {};
        msg.msg_iov    = iov;
        msg.msg_iovlen = niov;
        ssize_t n = sendmsg(c->fd, &msg, flags);
        if (n > 0) {
            sent += (iz)n;
            continue;
        } else if (n<0 && errno==EINTR) {
            continue;
        } else if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK) && tries++ < 5) {
            struct pollfd p = {};
            p.fd     = c->fd;
            p.events = POLLOUT;
            poll(&p, 1, 200);
            continue;
        }
        c->broken = 1;
        shutdown(c->fd, SHUT_RDWR);  // the reader then ends it
        return 0;
    }
    return 1;
}

// Let go of the connection: the reader thread wakes, posts nothing more,
// and frees it once it exits; this never waits for it.
static void parnote_ipc_close(ParnoteIpc *c)
{
    if (!c) {
        return;
    }
    __atomic_store_n(&c->closing, 1, __ATOMIC_RELEASE);
    shutdown(c->fd, SHUT_RDWR);
    u8 x = 1;
    ssize_t n = write(c->wake[1], &x, 1);
    (void)n;
    parnote_ipc_release(c);
}

#elif defined(PROSPERO_TEST_PLATFORM)

// The Windows build of the unit tests (main_test.cpp): its platform layer
// is in-memory and has no pipes, events or threads, so the transport is a
// stub that never connects; the protocol layer below is tested against
// canned frames, as on POSIX, and the real Win32 transport is compiled
// only into the app (main_win32.cpp).
struct ParnoteIpc {
    i32 unused;
};

static Str parnote_ipc_path(Arena *a, Str)
{
    return os_walletd_pipe(0, a);
}

static ParnoteIpc *parnote_ipc_open(Str, Mailbox *, u32, u64, b32, i32 *, char *err, iz errcap)
{
    parnote_seterr(err, errcap, "no walletd transport in the unit tests");
    return 0;
}

static b32  parnote_ipc_send(ParnoteIpc *, Str) { return 0; }
static void parnote_ipc_close(ParnoteIpc *) {}
static i32  parnote_ipc_pump(ParnoteIpc *, i32) { return PIPC_END_IOERR; }

#else  // _WIN32, the app

// walletd's Windows endpoint, \\.\pipe\parnote-walletd-<user SID>
// (walletd/src/transport/windows.rs): owned by the user's SID with a DACL
// of that SID alone, PIPE_REJECT_REMOTE_CLIENTS, its first instance
// walletd's. Studio opens it only if the pipe is owned by this user
// (pipeopen's EqualSid check, as walletd's kernel-enforced DACL checks
// Studio in turn), at SECURITY_IDENTIFICATION. A reader thread waits on
// one overlapped read and a stop event, so an idle connection costs no
// wakeups, and posts each whole frame to the mailbox; the end goes as a
// last record, as on POSIX.
struct ParnoteIpc {
    uz       h;
    uz       stop;      // manual reset: the opener let go
    uz       rev;       // the reader's overlapped event
    uz       wev;       // the sender's overlapped event
    Mailbox *mbox;
    u32      rectype;
    u64      gen;
    i32      refs;      // atomic: the opener's and the reader thread's
    i32      closing;   // atomic: the opener let go
    i32     *donep;     // atomic store of 1 as the reader exits, if given
    b32      broken;    // a send failed (opener's thread only)
    iz       len;
    u8       buf[PIPC_HEADER + PIPC_MAXFRAME];
};

static void parnote_ipc_release(ParnoteIpc *c)
{
    if (__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL)) {
        return;
    }
    uz hs[] = {c->h, c->stop, c->rev, c->wev};
    for (i32 i = 0; i < countof(hs); i++) {
        if (hs[i] && hs[i]!=INVALID_HANDLE_VALUE) {
            CloseHandle(hs[i]);
        }
    }
    HeapFree(GetProcessHeap(), 0, c);
}

// The user's walletd pipe (os_walletd_pipe); empty when the user's SID is
// unknown, which the opener reports.
static Str parnote_ipc_path(Arena *a, Str)
{
    return os_walletd_pipe(0, a);
}

// Whether the stop event is set: the opener let go, or a send failed.
static b32 parnote_ipc_stopped(ParnoteIpc *c)
{
    return WaitForSingleObject(c->stop, 0) == WAIT_OBJECT_0;
}

// One round of the reader, as the POSIX one: wait for bytes (ms
// milliseconds, forever if negative) or the stop event, read what came,
// and post each whole frame. Returns 0 to go on, a PIPC_END_* when the
// connection ended, or -1 when the opener let go (parnote_ipc_readend).
static i32 parnote_ipc_pump(ParnoteIpc *c, i32 ms)
{
    i32 end = parnote_ipc_readend(__atomic_load_n(&c->closing, __ATOMIC_ACQUIRE),
                                  parnote_ipc_stopped(c), 1, 0);
    if (end) {
        return end;
    }
    Overlapped ov = {};
    ov.event = c->rev;
    ResetEvent(c->rev);
    iz  room = (iz)sizeof(c->buf) - c->len;
    b32 ok   = ReadFile(c->h, c->buf+c->len, (i32)room, 0, &ov);
    i32 err  = ok ? 0 : GetLastError();
    if (!ok && err!=ERROR_IO_PENDING) {
        return err==ERROR_BROKEN_PIPE || err==PIPC_ERR_NOT_CONNECTED ? PIPC_END_EOF : PIPC_END_IOERR;
    }
    if (!ok) {
        uz  hs[] = {c->rev, c->stop};
        i32 w    = WaitForMultipleObjects(2, hs, 0, ms<0 ? INFINITE : ms);
        if (w != WAIT_OBJECT_0) {
            CancelIo(c->h);  // this thread's read only
        }
    }
    i32 n = 0;
    ok  = GetOverlappedResult(c->h, &ov, &n, 1);  // done, or cancelled
    err = ok ? 0 : GetLastError();
    end = parnote_ipc_readend(__atomic_load_n(&c->closing, __ATOMIC_ACQUIRE),
                              parnote_ipc_stopped(c), ok, err);
    if (end || !ok) {
        return end;
    }
    c->len += (iz)n;
    iz off = 0;
    for (;;) {
        Str frame = {};
        iz  used  = 0;
        i32 st    = parnote_frame_next(c->buf+off, c->len-off, &frame, &used);
        if (st == PFRAME_EMPTY) {
            return PIPC_END_EMPTY;
        } else if (st == PFRAME_OVERSIZED) {
            return PIPC_END_OVERSIZED;
        } else if (st == PFRAME_NEED) {
            break;
        }
        mailpost(c->mbox, c->rectype+PIPC_REC_FRAME, c->gen, frame, 1);
        off += used;
    }
    if (off) {
        __builtin_memmove(c->buf, c->buf+off, (uz)(c->len-off));
        c->len -= off;
    }
    return 0;
}

static void parnote_ipc_reader(void *arg)
{
    ParnoteIpc *c   = (ParnoteIpc *)arg;
    i32         end = 0;
    while (!(end = parnote_ipc_pump(c, -1))) {}
    if (end > 0 && !__atomic_load_n(&c->closing, __ATOMIC_ACQUIRE)) {
        u8 why = (u8)end;
        mailpost(c->mbox, c->rectype+PIPC_REC_END, c->gen, Str(&why, 1), 1);
    }
    if (c->donep) {
        __atomic_store_n(c->donep, 1, __ATOMIC_RELEASE);
    }
    parnote_ipc_release(c);
}

// Connect to walletd's pipe, as the POSIX opener: with thread, a reader
// thread posts every frame and the end; without it (tests), the caller
// pumps. Null on failure, with why in err.
static ParnoteIpc *parnote_ipc_open(Str path, Mailbox *m, u32 rectype, u64 gen,
                                    b32 thread, i32 *donep, char *err, iz errcap)
{
    if (!path.len) {
        parnote_seterr(err, errcap, "this user's SID is unknown, so no walletd pipe");
        return 0;
    }
    alignas(16) byte mem[1<<12];
    Arena scratch = {mem, mem+sizeof(mem)};
    uz    h       = pipeopen(scratch, path);
    if (h == INVALID_HANDLE_VALUE) {
        i32 e = GetLastError();
        parnote_seterr(err, errcap, e==ERROR_PIPEOWNER      ? Str("the walletd pipe belongs to another user")
                                  : e==ERROR_FILE_NOT_FOUND ? Str("walletd is not running")
                                  : Str("cannot connect to walletd's pipe"));
        return 0;
    }
    uz          heap = GetProcessHeap();
    ParnoteIpc *c    = (ParnoteIpc *)HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(ParnoteIpc));
    if (!c) {
        CloseHandle(h);
        parnote_seterr(err, errcap, "out of memory");
        return 0;
    }
    c->h       = h;
    c->stop    = CreateEventW(0, 1, 0, 0);
    c->rev     = CreateEventW(0, 1, 0, 0);
    c->wev     = CreateEventW(0, 1, 0, 0);
    c->mbox    = m;
    c->rectype = rectype;
    c->gen     = gen;
    c->refs    = 1;
    c->donep   = donep;
    if (!c->stop || !c->rev || !c->wev) {
        parnote_ipc_release(c);
        parnote_seterr(err, errcap, "cannot make the walletd pipe's events");
        return 0;
    }
    if (!thread) {
        return c;
    }
    c->refs = 2;
    if (!os_thread(0, parnote_ipc_reader, c)) {
        c->refs = 1;
        parnote_ipc_release(c);
        parnote_seterr(err, errcap, "cannot start the walletd reader thread");
        return 0;
    }
    return c;
}

// Write all of p, each write bounded by a second: a request is far
// smaller than the pipe's buffer, so one that cannot finish means walletd
// stopped reading.
static b32 parnote_ipc_write(ParnoteIpc *c, u8 *p, iz len)
{
    while (len > 0) {
        Overlapped ov = {};
        ov.event = c->wev;
        ResetEvent(c->wev);
        b32 ok = WriteFile(c->h, p, (i32)len, 0, &ov);
        if (!ok && GetLastError()!=ERROR_IO_PENDING) {
            return 0;
        }
        i32 n = 0;
        if (!ok && WaitForSingleObject(c->wev, 1000)!=WAIT_OBJECT_0) {
            CancelIo(c->h);  // this thread's write only
            GetOverlappedResult(c->h, &ov, &n, 1);
            return 0;
        }
        if (!GetOverlappedResult(c->h, &ov, &n, 1) || n<=0) {
            return 0;
        }
        p   += n;
        len -= n;
    }
    return 1;
}

static b32 parnote_ipc_send(ParnoteIpc *c, Str payload)
{
    if (!c || c->broken || payload.len<1 || payload.len>PIPC_MAXFRAME) {
        return 0;
    }
    u8 head[PIPC_HEADER] = {
        (u8)(payload.len >> 24), (u8)(payload.len >> 16),
        (u8)(payload.len >> 8),  (u8)payload.len,
    };
    if (!parnote_ipc_write(c, head, PIPC_HEADER) || !parnote_ipc_write(c, payload.data, payload.len)) {
        c->broken = 1;
        SetEvent(c->stop);  // the reader then ends it
        return 0;
    }
    return 1;
}

// Let go of the connection: the reader thread wakes, posts nothing more,
// and frees it once it exits; this never waits for it.
static void parnote_ipc_close(ParnoteIpc *c)
{
    if (!c) {
        return;
    }
    __atomic_store_n(&c->closing, 1, __ATOMIC_RELEASE);
    SetEvent(c->stop);
    parnote_ipc_release(c);
}

#endif  // _WIN32


// Protocol

static Str parnote_tornames[] = {"NO WALLETD", "BOOTSTRAPPING", "READY", "BLOCKED"};
static_assert(countof(parnote_tornames) == PTOR_COUNT);

static i32 parnote_torstate(Str s)
{
    return s=="BOOTSTRAPPING" ? PTOR_BOOTSTRAPPING
         : s=="READY"         ? PTOR_READY
         : s=="BLOCKED"       ? PTOR_BLOCKED
         : -1;
}

// Whether walletd holds an open, unlocked wallet session. Connected but
// not yet saying whether it is locked counts as open: the lock fails
// closed.
static b32 parnote_wd_session(ParnoteWalletd *w)
{
    return w->phase!=PWD_OFF && !(w->lockknown && w->locked);
}

// What Studio tells the engines (wallet.lock, WP5), failing closed:
// engaged whenever walletd is there, which is whenever its socket is on
// disk (sock: live or stale), or a connection to it exists at all, in any
// phase, locked or not; also while a session is open. Disengaged only
// with no socket on disk and no connection. A disconnect, E_CAPACITY or
// the reconnect backoff therefore never lift it while walletd.sock
// exists, and neither does a hidden pane: nothing here looks at panes.
static b32 parnote_lock_want(ParnoteWalletd *w, b32 sock)
{
    return sock || w->ipc!=0 || w->phase!=PWD_OFF || parnote_wd_session(w);
}

// Whether any walletd socket is on disk (anything at a path): the
// default data root's, or a PARNOTE_WALLETD_DATA_DIR's, normalized as the
// guard and the engine normalize it (parnote_walletd_socks). POSIX's
// answer; a function of its own so every platform's tests run it.
static b32 parnote_socks_present(Os *os, Arena scratch, Str home)
{
    Slice<Str> socks = parnote_walletd_socks(os, &scratch, home, 0);
    for (iz i = 0; i < socks.len; i++) {
        if (os_stat(os, scratch, socks[i]).type != STAT_MISSING) {
            return 1;
        }
    }
    return 0;
}

// Whether walletd's named pipe exists, listening or busy
// (os_pipe_exists); an unknown name (no user SID) counts as there: the
// lock fails closed. Windows' answer, tested on every platform too.
static b32 parnote_pipe_present(Os *os, Arena scratch)
{
    Str pipe = os_walletd_pipe(os, &scratch);
    return !pipe.len || os_pipe_exists(os, scratch, pipe);
}

// Whether walletd is there by its endpoint: on POSIX a socket on disk
// (parnote_socks_present), on Windows its named pipe
// (parnote_pipe_present).
static b32 parnote_sockpresent_at(Os *os, Arena scratch, Str home)
{
    #if defined(_WIN32)
    (void)home;
    return parnote_pipe_present(os, scratch);
    #else
    return parnote_socks_present(os, scratch, home);
    #endif
}

static ParnoteSwap *parnote_wd_swap(ParnoteWalletd *w, Str id)
{
    for (i32 i = 0; i < w->nswaps; i++) {
        if (parnote_cstr(w->swaps[i].intent_id) == id) {
            return &w->swaps[i];
        }
    }
    return 0;
}

// A slot for a new intent: the next free, else the oldest's.
static ParnoteSwap *parnote_wd_newswap(ParnoteWalletd *w)
{
    if (w->nswaps == PWD_SWAPS) {
        for (i32 i = 1; i < PWD_SWAPS; i++) {
            w->swaps[i-1] = w->swaps[i];
        }
        w->nswaps--;
        w->current = w->current>0 ? w->current-1 : -1;
    }
    ParnoteSwap *s = &w->swaps[w->nswaps++];
    *s = {};
    return s;
}

static i32 parnote_wd_index(ParnoteWalletd *w, ParnoteSwap *s)
{
    return s ? (i32)(s - w->swaps) : -1;
}

static void parnote_wd_event(ParnoteSwap *s, Str state, Str reason, i64 at, i64 seq, b32 escrow)
{
    if (s->nevents == PWD_EVENTS) {
        for (i32 i = 1; i < PWD_EVENTS; i++) {
            s->events[i-1] = s->events[i];
        }
        s->nevents--;
    }
    ParnoteSwapEvent *e = &s->events[s->nevents++];
    *e = {};
    parnote_copy_cstr(e->state, sizeof(e->state), state);
    parnote_copy_cstr(e->reason, sizeof(e->reason), reason);
    e->at_ms  = at;
    e->seq    = seq;
    e->escrow = escrow;
}

static ParnotePending *parnote_wd_pend(ParnoteWalletd *w)
{
    for (i32 i = 0; i < PWD_PENDING; i++) {
        if (!w->pend[i].id) {
            return &w->pend[i];
        }
    }
    return 0;
}

static ParnotePending parnote_wd_take(ParnoteWalletd *w, i64 id)
{
    ParnotePending r = {};
    for (i32 i = 0; id && i < PWD_PENDING; i++) {
        if (w->pend[i].id == id) {
            r = w->pend[i];
            w->pend[i] = {};
        }
    }
    return r;
}

// 128 random bits as 32 lowercase hex digits, for idem.
static Str parnote_idem(Arena *a, Os *os)
{
    Buf b(a, 32);
    printhex(&b, os_random(os), 16);
    printhex(&b, os_random(os), 16);
    return finish(&b);
}

// Send a request whose params are already written (an object, or empty
// for {}), and remember what it was. Its id, or 0 if it could not go.
static i64 parnote_wd_send(ParnoteWalletd *w, Os *os, Arena scratch, i32 kind,
                           Str method, b32 idem, Str params, Str intent)
{
    ParnotePending *p = parnote_wd_pend(w);
    if (!w->ipc || !p) {
        return 0;
    }
    i64     id = ++w->nextid;
    Buf     b(&scratch, 256 + params.len);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "v");
    putint(&o, 1);
    putkey(&o, "id");
    putint(&o, id);
    putkey(&o, "method");
    putstr(&o, method);
    if (idem) {
        putkey(&o, "idem");
        putstr(&o, parnote_idem(&scratch, os));
    }
    putkey(&o, "params");
    putraw(&o, params.len ? params : Str("{}"));
    putend(&o);
    if (!parnote_ipc_send(w->ipc, finish(&b))) {
        return 0;
    }
    p->id   = id;
    p->kind = kind;
    parnote_copy_cstr(p->intent_id, sizeof(p->intent_id), intent);
    return id;
}

// The connection is up: say hello first.
static void parnote_wd_connected(ParnoteWalletd *w, Os *os, Arena scratch)
{
    w->phase     = PWD_HELLO;
    w->lockknown = 0;
    w->tor       = PTOR_NONE;
    w->torseq    = -1;
    w->err[0]    = 0;
    w->backoff_us = 0;
    w->telemid   = 0;
    w->marketid  = 0;
    w->statusid  = 0;
    w->verifyid  = 0;
    for (i32 i = 0; i < PWD_PENDING; i++) {
        w->pend[i] = {};
    }
    Buf     b(&scratch, 128);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "client");
    putstr(&o, "parnote-studio");
    putkey(&o, "client_version");
    putstr(&o, PROSPERO_VERSION);
    putkey(&o, "proto");
    putarray(&o);
    putint(&o, 1);
    putend(&o);
    putend(&o);
    parnote_wd_send(w, os, scratch, PREQ_HELLO, "hello", 0, finish(&b), {});
}

// The connection ended (or never was): everything walletd said about
// its live state is void, and the pill says NO WALLETD.
static void parnote_wd_ended(ParnoteWalletd *w, Str why)
{
    if (w->ipc) {
        parnote_ipc_close(w->ipc);
        w->ipc = 0;
    }
    w->phase     = PWD_OFF;
    w->lockknown = 0;
    w->locked    = 0;
    w->tor       = PTOR_NONE;
    w->torseq    = -1;
    w->prepid    = 0;
    w->receiptid = 0;
    w->invgot    = 0;
    w->telemid   = 0;
    w->marketid  = 0;
    w->statusid  = 0;
    w->verifyid  = 0;
    if (w->verdict == PVER_PENDING) {
        w->verdict = PVER_NONE;
    }
    w->bal = {};
    parnote_telemetry_reset(&w->telem);
    for (i32 i = 0; i < PWD_PENDING; i++) {
        w->pend[i] = {};
    }
    parnote_copy_cstr(w->err, sizeof(w->err), why);
}

static Str parnote_endwhy(u8 reason)
{
    switch (reason) {
    case PIPC_END_EOF:       return "walletd closed the connection";
    case PIPC_END_EMPTY:     return "walletd sent an empty frame";
    case PIPC_END_OVERSIZED: return "walletd sent a frame over 64 KiB";
    }
    return "reading from walletd failed";
}

static void parnote_wd_net(ParnoteWalletd *w, Json *n)
{
    i32 st  = parnote_torstate(jsonstr(jsonget(n, "tor")));
    i64 seq = jsonint(jsonget(n, "seq"), -1);
    if (st<0 || seq<0 || seq<w->torseq) {
        return;  // malformed, or older than what the pill shows
    }
    w->tor         = st;
    w->torseq      = seq;
    w->torsince_ms = jsonint(jsonget(n, "since_ms"), 0);
    parnote_copy_cstr(w->torreason, sizeof(w->torreason), jsonstr(jsonget(n, "reason")));
    parnote_copy_cstr(w->tortransport, sizeof(w->tortransport),
                      jsonstr(jsonget(n, "transport")));
    parnote_copy_cstr(w->tormode, sizeof(w->tormode), jsonstr(jsonget(n, "mode")));
}

// Check what walletd returned for an intent (swap.prepare's ok, or
// swap.status's) independently: the summary's canonical form hashes to
// the digest walletd sent, the code is that digest's, the summary names
// this intent, and, for a prepare, it echoes every field Studio asked
// for. A swap walletd resumed from its WAL after a restart (swap.status,
// state confirmed, reason resumed_from_wal) may come without a code: it
// is past confirmation, and Studio shows the code of its own digest, so
// a resumed swap is never hidden. Fills out on success; on failure says
// why, and out is not to be shown.
static b32 parnote_wd_check(Arena scratch, Json *ok, ParnotePrepareReq *req,
                            ParnoteSwap *out, char *why, iz whycap)
{
    Str  id      = jsonstr(jsonget(ok, "intent_id"));
    Json *summary = jsonget(ok, "summary");
    Str  digest  = jsonstr(jsonget(ok, "summary_digest"));
    Str  code    = jsonstr(jsonget(ok, "confirm_code"));
    if (!parnote_ishex(id, 32)) {
        parnote_seterr(why, whycap, "no valid intent_id");
        return 0;
    } else if (summary->type != JSON_OBJECT) {
        parnote_seterr(why, whycap, "no summary object");
        return 0;
    } else if (!parnote_ishex(digest, 64)) {
        parnote_seterr(why, whycap, "no valid summary_digest");
        return 0;
    }
    Arena a   = scratch;
    Str   jcs = {};
    if (!parnote_jcs(&a, summary, &jcs)) {
        parnote_seterr(why, whycap, "the summary has no canonical form");
        return 0;
    } else if (jcs.len >= PWD_JCS) {
        parnote_seterr(why, whycap, "the summary is too large to check");
        return 0;
    }
    Str  mine = parnote_summary_digest(&a, jcs);
    char mycode[7];
    b32  resumed = !req && jsonstr(jsonget(ok, "state")) == "confirmed" &&
                   jsonstr(jsonget(ok, "reason")) == "resumed_from_wal";
    b32  nocode  = jsonget(ok, "confirm_code")->type != JSON_STRING;
    if (!(mine == digest)) {
        parnote_seterr(why, whycap, "Studio's summary digest disagrees with walletd's");
        return 0;
    } else if (!parnote_confirm_code(mine, mycode) ||
               (!(parnote_cstr(mycode) == code) && !(resumed && nocode))) {
        parnote_seterr(why, whycap, "Studio's confirm code disagrees with walletd's");
        return 0;
    } else if (!(jsonstr(jsonget(summary, "intent_id")) == id)) {
        parnote_seterr(why, whycap, "the summary names another intent");
        return 0;
    }
    if (req) {
        struct { char const *key; Str want; } echo[] = {
            {"pair",      parnote_cstr(req->pair)},
            {"direction", parnote_cstr(req->direction)},
            {"amount_in", parnote_cstr(req->amount_in)},
            {"min_out",   parnote_cstr(req->min_out)},
            {"maker_id",  parnote_cstr(req->maker_id)},
            {"quote_id",  parnote_cstr(req->quote_id)},
        };
        for (iz i = 0; i < countof(echo); i++) {
            Json *v = jsonget(summary, parnote_cstr(echo[i].key));
            if (v->type!=JSON_STRING || !(v->str == echo[i].want)) {
                parnote_seterr(why, whycap, concat(&a, concat(&a, "the summary's ",
                               parnote_cstr(echo[i].key)), " is not what Studio asked for"));
                return 0;
            }
        }
        if (jsonint(jsonget(summary, "max_slippage_bps"), -1) != req->max_slippage_bps) {
            parnote_seterr(why, whycap,
                           "the summary's max_slippage_bps is not what Studio asked for");
            return 0;
        }
    }
    parnote_copy_cstr(out->intent_id, sizeof(out->intent_id), id);
    parnote_copy_cstr(out->digest, sizeof(out->digest), digest);
    parnote_copy_cstr(out->code, sizeof(out->code), parnote_cstr(mycode));
    copybytes(out->jcs, jcs.data, jcs.len);
    out->jcs[jcs.len] = 0;
    out->jcslen     = jcs.len;
    out->created_ms = jsonint(jsonget(summary, "created_at_ms"), 0);
    out->expires_ms = jsonint(jsonget(ok, "expires_at_ms"),
                              jsonint(jsonget(summary, "expires_at_ms"), 0));
    Str state = jsonstr(jsonget(ok, "state"));
    parnote_copy_cstr(out->state, sizeof(out->state), state.len ? state : Str("prepared"));
    parnote_copy_cstr(out->reason, sizeof(out->reason), jsonstr(jsonget(ok, "reason")));
    return 1;
}

// The countdown's end on Studio's clock: walletd's remaining lifetime as
// its own clock gives it, so neither clock's offset matters.
static void parnote_wd_deadline(ParnoteSwap *s, i64 now_us)
{
    i64 ttl = s->expires_ms - s->created_ms;
    s->deadline_us = ttl>0 && ttl<=600000 ? now_us + ttl*1000 : 0;
}

// An err object as one line: its code, then its detail's reason, field
// and limit where it has them.
static Str parnote_errline(Arena *a, Json *err)
{
    Json *d = jsonget(err, "detail");
    Buf   b(a, 160);
    Str   code = jsonstr(jsonget(err, "code"));
    print(&b, code.len ? code : Str("E_UNKNOWN"));
    Str keys[] = {"reason", "field", "limit", "tor", "quoted_out", "node"};
    for (iz i = 0; i < countof(keys); i++) {
        Json *v = jsonget(d, keys[i]);
        if (v->type == JSON_STRING) {
            print(&b, " ");
            print(&b, keys[i]);
            print(&b, "=");
            print(&b, v->str);
        } else if (v->type == JSON_NUMBER) {
            print(&b, " ");
            print(&b, keys[i]);
            print(&b, "=");
            print(&b, v->raw);
        }
    }
    return finish(&b);
}

static void parnote_wd_swapstatus(ParnoteWalletd *w, Os *os, Arena scratch, Str id)
{
    Buf     b(&scratch, 64);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "intent_id");
    putstr(&o, id);
    putend(&o);
    parnote_wd_send(w, os, scratch, PREQ_SWAPSTATUS, "swap.status", 0, finish(&b), id);
}

// A swap.status escrow object: kept raw for the Inspector, and each new
// escrow state on the timeline.
static void parnote_wd_escrow(ParnoteSwap *s, Json *escrow)
{
    if (escrow->type != JSON_OBJECT) {
        return;
    }
    Str raw = escrow->raw;
    if (raw.len < PWD_ESCROW) {
        copybytes(s->escrow, raw.data, raw.len);
        s->escrow[raw.len] = 0;
        s->escrowlen = raw.len;
    }
    Str st = jsonstr(jsonget(escrow, "state"));
    if (!st.len) {
        return;
    }
    for (i32 i = s->nevents-1; i >= 0; i--) {
        if (s->events[i].escrow) {
            if (parnote_cstr(s->events[i].state) == st) {
                return;  // no change
            }
            break;
        }
    }
    parnote_wd_event(s, st, jsonstr(jsonget(escrow, "reason")),
                     jsonint(jsonget(escrow, "at_ms"), 0), -1, 1);
}

// receipt.verify's answer as the Inspector's badge: VALID only for a
// valid signature by this walletd's own device key. Says why otherwise.
static i32 parnote_verdict(Json *ok, char *why, iz cap)
{
    b32 valid = jsonbool(jsonget(ok, "valid"), 0);
    b32 match = jsonbool(jsonget(ok, "device_key_match"), 0);
    if (valid && match) {
        parnote_copy_cstr(why, cap, "signed by this walletd's device key");
        return PVER_VALID;
    }
    Str e = jsonstr(jsonget(ok, "error"));
    parnote_copy_cstr(why, cap, e.len ? e : valid ? Str("signed by another device key")
                                                  : Str("not valid"));
    return PVER_INVALID;
}

// receipt.verify of the receipt fetched: the envelope exactly as
// receipt.get returned it, pinned to hello's device key when there is
// one. parnote_wd_verify returns whether it went.
static Str parnote_verify_params(Arena *a, ParnoteWalletd *w)
{
    Str     env = Str(w->receipt, w->receiptlen);
    Buf     b(a, 128 + env.len);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "receipt");
    putraw(&o, env);
    if (parnote_ishex(parnote_cstr(w->device_pubkey), 64)) {
        putkey(&o, "pubkey");
        putstr(&o, parnote_cstr(w->device_pubkey));
    }
    putend(&o);
    return finish(&b);
}

static b32 parnote_wd_verify(ParnoteWalletd *w, Os *os, Arena scratch)
{
    if (w->phase!=PWD_READY || w->verifyid || !w->receiptlen || !w->receipt) {
        return 0;
    }
    Str params = parnote_verify_params(&scratch, w);
    i64 id = parnote_wd_send(w, os, scratch, PREQ_VERIFY, "receipt.verify", 0, params,
                             parnote_cstr(w->receiptfor));
    w->verifyid = id;
    if (id) {
        w->verdict = PVER_PENDING;
    }
    return id != 0;
}

// One frame from walletd, on the GUI thread. Returns whether anything a
// pane shows changed.
static b32 parnote_wd_frame(ParnoteWalletd *w, Os *os, Arena scratch, Str frame, i64 now_us)
{
    JsonDoc d = jsonparse(&scratch, frame);
    if (!d.ok || d.root->type!=JSON_OBJECT || jsonint(jsonget(d.root, "v"), 0)!=1) {
        return 0;  // nothing walletd sends; its contract is strict
    }
    Json *root = d.root;
    Str   ev   = jsonstr(jsonget(root, "event"));
    if (ev.len) {
        Json *p = jsonget(root, "params");
        if (ev == "net.state") {
            parnote_wd_net(w, p);
            return 1;
        } else if (ev == "swap.state") {
            Str          id  = jsonstr(jsonget(p, "intent_id"));
            Str          st  = jsonstr(jsonget(p, "state"));
            i64          seq = jsonint(jsonget(p, "seq"), -1);
            ParnoteSwap *s   = parnote_wd_swap(w, id);
            if (!s) {
                if (parnote_ishex(id, 32)) {
                    parnote_wd_swapstatus(w, os, scratch, id);  // learn its summary
                }
                return 0;
            } else if (seq>=0 && seq<=s->lastseq) {
                return 0;  // a repeat (a transition that raced subscribe)
            }
            s->lastseq = seq;
            b32 moved = !(parnote_cstr(s->state) == st);
            parnote_copy_cstr(s->state, sizeof(s->state), st);
            parnote_copy_cstr(s->reason, sizeof(s->reason), jsonstr(jsonget(p, "reason")));
            if (moved) {
                // An executor push repeats the intent's state (confirmed)
                // with its escrow: one timeline entry per intent state
                parnote_wd_event(s, st, jsonstr(jsonget(p, "reason")),
                                 jsonint(jsonget(p, "at_ms"), 0), seq, 0);
            }
            Json *escrow = jsonget(p, "escrow");
            if (escrow->type == JSON_OBJECT) {
                parnote_wd_escrow(s, escrow);  // the escrow carried by the push
            } else {
                parnote_wd_swapstatus(w, os, scratch, id);  // its escrow, as it now is
            }
            return 1;
        }
        return 0;
    }

    i64            id  = jsonint(jsonget(root, "id"), 0);
    ParnotePending req = parnote_wd_take(w, id);
    Json          *ok  = jsonget(root, "ok");
    Json          *err = jsonget(root, "err");
    b32            yes = ok->type == JSON_OBJECT;
    switch (req.kind) {
    case PREQ_NONE:
        if (!id && err->type==JSON_OBJECT) {
            // A connection-level error (E_FRAME, E_CAPACITY): walletd
            // closes next, and says why here
            parnote_copy_cstr(w->err, sizeof(w->err), parnote_errline(&scratch, err));
            return 1;
        }
        return 0;

    case PREQ_HELLO:
        if (!yes) {
            parnote_copy_cstr(w->err, sizeof(w->err), parnote_errline(&scratch, err));
            return 1;
        }
        parnote_copy_cstr(w->version, sizeof(w->version), jsonstr(jsonget(ok, "walletd_version")));
        parnote_copy_cstr(w->network, sizeof(w->network), jsonstr(jsonget(ok, "network")));
        parnote_copy_cstr(w->confirmer, sizeof(w->confirmer), jsonstr(jsonget(ok, "confirmer")));
        parnote_copy_cstr(w->device_pubkey, sizeof(w->device_pubkey),
                          jsonstr(jsonget(ok, "device_pubkey")));
        w->intent_ttl_ms = jsonint(jsonget(ok, "intent_ttl_ms"), 0);
        w->locked        = jsonbool(jsonget(ok, "locked"), 1);
        w->lockknown     = jsonget(ok, "locked")->type == JSON_BOOL;
        w->phase         = PWD_SUBSCRIBE;
        parnote_wd_send(w, os, scratch, PREQ_SUBSCRIBE, "subscribe", 0, {}, {});
        return 1;

    case PREQ_SUBSCRIBE:
        if (!yes) {
            parnote_copy_cstr(w->err, sizeof(w->err), parnote_errline(&scratch, err));
            return 1;
        }
        // The net.state stream's first value: Tor as it is now
        parnote_wd_net(w, jsonget(ok, "net"));
        w->phase    = PWD_READY;
        w->statusid = parnote_wd_send(w, os, scratch, PREQ_STATUS, "status", 0, {}, {});
        return 1;

    case PREQ_STATUS:
        if (id == w->statusid) {
            w->statusid = 0;
        }
        if (!yes) {
            return 0;
        }
        parnote_parse_balances(jsonget(ok, "balances"), &w->bal);
        if (jsonget(ok, "locked")->type == JSON_BOOL) {
            w->locked    = ok->type==JSON_OBJECT && jsonbool(jsonget(ok, "locked"), 1);
            w->lockknown = 1;
        }
        for (Json *s = jsonget(ok, "active_swaps")->child; s; s = s->next) {
            Str sid = jsonstr(jsonget(s, "intent_id"));
            if (parnote_ishex(sid, 32) && !parnote_wd_swap(w, sid)) {
                parnote_wd_swapstatus(w, os, scratch, sid);
            }
        }
        return 1;

    case PREQ_PREPARE: {
        if (id != w->prepid) {
            return 0;
        }
        w->prepid = 0;
        if (!yes) {
            parnote_copy_cstr(w->prepcode, sizeof(w->prepcode), jsonstr(jsonget(err, "code")));
            parnote_copy_cstr(w->preperr, sizeof(w->preperr), parnote_errline(&scratch, err));
            return 1;
        }
        ParnoteSwap s = {};
        char        why[160];
        if (!parnote_wd_check(scratch, ok, &w->prepreq, &s, why, sizeof(why))) {
            // Never shown: cancel what walletd holds, and say why
            parnote_copy_cstr(w->prepcode, sizeof(w->prepcode), "STUDIO_REFUSED");
            parnote_copy_cstr(w->preperr, sizeof(w->preperr),
                              concat(&scratch, "Refused, not shown: ", parnote_cstr(why)));
            Str sid = jsonstr(jsonget(ok, "intent_id"));
            if (parnote_ishex(sid, 32)) {
                Buf     b(&scratch, 64);
                JsonOut o = {&b};
                putobject(&o);
                putkey(&o, "intent_id");
                putstr(&o, sid);
                putend(&o);
                parnote_wd_send(w, os, scratch, PREQ_CANCEL, "swap.cancel", 1, finish(&b), sid);
            }
            return 1;
        }
        ParnoteSwap *slot = parnote_wd_swap(w, parnote_cstr(s.intent_id));
        slot = slot ? slot : parnote_wd_newswap(w);
        *slot = s;
        parnote_wd_deadline(slot, now_us);
        parnote_wd_event(slot, "prepared", {}, slot->created_ms, -1, 0);
        w->current     = parnote_wd_index(w, slot);
        w->preperr[0]  = 0;
        w->prepcode[0] = 0;
        return 1;
    }

    case PREQ_CANCEL: {
        ParnoteSwap *s = parnote_wd_swap(w, parnote_cstr(req.intent_id));
        if (!yes) {
            if (s) {
                parnote_copy_cstr(w->preperr, sizeof(w->preperr), parnote_errline(&scratch, err));
            }
            return 1;
        }
        if (s) {
            parnote_copy_cstr(s->state, sizeof(s->state), "cancelled");
        }
        return 1;
    }

    case PREQ_SWAPSTATUS: {
        if (!yes) {
            return 0;
        }
        ParnoteSwap *s = parnote_wd_swap(w, parnote_cstr(req.intent_id));
        if (!s) {
            // An intent learned from status or a push: shown only once
            // its summary checks out like a prepared one's
            ParnoteSwap fresh = {};
            char        why[160];
            if (!parnote_wd_check(scratch, ok, 0, &fresh, why, sizeof(why))) {
                return 0;
            }
            s  = parnote_wd_newswap(w);
            *s = fresh;
            parnote_wd_deadline(s, now_us);
            b32 resumed = parnote_cstr(fresh.reason) == "resumed_from_wal";
            parnote_wd_event(s, resumed ? Str("resumed") : Str("prepared"),
                             resumed ? Str("resumed_from_wal") : Str{}, s->created_ms, -1, 0);
        }
        Str st = jsonstr(jsonget(ok, "state"));
        if (st.len) {
            parnote_copy_cstr(s->state, sizeof(s->state), st);
            parnote_copy_cstr(s->reason, sizeof(s->reason), jsonstr(jsonget(ok, "reason")));
        }
        parnote_wd_escrow(s, jsonget(ok, "escrow"));
        return 1;
    }

    case PREQ_INVENTORY:
        if (!yes) {
            return 0;
        }
        w->invgot     = 1;
        w->invenabled = jsonbool(jsonget(ok, "enabled"), 0);
        parnote_copy_cstr(w->invreason, sizeof(w->invreason), jsonstr(jsonget(ok, "reason")));
        return 1;

    case PREQ_RECEIPT:
        if (id != w->receiptid) {
            return 0;
        }
        w->receiptid = 0;
        if (!yes) {
            parnote_copy_cstr(w->receipterr, sizeof(w->receipterr),
                              parnote_errline(&scratch, err));
            w->receiptlen = 0;
            return 1;
        }
        if (w->receipt && ok->raw.len <= w->receiptcap) {
            copybytes(w->receipt, ok->raw.data, ok->raw.len);
            w->receiptlen    = ok->raw.len;
            w->receipterr[0] = 0;
            parnote_copy_cstr(w->receiptfor, sizeof(w->receiptfor), req.intent_id);
            w->verdict      = PVER_NONE;
            w->verifywhy[0] = 0;
            parnote_wd_verify(w, os, scratch);  // checked at once, by walletd
        } else {
            parnote_copy_cstr(w->receipterr, sizeof(w->receipterr), "the receipt is too large");
        }
        return 1;

    case PREQ_TELEMETRY:
        if (id != w->telemid) {
            return 0;
        }
        w->telemid = 0;
        if (yes) {
            parnote_parse_telemetry(ok, &w->telem, now_us);
        } else {
            parnote_telemetry_fail(&w->telem, err, parnote_errline(&scratch, err));
        }
        return 1;

    case PREQ_MARKET: {
        if (id != w->marketid) {
            return 0;
        }
        w->marketid = 0;
        if (!w->market_t0_us) {
            w->market_t0_us = now_us;
        }
        f64 sec = (f64)(now_us - w->market_t0_us) / 1000000.0;
        if (yes) {
            parnote_apply_market(scratch, ok, &w->maker, sec);
        } else {
            w->maker.ok = 0;
            parnote_copy_cstr(w->maker.err, sizeof(w->maker.err), parnote_errline(&scratch, err));
        }
        return 1;
    }

    case PREQ_VERIFY:
        if (id != w->verifyid) {
            return 0;
        }
        w->verifyid = 0;
        if (!yes) {
            w->verdict = PVER_INVALID;
            parnote_copy_cstr(w->verifywhy, sizeof(w->verifywhy), parnote_errline(&scratch, err));
            return 1;
        }
        w->verdict = parnote_verdict(ok, w->verifywhy, sizeof(w->verifywhy));
        return 1;
    }
    return 0;
}

// One end record: the connection is gone.
static void parnote_wd_end(ParnoteWalletd *w, Str data)
{
    parnote_wd_ended(w, parnote_endwhy(data.len ? data.data[0] : 0));
}

// Why a prepare cannot go, else empty. Checked before anything is sent.
static Str parnote_wd_prepwhy(ParnoteWalletd *w, ParnotePrepareReq *r)
{
    if (w->phase != PWD_READY) {
        return "walletd is not connected";
    } else if (w->lockknown && w->locked) {
        return "walletd's wallet is locked: unlock it where walletd runs";
    } else if (w->tor != PTOR_READY) {
        return "Tor (arti) is not READY: walletd sends nothing until it is";
    } else if (w->prepid) {
        return "a prepare is already on its way";
    } else if (!parnote_isdec(parnote_cstr(r->amount_in)) || parnote_cstr(r->amount_in) == Str("0")) {
        return "enter a positive amount";
    } else if (!parnote_isdec(parnote_cstr(r->min_out)) || parnote_cstr(r->min_out) == Str("0")) {
        return "no minimum output: wait for an indicative quote, or enter one";
    } else if (r->max_slippage_bps<0 || r->max_slippage_bps>10000) {
        return "the slippage bound is out of range";
    } else if (!parnote_isbase58(parnote_cstr(r->maker_id))) {
        return "no maker key yet: wait for the maker announcement";
    } else if (!parnote_ishex(parnote_cstr(r->quote_id), 32)) {
        return "no quote shown yet";
    }
    return {};
}

static b32 parnote_wd_prepare(ParnoteWalletd *w, Os *os, Arena scratch, ParnotePrepareReq *r)
{
    if (parnote_wd_prepwhy(w, r).len) {
        return 0;
    }
    Buf     b(&scratch, 512);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "pair");
    putstr(&o, parnote_cstr(r->pair));
    putkey(&o, "direction");
    putstr(&o, parnote_cstr(r->direction));
    putkey(&o, "amount_in");
    putstr(&o, parnote_cstr(r->amount_in));
    putkey(&o, "min_out");
    putstr(&o, parnote_cstr(r->min_out));
    putkey(&o, "max_slippage_bps");
    putint(&o, r->max_slippage_bps);
    putkey(&o, "maker_id");
    putstr(&o, parnote_cstr(r->maker_id));
    putkey(&o, "quote_id");
    putstr(&o, parnote_cstr(r->quote_id));
    putend(&o);
    i64 id = parnote_wd_send(w, os, scratch, PREQ_PREPARE, "swap.prepare", 1, finish(&b), {});
    if (!id) {
        return 0;
    }
    w->prepid      = id;
    w->prepreq     = *r;
    w->preperr[0]  = 0;
    w->prepcode[0] = 0;
    return 1;
}

static b32 parnote_wd_cancel(ParnoteWalletd *w, Os *os, Arena scratch, Str intent)
{
    if (w->phase!=PWD_READY || !parnote_ishex(intent, 32)) {
        return 0;
    }
    Buf     b(&scratch, 64);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "intent_id");
    putstr(&o, intent);
    putend(&o);
    return parnote_wd_send(w, os, scratch, PREQ_CANCEL, "swap.cancel", 1, finish(&b), intent) != 0;
}

static b32 parnote_wd_inventory(ParnoteWalletd *w, Os *os, Arena scratch)
{
    if (w->phase != PWD_READY) {
        return 0;
    }
    return parnote_wd_send(w, os, scratch, PREQ_INVENTORY, "maker.inventory", 0, {}, {}) != 0;
}

// telemetry.nodes: one in flight at most.
static b32 parnote_wd_telemetry(ParnoteWalletd *w, Os *os, Arena scratch)
{
    if (w->phase!=PWD_READY || w->telemid) {
        return 0;
    }
    w->telemid = parnote_wd_send(w, os, scratch, PREQ_TELEMETRY, "telemetry.nodes", 0, {}, {});
    return w->telemid != 0;
}

// maker.market for one served asset (zephyr:ZPH and so on), from
// walletd's default maker: one in flight at most.
static b32 parnote_wd_market(ParnoteWalletd *w, Os *os, Arena scratch, Str asset)
{
    if (w->phase!=PWD_READY || w->marketid || !asset.len) {
        return 0;
    }
    Buf     b(&scratch, 64);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "asset");
    putstr(&o, asset);
    putend(&o);
    w->marketid = parnote_wd_send(w, os, scratch, PREQ_MARKET, "maker.market", 0, finish(&b), {});
    return w->marketid != 0;
}

// status again, for its balances: one in flight at most.
static b32 parnote_wd_status(ParnoteWalletd *w, Os *os, Arena scratch)
{
    if (w->phase!=PWD_READY || w->statusid) {
        return 0;
    }
    w->statusid = parnote_wd_send(w, os, scratch, PREQ_STATUS, "status", 0, {}, {});
    return w->statusid != 0;
}

static b32 parnote_wd_receipt(ParnoteWalletd *w, Os *os, Arena scratch, Str swapid)
{
    if (w->phase!=PWD_READY || w->receiptid || !swapid.len || swapid.len>128) {
        return 0;
    }
    Buf     b(&scratch, 160);
    JsonOut o = {&b};
    putobject(&o);
    putkey(&o, "swap_id");
    putstr(&o, swapid);
    putend(&o);
    i64 id = parnote_wd_send(w, os, scratch, PREQ_RECEIPT, "receipt.get", 0, finish(&b), swapid);
    w->receiptid = id;
    if (id) {
        w->receipterr[0] = 0;
        w->verdict       = PVER_NONE;
        w->verifywhy[0]  = 0;
    }
    return id != 0;
}

// Studio's view id of the indicative quote it showed, sent as quote_id:
// walletd fetches its own firm quote over Tor and keeps this beside it,
// so the summary binds what the user saw to what walletd checked.
static Str parnote_viewid(Arena *a, ParnotePrepareReq *r, Str rates)
{
    u8     zero = 0;
    Sha256 h    = sha256init();
    sha256put(&h, Str("parnote-studio-quote-view-v1"));
    sha256put(&h, Str(&zero, 1));
    Str parts[] = {parnote_cstr(r->pair), parnote_cstr(r->direction),
                   parnote_cstr(r->amount_in), parnote_cstr(r->maker_id), rates};
    for (iz i = 0; i < countof(parts); i++) {
        sha256put(&h, parts[i]);
        sha256put(&h, Str("\n"));
    }
    return takehead(sha256hex(a, h), 32);
}
