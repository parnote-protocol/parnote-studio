// Parnote Studio unit tests: JSON telemetry/quote parsing, swap preview,
// pane/view table consistency, Tier-3 guard denies, env stripping, the
// default-disabled desktop lock, and the walletd client (parnote_ipc.cpp):
// framing, JCS and the summary digest against walletd's own vectors, the
// summary check, the runtime wallet lock (wallet.lock), and the socket
// transport against a fake walletd on a real Unix socket.

#if !defined(_WIN32)
// A fake walletd: one connection on a real Unix socket, driven by a
// script on a thread of its own. It never touches the client's mailbox;
// the test thread pumps the client, or waits for its reader thread to be
// done, before it takes records.
enum : i32 {
    FAKEWD_FLOW,     // hello, subscribe, status, prepares, then oversized
    FAKEWD_BURST,    // frames back to back, the largest allowed, then EOF
    FAKEWD_HOLD,     // says nothing until the client hangs up
    FAKEWD_EMPTY,    // a zero-length frame
};

struct FakeWd {
    Arena mem;        // the script's own, carved before its thread starts
    i32  lfd;
    i32  script;
    char fail[256];   // the first thing the script found wrong
    char seen[1024];  // the methods it read, space separated
};

static b32 fakewd_readall(i32 fd, u8 *p, iz n)
{
    while (n > 0) {
        ssize_t r = read(fd, p, (size_t)n);
        if (r <= 0) {
            if (r<0 && errno==EINTR) {
                continue;
            }
            return 0;
        }
        p += r;
        n -= r;
    }
    return 1;
}

static b32 fakewd_writeall(i32 fd, u8 const *p, iz n)
{
    while (n > 0) {
        ssize_t r = write(fd, p, (size_t)n);
        if (r <= 0) {
            if (r<0 && errno==EINTR) {
                continue;
            }
            return 0;
        }
        p += r;
        n -= r;
    }
    return 1;
}

static b32 fakewd_send(i32 fd, Str json)
{
    u8 h[4] = {(u8)(json.len>>24), (u8)(json.len>>16), (u8)(json.len>>8), (u8)json.len};
    return fakewd_writeall(fd, h, 4) && fakewd_writeall(fd, json.data, json.len);
}

// The next request's text, in buf, or a null string at EOF.
static Str fakewd_recv(i32 fd, u8 *buf, iz cap)
{
    u8 h[4];
    if (!fakewd_readall(fd, h, 4)) {
        return {};
    }
    iz n = (iz)((u32)h[0]<<24 | (u32)h[1]<<16 | (u32)h[2]<<8 | (u32)h[3]);
    if (n<1 || n>cap || !fakewd_readall(fd, buf, n)) {
        return {};
    }
    return {buf, n};
}

static void fakewd_fail(FakeWd *f, Str why)
{
    if (!f->fail[0]) {
        parnote_copy_cstr(f->fail, sizeof(f->fail), why);
    }
}

// Read a request, check its envelope and method, and note it.
static Json *fakewd_expect(FakeWd *f, Arena *a, i32 fd, u8 *buf, iz cap, Str method)
{
    Str     req = fakewd_recv(fd, buf, cap);
    JsonDoc d   = jsonparse(a, clone(a, req));
    if (!req.len || !d.ok) {
        fakewd_fail(f, concat(a, "no request, wanted ", method));
        return (Json *)&jsonmissing;
    }
    Str got = jsonstr(jsonget(d.root, "method"));
    iz  at  = (iz)__builtin_strlen(f->seen);
    parnote_copy_cstr(f->seen+at, (iz)sizeof(f->seen)-at, concat(a, got, " "));
    if (!(got == method) || jsonint(jsonget(d.root, "v"), 0)!=1 ||
            jsonint(jsonget(d.root, "id"), 0)<1) {
        fakewd_fail(f, concat(a, "bad envelope for ", method));
    }
    b32 wantidem = method=="swap.prepare" || method=="swap.cancel";
    Str idem     = jsonstr(jsonget(d.root, "idem"));
    if (wantidem != (idem.len != 0) || (idem.len && !parnote_ishex(idem, 32))) {
        fakewd_fail(f, concat(a, "bad idem on ", method));
    }
    return d.root;
}

static Str fakewd_ok(Arena *a, Json *req, Str ok)
{
    Buf b(a, 256 + ok.len);
    print(&b, "{\"v\":1,\"id\":");
    print(&b, jsonint(jsonget(req, "id"), 0));
    print(&b, ",\"ok\":");
    print(&b, ok);
    print(&b, "}");
    return finish(&b);
}

// swap.prepare's ok for a request, digest and code honest, or the digest
// flipped in its last digit (bad).
static Str fakewd_prepared(Arena *a, Json *req, Str intent, b32 bad)
{
    Json *p = jsonget(req, "params");
    Buf   b(a, 1024);
    print(&b, "{\"intent_id\":\"");
    print(&b, intent);
    print(&b, "\",\"network\":\"devnet\",\"pair\":");
    print(&b, jsonget(p, "pair")->raw);
    print(&b, ",\"direction\":");
    print(&b, jsonget(p, "direction")->raw);
    print(&b, ",\"amount_in\":");
    print(&b, jsonget(p, "amount_in")->raw);
    print(&b, ",\"min_out\":");
    print(&b, jsonget(p, "min_out")->raw);
    print(&b, ",\"quoted_out\":\"49786400422025\",\"max_slippage_bps\":");
    print(&b, jsonget(p, "max_slippage_bps")->raw);
    print(&b, ",\"maker_id\":");
    print(&b, jsonget(p, "maker_id")->raw);
    print(&b, ",\"quote_id\":");
    print(&b, jsonget(p, "quote_id")->raw);
    print(&b, ",\"deployer_fee_bps\":50,\"deployer_fee_lamports\":\"5000000\","
              "\"claim_stipend_lamports\":\"5000000\",\"taker_role\":\"alice\","
              "\"taker_sol_debit_lamports\":\"1010000000\",\"taker_sol_credit_lamports\":\"0\","
              "\"node_a\":{\"height\":1200,\"top_hash\":\"07\"},"
              "\"created_at_ms\":1796350000000,\"expires_at_ms\":1796350120000}");
    Str     summary = finish(&b);
    JsonDoc d       = jsonparse(a, summary);
    Str     jcs     = {};
    parnote_jcs(a, d.root, &jcs);
    Str  digest = parnote_summary_digest(a, jcs);
    char code[7];
    parnote_confirm_code(digest, code);
    if (bad) {
        digest = clone(a, digest);
        digest.data[63] = digest.data[63]=='0' ? '1' : '0';
    }
    Buf o(a, 2048);
    print(&o, "{\"intent_id\":\"");
    print(&o, intent);
    print(&o, "\",\"state\":\"prepared\",\"summary\":");
    print(&o, summary);
    print(&o, ",\"summary_digest\":\"");
    print(&o, digest);
    print(&o, "\",\"confirm_code\":\"");
    print(&o, parnote_cstr(code));
    print(&o, "\",\"expires_at_ms\":1796350120000,\"confirm_via\":\"hook\"}");
    return fakewd_ok(a, req, finish(&o));
}

static void *fakewd_main(void *arg)
{
    FakeWd *f   = (FakeWd *)arg;
    i32     fd  = accept(f->lfd, 0, 0);
    Arena   a   = f->mem;
    iz      cap = 1<<17;
    u8     *buf = alloc<u8>(&a, cap);
    if (fd < 0) {
        fakewd_fail(f, "accept failed");
        return 0;
    }
    switch (f->script) {
    case FAKEWD_FLOW: {
        Json *r = fakewd_expect(f, &a, fd, buf, cap, "hello");
        if (!(jsonstr(jsonget(jsonget(r, "params"), "client")) == "parnote-studio")) {
            fakewd_fail(f, "hello without client");
        }
        fakewd_send(fd, fakewd_ok(&a, r, "{\"walletd_version\":\"0.1.0\",\"proto\":1,"
                    "\"network\":\"devnet\",\"locked\":false,\"confirmer\":\"hook\","
                    "\"intent_ttl_ms\":120000,\"device_pubkey\":null}"));
        r = fakewd_expect(f, &a, fd, buf, cap, "subscribe");
        fakewd_send(fd, fakewd_ok(&a, r, "{\"subscribed\":true,\"events\":[\"swap.state\","
                    "\"net.state\"],\"net\":{\"tor\":\"BOOTSTRAPPING\",\"seq\":0,"
                    "\"since_ms\":1,\"reason\":\"starting\",\"transport\":\"arti\","
                    "\"mode\":\"strict_fail_closed\"}}"));
        fakewd_send(fd, "{\"v\":1,\"event\":\"net.state\",\"params\":{\"tor\":\"READY\","
                    "\"seq\":1,\"since_ms\":2,\"reason\":\"bootstrapped\",\"transport\":\"arti\","
                    "\"mode\":\"strict_fail_closed\"}}");
        r = fakewd_expect(f, &a, fd, buf, cap, "status");
        fakewd_send(fd, fakewd_ok(&a, r, "{\"locked\":false,\"network\":\"devnet\","
                    "\"tor\":\"READY\",\"balances\":null,\"active_swaps\":[]}"));
        // An honest prepare, then its confirmation pushed (twice, as a
        // transition racing subscribe may come)
        r = fakewd_expect(f, &a, fd, buf, cap, "swap.prepare");
        Str good = "11111111111111111111111111111111";
        fakewd_send(fd, fakewd_prepared(&a, r, good, 0));
        Str push = "{\"v\":1,\"event\":\"swap.state\",\"params\":{\"intent_id\":"
                   "\"11111111111111111111111111111111\",\"state\":\"confirmed\",\"reason\":"
                   "\"\",\"summary_digest\":\"x\",\"at_ms\":1796350005000,\"seq\":1}}";
        fakewd_send(fd, push);
        fakewd_send(fd, push);
        r = fakewd_expect(f, &a, fd, buf, cap, "swap.status");
        fakewd_send(fd, fakewd_ok(&a, r, "{\"intent_id\":\"11111111111111111111111111111111\","
                    "\"state\":\"confirmed\",\"reason\":null,\"escrow\":{\"state\":\"Open\","
                    "\"pda\":\"Esc1\",\"t_ready_deadline\":1796353600}}"));
        // A prepare whose digest lies: Studio must refuse and cancel it
        r = fakewd_expect(f, &a, fd, buf, cap, "swap.prepare");
        fakewd_send(fd, fakewd_prepared(&a, r, "22222222222222222222222222222222", 1));
        r = fakewd_expect(f, &a, fd, buf, cap, "swap.cancel");
        if (!(jsonstr(jsonget(jsonget(r, "params"), "intent_id")) ==
                Str("22222222222222222222222222222222"))) {
            fakewd_fail(f, "cancel for another intent");
        }
        fakewd_send(fd, fakewd_ok(&a, r, "{\"intent_id\":\"22222222222222222222222222222222\","
                    "\"state\":\"cancelled\"}"));
        // A frame over 64 KiB, which the header alone gives away
        u8 big[4] = {0, 1, 0, 1};
        fakewd_writeall(fd, big, 4);
        u8 junk;
        while (read(fd, &junk, 1) > 0) {}  // until Studio hangs up
    } break;
    case FAKEWD_BURST: {
        // Three frames in one write, the last exactly 64 KiB, then EOF
        Buf b(&a, 1<<17);
        Str one = "{\"v\":1,\"event\":\"net.state\",\"params\":{\"tor\":\"READY\",\"seq\":1}}";
        Str two = "{\"v\":1,\"event\":\"net.state\",\"params\":{\"tor\":\"BLOCKED\",\"seq\":2}}";
        Str pre = "{\"v\":1,\"event\":\"pad\",\"params\":{\"x\":\"";
        Str end = "\"}}";
        Str parts[] = {one, two};
        for (iz i = 0; i < 2; i++) {
            u8 h[4] = {0, 0, (u8)(parts[i].len>>8), (u8)parts[i].len};
            print(&b, Str(h, 4));
            print(&b, parts[i]);
        }
        u8 h[4] = {0, 1, 0, 0};
        print(&b, Str(h, 4));
        print(&b, pre);
        for (iz i = pre.len + end.len; i < PIPC_MAXFRAME; i++) {
            putbyte(&b, 'a');
        }
        print(&b, end);
        Str all = finish(&b);
        fakewd_writeall(fd, all.data, all.len);
    } break;
    case FAKEWD_HOLD: {
        u8 junk;
        while (read(fd, &junk, 1) > 0) {}
    } break;
    case FAKEWD_EMPTY: {
        u8 zero[4] = {};
        fakewd_writeall(fd, zero, 4);
        u8 junk;
        while (read(fd, &junk, 1) > 0) {}
    } break;
    }
    close(fd);
    return 0;
}

struct FakeWdRun {
    FakeWd    f;
    pthread_t thr;
    char      dir[64];
    char      path[96];
    b32       ok;
};

static void fakewd_start(FakeWdRun *r, Arena *perm, i32 script)
{
    *r = {};
    r->f.mem = carve(perm, 4<<20);
    parnote_copy_cstr(r->dir, sizeof(r->dir), "/tmp/parnote-ipc-test-XXXXXX");
    if (!mkdtemp(r->dir)) {
        return;
    }
    iz  n = (iz)__builtin_strlen(r->dir);
    copybytes(r->path, r->dir, n);
    copybytes(r->path+n, (void *)"/walletd.sock", 14);
    struct sockaddr_un sa = {};
    sa.sun_family = AF_UNIX;
    copybytes(sa.sun_path, r->path, (iz)__builtin_strlen(r->path));
    i32 lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd<0 || bind(lfd, (struct sockaddr *)&sa, sizeof(sa)) || listen(lfd, 1)) {
        return;
    }
    r->f.lfd    = lfd;
    r->f.script = script;
    r->ok       = !pthread_create(&r->thr, 0, fakewd_main, &r->f);
}

static void fakewd_stop(FakeWdRun *r)
{
    if (r->ok) {
        pthread_join(r->thr, 0);
    }
    if (r->f.lfd > 0) {
        close(r->f.lfd);
    }
    unlink(r->path);
    rmdir(r->dir);
}

static void fakewd_nap()
{
    struct timespec ts = {0, 1000000};
    nanosleep(&ts, 0);
}

// Pump the client until a record arrives or the connection ends, feeding
// each to the protocol. The end's reason, or 0.
static i32 fakewd_pump(ParnoteIpc *c, Mailbox *m, ParnoteWalletd *w, Os *os, Arena a)
{
    for (i32 i = 0; i < 50; i++) {
        i32  end = parnote_ipc_pump(c, 100);
        Mail got = mailtake(m);
        for (Record r = mailnext(&got); r.ok; r = mailnext(&got)) {
            parnote_wd_frame(w, os, a, r.data, 0);
        }
        if (end) {
            return end;
        } else if (got.len) {
            return 0;
        }
    }
    return -2;
}
#endif

static void test_parnote(Test *t)
{
    Arena *a = &t->perm;

    // 1. Telemetry over walletd only (telemetry.nodes): both nodes and
    // the mirror from one answer, a sample only when both nodes report a
    // non-zero height, one per fresh observation, and the refusals
    {
        ParnoteTelemetry tm = {};
        JsonDoc d = jsonparse(a,
            R"({"tor":"READY","observed_at_ms":1000,"cached":false,"min_interval_ms":2000,)"
            R"("max_height_skew":2,"agreement":"agree","agreement_reason":null,)"
            R"("node_a":{"url":"https://a.example.org","ok":true,"height":12345,"top_hash":)"
            R"("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","error":null},)"
            R"("node_b":{"url":"https://b.example.org","ok":true,"height":12345,"top_hash":)"
            R"("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","error":null},)"
            R"("mirror":{"url":"https://m.example.org","ok":true,"slot":250000,"next_leaf_index":1248,"error":null}})");
        expect(t, "parnote.telem.sampled", istr(a, parnote_parse_telemetry(d.root, &tm, 7)), "1");
        expect(t, "parnote.telem.a", istr(a, tm.node_a.ok && tm.node_a.height==12345), "1");
        expect(t, "parnote.telem.b.url", parnote_cstr(tm.node_b.url), "https://b.example.org");
        expect(t, "parnote.telem.synced", istr(a, parnote_nodes_synced(&tm)), "1");
        expect(t, "parnote.telem.agreement", parnote_cstr(tm.agreement), "agree");
        expect(t, "parnote.telem.mirror",
               istr(a, tm.mirror.configured && tm.mirror.ok && tm.mirror.slot==250000 &&
                       tm.mirror.next_leaf==1248), "1");
        expect(t, "parnote.telem.count", istr(a, tm.count), "1");
        expect(t, "parnote.pill.synced",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: SYNCED");
        expect(t, "parnote.pill.idle",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 0, 1)]), "ZPH: IDLE");
        expect(t, "parnote.pill.nowalletd",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 0)]), "ZPH: NO WALLETD");

        // WP8: SYNCED needs both hashes present, 64 lowercase hex and equal;
        // an empty, short or malformed hash fails closed (never SYNCED)
        {
            ParnoteTelemetry ht = tm;
            char const *bad[][2] = {
                {"", ""},
                {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", ""},
                {"", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
                {"HA", "HA"},
                {"aaaa", "aaaa"},
                {"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
                 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"},
                {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                 "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"},
            };
            for (iz i = 0; i < countof(bad); i++) {
                parnote_copy_cstr(ht.node_a.top_hash, sizeof(ht.node_a.top_hash), parnote_cstr(bad[i][0]));
                parnote_copy_cstr(ht.node_b.top_hash, sizeof(ht.node_b.top_hash), parnote_cstr(bad[i][1]));
                expect(t, concat(a, "parnote.synced.failclosed.", istr(a, i)),
                       istr(a, parnote_nodes_synced(&ht)), "0");
                expect(t, concat(a, "parnote.synced.failclosed.pill.", istr(a, i)),
                       parnote_cstr(parnote_pill_labels[parnote_pill_state(&ht, 1, 1)]), "ZPH: DIVERGED");
            }
            // WP8 re-audit: equal but empty observations are never SYNCED,
            // an all-zero hash at a real height, or height 0 on both
            Str zero = "0000000000000000000000000000000000000000000000000000000000000000";
            parnote_copy_cstr(ht.node_a.top_hash, sizeof(ht.node_a.top_hash), zero);
            parnote_copy_cstr(ht.node_b.top_hash, sizeof(ht.node_b.top_hash), zero);
            expect(t, "parnote.synced.zerohash", istr(a, parnote_nodes_synced(&ht)), "0");
            Str good = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
            parnote_copy_cstr(ht.node_a.top_hash, sizeof(ht.node_a.top_hash), good);
            parnote_copy_cstr(ht.node_b.top_hash, sizeof(ht.node_b.top_hash), good);
            expect(t, "parnote.synced.good", istr(a, parnote_nodes_synced(&ht)), "1");
            ht.node_a.height = 0;
            ht.node_b.height = 0;
            expect(t, "parnote.synced.zeroheight", istr(a, parnote_nodes_synced(&ht)), "0");
            ht.node_a.height = -1;
            ht.node_b.height = -1;
            expect(t, "parnote.synced.negheight", istr(a, parnote_nodes_synced(&ht)), "0");
        }

        // A cached answer repeats its observation: no second sample
        expect(t, "parnote.telem.cached", istr(a, parnote_parse_telemetry(d.root, &tm, 8)), "0");
        expect(t, "parnote.telem.cached.count", istr(a, tm.count), "1");

        // Node B unreachable: its error, DEGRADED, and no sample
        d = jsonparse(a,
            R"({"tor":"READY","observed_at_ms":3000,"agreement":"unknown","agreement_reason":"node_unavailable",)"
            R"("node_a":{"url":"https://a.example.org","ok":true,"height":12346,"top_hash":"HA","error":null},)"
            R"("node_b":{"url":"https://b.example.org","ok":false,"height":null,"top_hash":null,)"
            R"("error":{"code":"E_NODE_UNREACHABLE","reason":"connect_failed","http_status":502}},"mirror":null})");
        expect(t, "parnote.telem.onefails", istr(a, parnote_parse_telemetry(d.root, &tm, 9)), "0");
        expect(t, "parnote.telem.onefails.err", parnote_cstr(tm.node_b.err),
               "E_NODE_UNREACHABLE: connect_failed (HTTP 502)");
        expect(t, "parnote.telem.onefails.count", istr(a, tm.count), "1");
        expect(t, "parnote.telem.mirror.none", istr(a, tm.mirror.configured), "0");
        expect(t, "parnote.pill.degraded",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: DEGRADED");

        // Same height, different top: DIVERGED, and still a sample
        d = jsonparse(a,
            R"({"observed_at_ms":5000,"agreement":"diverged","agreement_reason":"same_height_different_top",)"
            R"("node_a":{"ok":true,"height":12347,"top_hash":"HA","error":null},)"
            R"("node_b":{"ok":true,"height":12347,"top_hash":"HB","error":null},"mirror":null})");
        expect(t, "parnote.telem.diverged.sample", istr(a, parnote_parse_telemetry(d.root, &tm, 10)), "1");
        expect(t, "parnote.pill.diverged",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: DIVERGED");
        expect(t, "parnote.telem.ts", istr(a, (i64)tm.ts[1]), "4");

        // The quirk: one node answering first records nothing, so the
        // chart never starts at 0
        ParnoteTelemetry first = {};
        d = jsonparse(a,
            R"({"observed_at_ms":1,"node_a":{"ok":true,"height":500,"top_hash":"HA"},)"
            R"("node_b":{"ok":false,"error":{"code":"E_NODE_UNREACHABLE","reason":"read_failed"}}})");
        parnote_parse_telemetry(d.root, &first, 1);
        expect(t, "parnote.telem.firstnode.nosample", istr(a, first.count), "0");
        first.node_b.ok     = 1;
        first.node_b.height = 0;
        expect(t, "parnote.heights.zero", istr(a, parnote_push_heights(&first, 1.0)), "0");

        // The Y-axis, clamped to the heights observed
        f64 lo = 0, hi = 0;
        f64 ha[] = {100, 101}, hb[] = {100, 102};
        expect(t, "parnote.bounds.ok", istr(a, parnote_height_bounds(ha, hb, 2, &lo, &hi)), "1");
        expect(t, "parnote.bounds.lohi", concat(a, istr(a, (i64)lo), concat(a, ",", istr(a, (i64)hi))),
               "99,103");
        f64 za[] = {0, 1000}, zb[] = {1000, 0};
        parnote_height_bounds(za, zb, 2, &lo, &hi);
        expect(t, "parnote.bounds.ignorezero", concat(a, istr(a, (i64)lo), concat(a, ",", istr(a, (i64)hi))),
               "999,1001");
        f64 wa[] = {1000, 2000}, wb[] = {1500, 1500};
        parnote_height_bounds(wa, wb, 2, &lo, &hi);
        expect(t, "parnote.bounds.pad", concat(a, istr(a, (i64)lo), concat(a, ",", istr(a, (i64)hi))),
               "900,2100");
        f64 none[] = {0, 0};
        expect(t, "parnote.bounds.none", istr(a, parnote_height_bounds(none, none, 2, &lo, &hi)), "0");

        // Refusals: Tor down, unconfigured, anything else
        JsonDoc e = jsonparse(a, R"({"code":"E_TOR_DOWN","detail":{"tor":"BLOCKED","reason":"transport_lost"}})");
        parnote_telemetry_fail(&tm, e.root, "E_TOR_DOWN reason=transport_lost tor=BLOCKED");
        expect(t, "parnote.telem.tordown", istr(a, tm.src), istr(a, PARNOTE_TSRC_TORDOWN));
        expect(t, "parnote.telem.tordown.nodes", istr(a, tm.node_a.ok || tm.node_b.ok), "0");
        expect(t, "parnote.pill.tordown",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: TOR DOWN");
        e = jsonparse(a, R"({"code":"E_NODES_DIVERGED","detail":{"reason":"unconfigured"}})");
        parnote_telemetry_fail(&tm, e.root, "E_NODES_DIVERGED reason=unconfigured");
        expect(t, "parnote.pill.unconfigured",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: UNCONFIGURED");
        e = jsonparse(a, R"({"code":"E_INTERNAL","detail":{"reason":"x"}})");
        parnote_telemetry_fail(&tm, e.root, "E_INTERNAL reason=x");
        expect(t, "parnote.pill.error",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: DEGRADED");
        expect(t, "parnote.telem.error.why", parnote_cstr(tm.why), "E_INTERNAL reason=x");
        parnote_telemetry_reset(&tm);
        expect(t, "parnote.pill.reset",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1, 1)]), "ZPH: WAITING");
        expect(t, "parnote.telem.reset.history", istr(a, tm.count), "2");

        // Routed by request id through the frame handler
        Os            *os = newos(a, 1<<16);
        ParnoteWalletd w  = {};
        w.phase   = PWD_READY;
        w.torseq  = -1;
        w.current = -1;
        w.pend[0] = {5, PREQ_TELEMETRY, {}};
        w.telemid = 5;
        parnote_wd_frame(&w, os, *a,
            R"({"v":1,"id":5,"err":{"code":"E_TOR_DOWN","detail":{"tor":"BOOTSTRAPPING","reason":"starting"}}})", 1);
        expect(t, "parnote.telem.frame.tordown", istr(a, w.telem.src), istr(a, PARNOTE_TSRC_TORDOWN));
        expect(t, "parnote.telem.frame.cleared", istr(a, w.telemid), "0");
        w.pend[0] = {6, PREQ_TELEMETRY, {}};
        w.telemid = 6;
        parnote_wd_frame(&w, os, *a,
            R"({"v":1,"id":6,"ok":{"tor":"READY","observed_at_ms":9,"agreement":"agree",)"
            R"("node_a":{"ok":true,"height":7,"top_hash":"HA"},"node_b":{"ok":true,"height":7,"top_hash":"HA"},)"
            R"("mirror":null}})", 2);
        expect(t, "parnote.telem.frame.ok", istr(a, w.telem.src==PARNOTE_TSRC_OK && w.telem.count==1), "1");
        parnote_wd_frame(&w, os, *a, R"({"v":1,"id":77,"ok":{"node_a":{"ok":true,"height":1}}})", 3);
        expect(t, "parnote.telem.frame.unasked", istr(a, w.telem.node_a.height), "7");
    }

    // 2. Maker announcement, indicative quote & swap preview math
    {
        ParnoteMakerState mk = {};
        b32 ok_ann = parnote_parse_announcement(
            *a,
            R"({"maker_id":"mk-dev-1","spot":42.5,"ma":41.0,"rr_pct":550.0,)"
            R"("pairs":[{"pair":"SOL/ZPH","bid_bps":15,"ask_bps":20,"bid_rate":42.4,"ask_rate":42.6,"min_sol":0.1,"max_sol":50}]})",
            &mk);
        expect(t, "parnote.announce.ok", istr(a, ok_ann && mk.ok), "1");
        expect(t, "parnote.announce.pairs", istr(a, mk.npairs), "1");
        expect(t, "parnote.announce.id", parnote_cstr(mk.maker_id), "mk-dev-1");

        b32 ok_q = parnote_parse_quote(
            *a,
            R"({"pair":"SOL/ZPH","bid_bps":12,"ask_bps":18,"spot":43.0,"ma":42.0,"rr_pct":560.0})",
            &mk, 5.0, 1);
        expect(t, "parnote.quote.ok", istr(a, ok_q && mk.hist_count == 1), "1");

        ParnoteSwapPreview sell = parnote_compute_swap_preview(&mk, 0, 1, 2.0);
        expect(t, "parnote.swap.sell.valid", istr(a, sell.valid), "1");
        expect(t, "parnote.swap.sell.out", istr(a, (i64)(sell.out_amount * 10.0 + 0.5)), "848");
        expect(t, "parnote.swap.sell.min1pct",
               istr(a, sell.min_out_1pct < sell.out_amount && sell.min_out_1pct > 83.0), "1");

        ParnoteSwapPreview buy = parnote_compute_swap_preview(&mk, 0, 0, 42.6);
        expect(t, "parnote.swap.buy.valid", istr(a, buy.valid), "1");
        expect(t, "parnote.swap.buy.out", istr(a, (i64)(buy.out_amount * 100.0 + 0.5)), "100");
        expect(t, "parnote.swap.invalid.zero",
               istr(a, parnote_compute_swap_preview(&mk, 0, 1, 0.0).valid), "0");
    }

    // 2b. maker.market: the announcement and the signed indicative
    // quote walletd fetched over Tor, its maker_id winning, the rates
    // feeding the Swap preview; and a refusal shown as an error
    {
        ParnoteMakerState mk = {};
        JsonDoc d = jsonparse(a,
            R"({"maker_id":"Fy3ebqc8XAYfUe1q5X9ah29aE5rst7KMCjQrYBX3cJBU","asset":"zephyr:ZPH",)"
            R"("observed_at_ms":1,"announcement":{"maker_key":"OtherKey","assets":["zephyr:ZPH"]},)"
            R"("announcement_error":null,"indicative":{"payload":{"ask_e8":"5041090935","asset":"zephyr:ZPH",)"
            R"("asset_status":"OK","bid_e8":"4966224481","max_payout_lamports":"5000000000",)"
            R"("min_payout_lamports":"100000000","expires_at":1796350060},"signature":"00"},)"
            R"("indicative_error":null})");
        expect(t, "parnote.market.ok", istr(a, parnote_apply_market(*a, d.root, &mk, 3.0) && mk.ok), "1");
        expect(t, "parnote.market.maker", parnote_cstr(mk.maker_id),
               "Fy3ebqc8XAYfUe1q5X9ah29aE5rst7KMCjQrYBX3cJBU");
        expect(t, "parnote.market.pair", parnote_cstr(mk.pairs[0].pair), "SOL/ZPH");
        expect(t, "parnote.market.bounds",
               istr(a, mk.npairs==1 && mk.pairs[0].min_sol==0.1 && mk.pairs[0].max_sol==5.0), "1");
        expect(t, "parnote.market.hist", istr(a, mk.hist_count), "1");
        ParnoteSwapPreview pv = parnote_compute_swap_preview(&mk, 0, 1, 2.0);
        expect(t, "parnote.market.preview.sell", istr(a, (i64)(pv.out_amount*100.0 + 0.5)), "9932");
        pv = parnote_compute_swap_preview(&mk, 0, 0, 50.41090935);
        expect(t, "parnote.market.preview.buy", istr(a, (i64)(pv.out_amount*1000.0 + 0.5)), "1000");

        d = jsonparse(a,
            R"({"maker_id":"Fy3ebqc8XAYfUe1q5X9ah29aE5rst7KMCjQrYBX3cJBU","asset":"zephyr:ZPH",)"
            R"("observed_at_ms":2,"announcement":null,"announcement_error":)"
            R"({"code":"E_MAKER_UNREACHABLE","reason":"connect_failed","http_status":null},)"
            R"("indicative":null,"indicative_error":{"code":"E_QUOTE_STALE","reason":"maker_unavailable","http_status":503}})");
        ParnoteMakerState bad = {};
        expect(t, "parnote.market.none", istr(a, parnote_apply_market(*a, d.root, &bad, 1.0)), "0");
        expect(t, "parnote.market.none.err", parnote_cstr(bad.err),
               "E_QUOTE_STALE: maker_unavailable (HTTP 503)");
        d = jsonparse(a, R"({"payload":{"bid_e8":"5","ask_e8":"4","asset":"zephyr:ZPH"}})");
        expect(t, "parnote.market.crossed",
               istr(a, parnote_parse_indicative(jsonget(d.root, "payload"), &bad, 1.0)), "0");

        // Routed: a refusal (Tor down) leaves the pane an error line
        Os            *os = newos(a, 1<<16);
        ParnoteWalletd w  = {};
        w.phase    = PWD_READY;
        w.current  = -1;
        w.pend[0]  = {4, PREQ_MARKET, {}};
        w.marketid = 4;
        parnote_wd_frame(&w, os, *a,
            R"({"v":1,"id":4,"err":{"code":"E_TOR_DOWN","detail":{"tor":"BLOCKED","reason":"transport_lost"}}})", 5);
        expect(t, "parnote.market.frame.err", parnote_cstr(w.maker.err),
               "E_TOR_DOWN reason=transport_lost tor=BLOCKED");
        expect(t, "parnote.market.frame.cleared", istr(a, w.marketid), "0");
    }

    // 2c. status.balances: lamports and atomic Zephyr units as strings,
    // null as unknown (never zero), and a status answer routed to them
    {
        ParnoteBalances b = {};
        JsonDoc d = jsonparse(a,
            R"({"observed_at_ms":5,"stale":false,"sol":{"address":"Addr1","lamports":"1500000000"},)"
            R"("zephyr":{"backend":"mock","ZPH":"2500000000000","ZSD":"0","ZRS":"1","ZYS":"7"},)"
            R"("errors":{"sol":null,"zephyr":null}})");
        parnote_parse_balances(d.root, &b);
        expect(t, "parnote.bal.known", istr(a, b.known && b.solknown && b.zknown), "1");
        expect(t, "parnote.bal.sol", parnote_cstr(b.sol_lamports), "1500000000");
        expect(t, "parnote.bal.zph", parnote_cstr(b.zephyr[0]), "2500000000000");
        expect(t, "parnote.bal.zys", parnote_cstr(b.zephyr[3]), "7");
        expect(t, "parnote.bal.backend", parnote_cstr(b.zbackend), "mock");
        d = jsonparse(a, R"({"observed_at_ms":6,"stale":true,"sol":null,"zephyr":null,)"
                         R"("errors":{"sol":"tor_down","zephyr":"backend_unconfigured"}})");
        parnote_parse_balances(d.root, &b);
        expect(t, "parnote.bal.unknown", istr(a, b.known && !b.solknown && !b.zknown && b.stale), "1");
        expect(t, "parnote.bal.solerr", parnote_cstr(b.solerr), "tor_down");
        d = jsonparse(a, "null");
        parnote_parse_balances(d.root, &b);
        expect(t, "parnote.bal.null", istr(a, b.known), "0");

        Os            *os = newos(a, 1<<16);
        ParnoteWalletd w  = {};
        w.phase    = PWD_READY;
        w.current  = -1;
        w.pend[0]  = {3, PREQ_STATUS, {}};
        w.statusid = 3;
        parnote_wd_frame(&w, os, *a,
            R"({"v":1,"id":3,"ok":{"locked":false,"network":"devnet","tor":"READY","active_swaps":[],)"
            R"("balances":{"observed_at_ms":1,"sol":{"address":"A","lamports":"9"},"zephyr":null,)"
            R"("errors":{"sol":null,"zephyr":"x"}}}})", 1);
        expect(t, "parnote.bal.frame", istr(a, w.bal.solknown && !w.statusid && w.lockknown && !w.locked), "1");
    }

    // 2d. receipt.verify: the request is the envelope exactly as
    // receipt.get returned it, pinned to hello's device key; the badge
    // is VALID only for a valid signature by this walletd's own key
    {
        ParnoteWalletd w = {};
        Str env = R"({"format":"parnote-walletd-origin-receipt","v":1,"receipt":{"swap_id":"s"},"device_pubkey":"ab","sig":"cd"})";
        u8  buf[256];
        copybytes(buf, env.data, env.len);
        w.receipt    = buf;
        w.receiptlen = env.len;
        w.receiptcap = sizeof(buf);
        expect(t, "parnote.verify.params.nopin", parnote_verify_params(a, &w),
               concat(a, concat(a, "{\"receipt\":", env), "}"));
        parnote_copy_cstr(w.device_pubkey, sizeof(w.device_pubkey),
                          "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        expect(t, "parnote.verify.params.pin", parnote_verify_params(a, &w),
               concat(a, concat(a, "{\"receipt\":", env),
                      ",\"pubkey\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}"));
        // Not connected: nothing goes, the badge stays as it was
        expect(t, "parnote.verify.offline", istr(a, parnote_wd_verify(&w, 0, *a)), "0");

        char why[96];
        JsonDoc d = jsonparse(a, R"({"valid":true,"pinned":true,"device_key_match":true,"device_pubkey":"ab",)"
                                 R"("swap_id":"s","summary_digest":"00"})");
        expect(t, "parnote.verify.valid", istr(a, parnote_verdict(d.root, why, sizeof(why))),
               istr(a, PVER_VALID));
        d = jsonparse(a, R"({"valid":true,"pinned":false,"device_key_match":false,"device_pubkey":"ef"})");
        expect(t, "parnote.verify.otherkey", istr(a, parnote_verdict(d.root, why, sizeof(why))),
               istr(a, PVER_INVALID));
        expect(t, "parnote.verify.otherkey.why", parnote_cstr(why), "signed by another device key");
        d = jsonparse(a, R"({"valid":false,"pinned":true,"device_key_match":false,"device_pubkey":null,"error":"Signature"})");
        expect(t, "parnote.verify.invalid", istr(a, parnote_verdict(d.root, why, sizeof(why))),
               istr(a, PVER_INVALID));
        expect(t, "parnote.verify.invalid.why", parnote_cstr(why), "Signature");

        Os *os = newos(a, 1<<16);
        w.phase    = PWD_READY;
        w.current  = -1;
        w.pend[0]  = {8, PREQ_VERIFY, {}};
        w.verifyid = 8;
        w.verdict  = PVER_PENDING;
        parnote_wd_frame(&w, os, *a, R"({"v":1,"id":8,"ok":{"valid":true,"device_key_match":true}})", 1);
        expect(t, "parnote.verify.frame.valid", istr(a, w.verdict), istr(a, PVER_VALID));
        w.pend[0]  = {9, PREQ_VERIFY, {}};
        w.verifyid = 9;
        parnote_wd_frame(&w, os, *a, R"({"v":1,"id":9,"err":{"code":"E_PARAMS","detail":{"field":"receipt","reason":"not_object"}}})", 1);
        expect(t, "parnote.verify.frame.err", istr(a, w.verdict), istr(a, PVER_INVALID));
        expect(t, "parnote.verify.frame.err.why", parnote_cstr(w.verifywhy),
               "E_PARAMS reason=not_object field=receipt");
    }

    // 2e. A swap.state push carrying the executor's escrow: applied from
    // the push itself, one escrow entry per escrow state, and the
    // repeated intent state (confirmed) on the timeline once
    {
        Os            *os = newos(a, 1<<16);
        ParnoteWalletd w  = {};
        w.phase   = PWD_READY;
        w.current = -1;
        ParnoteSwap *s = parnote_wd_newswap(&w);
        parnote_copy_cstr(s->intent_id, sizeof(s->intent_id), "0123456789abcdef0123456789abcdef");
        parnote_copy_cstr(s->state, sizeof(s->state), "confirmed");
        parnote_wd_event(s, "confirmed", {}, 1, 3, 0);
        s->lastseq = 3;
        Str pre  = R"({"v":1,"event":"swap.state","params":{"intent_id":"0123456789abcdef0123456789abcdef",)"
                   R"("state":"confirmed","reason":"executing","summary_digest":"00","at_ms":2,"seq":)";
        Str esc1 = R"(,"escrow":{"phase":"opening","state":"Open","reason":"opened","at_ms":2,"swap_id":null,)"
                   R"("escrow_pda":"Pda","sig_open":"Sig1","t_ready_deadline":1796353600,"receipt":false}}})";
        Str esc2 = R"(,"escrow":{"phase":"waiting","state":"Ready","reason":"set_ready","at_ms":3,"receipt":false}}})";
        Str f4 = concat(a, pre, concat(a, "4", esc1));
        Str f5 = concat(a, pre, concat(a, "5", esc1));
        Str f6 = concat(a, pre, concat(a, "6", esc2));
        parnote_wd_frame(&w, os, *a, f4, 1);
        parnote_wd_frame(&w, os, *a, f5, 1);
        parnote_wd_frame(&w, os, *a, f6, 1);
        Buf seen(a, 128);
        for (i32 i = 0; i < s->nevents; i++) {
            print(&seen, s->events[i].escrow ? Str("escrow:") : Str("intent:"));
            print(&seen, parnote_cstr(s->events[i].state));
            print(&seen, " ");
        }
        expect(t, "parnote.push.escrow.timeline", finish(&seen),
               "intent:confirmed escrow:Open escrow:Ready ");
        expect(t, "parnote.push.escrow.kept", istr(a, find(Str((u8 *)s->escrow, s->escrowlen), "\"Ready\"") >= 0), "1");
        expect(t, "parnote.push.escrow.room", istr(a, PWD_ESCROW >= 4096), "1");
    }

    // 3. Tier-3 guard denies on Parnote secret paths (even inside workspace/grants)
    {
        Os *os = newos(a, 1 << 16);
        os_mkdirs(os, *a, "/w");
        os_mkdirs(os, *a, "/w/sub");
        os_mkdirs(os, *a, "/home/u/.config/parnote");
        os_mkdirs(os, *a, "/home/u/.local/share/parnote");
        Guard g = newguard(os, a, "/w", "/home/u", {}, "", 0);
        guardadd(os, a, &g, "/home/u", ROOT_HIDDEN);  // even if ~ were granted

        Str blocked[] = {
            "/w/wallet.wal",
            "/w/sub/chain.head",
            "/w/admin.sock",
            "/w/keypair.json",
            "/w/keypair-devnet.json",
            "/home/u/.config/parnote/keys.json",
            "/home/u/.local/share/parnote/state.db",
        };
        for (iz i = 0; i < countof(blocked); i++) {
            GuardPath gp = guardpath(os, a, &g, blocked[i], 1);
            expect(t, concat(a, "parnote.guard.inside.", blocked[i]),
                   istr(a, gp.inside), "0");
            expect(t, concat(a, "parnote.guard.deny.", blocked[i]),
                   istr(a, gp.deny.data != 0), "1");
            expect(t, concat(a, "parnote.guard.lex.", blocked[i]),
                   istr(a, guarddenylex(&g, blocked[i]).data != 0), "1");
        }
        // Studio's own config dir is NOT blocked by ~/.config/parnote
        GuardPath studio_cfg = guardpath(
            os, a, &g, "/home/u/.config/parnote-studio/parnote-studio.ini", 1);
        expect(t, "parnote.guard.studio_cfg_allowed", istr(a, studio_cfg.deny.data != 0), "0");
    }

    // 3b. WP8: Tier-3 denies compare canonical paths (a symlinked $HOME,
    // a link into the deny root, relative paths) and cover every walletd
    // secret and state file by name, in the guard and the sandbox plan
    {
        Os *os = newos(a, 1 << 16);
        // The test platform makes no parents: every directory, one by one
        Str dirs[] = {
            "/data", "/data/u", "/data/u/.local", "/data/u/.local/share",
            "/data/u/.local/share/parnote", "/data/u/.local/share/parnote/walletd",
            "/data/u/.local/share/parnote/walletd/swaps", "/data/u/.local/share/parnote/walletd/arti",
            "/data/u/.local/share/parnote/run", "/data/u/.config", "/data/u/.config/parnote",
            "/data/u/proj", "/data/u/proj/sub", "/w", "/wd", "/wd/custom",
        };
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        vlink(os, "/home/u", "/data/u");                         // $HOME is a symlink
        vlink(os, "/w/link", "/data/u/.local/share/parnote");    // a link into the root
        os_write(os, *a, "/w/loopdir", "x");                     // exists, but never
        vlink(os, "/w/loopdir", "/w/loopdir");                   //   resolves (a loop)
        addenv(os, a, "PARNOTE_WALLETD_DATA_DIR=/wd/custom");
        Guard g = newguard(os, a, "/data/u/proj", "/home/u", {}, "", 0);
        expect(t, "parnote.canon.homereal", g.homereal, "/data/u");
        b32 hasdir = 0;
        for (iz i = 0; i < g.walletd.len; i++) {
            hasdir |= g.walletd[i] == "/wd/custom";
        }
        expect(t, "parnote.canon.datadir", istr(a, hasdir), "1");

        Str blocked[] = {
            "/data/u/.local/share/parnote/walletd/arti/state.db",  // the real home
            "/data/u/.local/share/parnote/run/other",
            "/home/u/.local/share/parnote/walletd/arti/state.db",  // the lexical home
            "/w/link/walletd/arti/state.db",                       // through a link
            "../.local/share/parnote/run/x",                       // relative to the cwd
            "~/.local/share/parnote/walletd",
            "/wd/custom/walletd/arti/state.db",                    // a --data-dir
            "keystore.json", "sub/walletd.json", "/w/walletd.sock", "/w/0123abcd.job.json",
            "/w/burned_keys.bin", "/w/key_allocator.json", "/w/KEYS/keystore.json",
            "/data/u/.local/share/parnote/walletd/swaps/ab.wal",
            "/w/loopdir/x",                                        // unresolvable parent
        };
        for (iz i = 0; i < countof(blocked); i++) {
            GuardPath gp = guardpath(os, a, &g, blocked[i], 1);
            expect(t, concat(a, "parnote.canon.deny.", blocked[i]), istr(a, gp.deny.data != 0), "1");
            GuardPath gw = guardpath(os, a, &g, blocked[i], 0);
            expect(t, concat(a, "parnote.canon.deny.write.", blocked[i]), istr(a, gw.deny.data != 0), "1");
        }
        Str names[] = {"/x/keystore.json", "/x/walletd.json", "/x/walletd.sock", "/x/a.job.json",
                       "/x/burned_keys.bin", "/x/key_allocator.json",
                       "/data/u/.local/share/parnote/walletd/x"};
        for (iz i = 0; i < countof(names); i++) {
            expect(t, concat(a, "parnote.canon.lex.", names[i]),
                   istr(a, guarddenylex(&g, names[i]).data != 0), "1");
        }
        Str allowed[] = {"/data/u/proj/readme.md", "/data/u/proj/sub/keys.txt", "/w/job.json.bak"};
        for (iz i = 0; i < countof(allowed); i++) {
            expect(t, concat(a, "parnote.canon.allow.", allowed[i]),
                   istr(a, guardpath(os, a, &g, allowed[i], 1).deny.data != 0), "0");
        }

        // The bash host gets the canonical forms in the guard file, and the
        // sandbox denies the Tier-3 roots under both forms of home
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_LANDLOCK;
        bg.peers   = "/tmp/p";
        Str       data = bashguardencode(a, &bg);
        BashGuard back = bashguarddecode(a, data);
        expect(t, "parnote.canon.guardfile.ok", istr(a, back.ok), "1");
        expect(t, "parnote.canon.guardfile.homereal", back.g.homereal, "/data/u");
        expect(t, "parnote.canon.guardfile.walletd",
               istr(a, back.g.walletd.len == g.walletd.len), "1");
        expect(t, "parnote.canon.guardfile.v3refused",
               istr(a, bashguarddecode(a, concat(a, "prospero-bash-guard 3",
                                                 cuthead(data, 21))).ok), "0");
        SandboxPlan sp = sandboxplan(a, &back, 0);
        Str sbdeny[] = {"/data/u/.local/share/parnote/walletd/keystore.json",
                        "/home/u/.local/share/parnote/walletd/keystore.json",
                        "/data/u/.local/share/parnote/run/walletd.sock",
                        "/data/u/.config/parnote/x", "/wd/custom/walletd/walletd.json"};
        for (iz i = 0; i < countof(sbdeny); i++) {
            expect(t, concat(a, "parnote.canon.sandbox.read.", sbdeny[i]),
                   istr(a, sandboxallows(&sp, sbdeny[i], 0)), "0");
            expect(t, concat(a, "parnote.canon.sandbox.write.", sbdeny[i]),
                   istr(a, sandboxallows(&sp, sbdeny[i], 1)), "0");
        }
    }

    // 3c. WP8 re-audit: ~/.local/share/parnote itself a symlink to
    // elsewhere (its target denied in the guard, the guard file and the
    // sandbox), and a path deep beneath an ancestor that exists but never
    // resolves (a symlink loop) denied, however deep
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"/home", "/home/v", "/home/v/.local", "/home/v/.local/share",
                      "/home/v/proj", "/secure", "/secure/pn", "/secure/pn/walletd",
                      "/secure/pn/run", "/w"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        vlink(os, "/home/v/.local/share/parnote", "/secure/pn");
        vlink(os, "/w/l2", "/secure/pn");
        os_write(os, *a, "/w/loop", "x");
        vlink(os, "/w/loop", "/w/loop");
        Guard g = newguard(os, a, "/home/v/proj", "/home/v", {}, "", 0);
        b32 has = 0;
        for (iz i = 0; i < g.walletd.len; i++) {
            has |= g.walletd[i] == "/secure/pn";
        }
        expect(t, "parnote.rootlink.target", istr(a, has), "1");
        Str blocked[] = {"/secure/pn/walletd/arti/state.db", "/secure/pn/run/other",
                         "/w/l2/walletd/x", "/home/v/.local/share/parnote/walletd/x",
                         "/w/loop/x", "/w/loop/a/b/c/d.txt"};
        for (iz i = 0; i < countof(blocked); i++) {
            expect(t, concat(a, "parnote.rootlink.deny.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 1).deny.data != 0), "1");
            expect(t, concat(a, "parnote.rootlink.deny.write.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 0).deny.data != 0), "1");
        }
        expect(t, "parnote.rootlink.lex", istr(a, guarddenylex(&g, "/secure/pn/walletd/x").data != 0), "1");
        Str allowed[] = {"/home/v/proj/a.c", "/w/new/dir/file.txt", "/secure/other.txt"};
        for (iz i = 0; i < countof(allowed); i++) {
            expect(t, concat(a, "parnote.rootlink.allow.", allowed[i]),
                   istr(a, guardpath(os, a, &g, allowed[i], 0).deny.data != 0), "0");
        }
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_LANDLOCK;
        bg.peers   = "/tmp/p";
        BashGuard back = bashguarddecode(a, bashguardencode(a, &bg));
        expect(t, "parnote.rootlink.guardfile", istr(a, back.ok && back.g.walletd.len == g.walletd.len), "1");
        SandboxPlan sp = sandboxplan(a, &back, 0);
        expect(t, "parnote.rootlink.sandbox.read", istr(a, sandboxallows(&sp, "/secure/pn/walletd/keystore.json", 0)), "0");
        expect(t, "parnote.rootlink.sandbox.write", istr(a, sandboxallows(&sp, "/secure/pn/run/walletd.sock", 1)), "0");
    }

    // 3d. WP8 re-audit: PARNOTE_WALLETD_DATA_DIR=~/... is normalized one
    // way for the guard, the engine's wallet lock and Studio's socket check
    {
        Os *os = newos(a, 1 << 16);
        os_mkdirs(os, *a, "/h");
        addenv(os, a, "PARNOTE_WALLETD_DATA_DIR=~/pdata/./x/..");
        expect(t, "parnote.datadir.norm", parnote_walletd_dir(os, a, "/h", 0), "/h/pdata");
        Slice<Str> socks = parnote_walletd_socks(os, a, "/h", 0);
        expect(t, "parnote.datadir.socks", istr(a, socks.len), "2");
        expect(t, "parnote.datadir.sock0", socks.len > 0 ? socks[0] : Str{}, "/h/.local/share/parnote/run/walletd.sock");
        expect(t, "parnote.datadir.sock1", socks.len > 1 ? socks[1] : Str{}, "/h/pdata/run/walletd.sock");
        Guard g = newguard(os, a, "/w", "/h", {}, "", 0);
        expect(t, "parnote.datadir.guard",
               istr(a, guardpath(os, a, &g, "/h/pdata/walletd/x", 1).deny.data != 0), "1");
        // The socket check itself (parnote_socks_present), which a Windows
        // build of these tests runs too: there parnote_sockpresent_at asks
        // for walletd's named pipe instead, tested below
        expect(t, "parnote.datadir.gui.none", istr(a, parnote_socks_present(os, *a, "/h")), "0");
        os_mkdirs(os, *a, "/h/pdata/run");
        os_write(os, *a, "/h/pdata/run/walletd.sock", "");
        expect(t, "parnote.datadir.gui.sock", istr(a, parnote_socks_present(os, *a, "/h")), "1");
        #if !defined(_WIN32)
        expect(t, "parnote.datadir.gui.at", istr(a, parnote_sockpresent_at(os, *a, "/h")), "1");
        #endif
        // Windows' check (parnote_pipe_present): a pipe whose name is
        // unknown (no user SID) counts as there, failing closed, even
        // with no socket on disk; a known name answers by the pipe alone
        {
            Os *po = newos(a, 1 << 16);
            os_mkdirs(po, *a, "/pipe");
            expect(t, "parnote.pipe.gui.unknown", istr(a, parnote_pipe_present(po, *a)), "1");
            addenv(po, a, "PROSPERO_TEST_WALLETD_PIPE=/pipe/parnote-walletd-S-1-5-21-7");
            expect(t, "parnote.pipe.gui.none", istr(a, parnote_pipe_present(po, *a)), "0");
            os_write(po, *a, "/pipe/parnote-walletd-S-1-5-21-7", "");
            expect(t, "parnote.pipe.gui.there", istr(a, parnote_pipe_present(po, *a)), "1");
            #if defined(_WIN32)
            expect(t, "parnote.pipe.gui.at", istr(a, parnote_sockpresent_at(po, *a, "/h")), "1");
            #endif
        }
        // The engine watches the same path: its lock holds with no Studio
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=1");
        addenv(v.os, &ea, "PARNOTE_WALLETD_DATA_DIR=~/pdata");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<16, 0, 0);
        e->parnote_socks = parnote_walletd_socks(v.os, &ea, "/h", 0);
        expect(t, "parnote.datadir.engine.free", istr(&ea, deskusable(e, v.scratch)), "1");
        os_mkdirs(v.os, ea, "/h/pdata/run");
        os_write(v.os, ea, "/h/pdata/run/walletd.sock", "");
        expect(t, "parnote.datadir.engine.locked", istr(&ea, deskusable(e, v.scratch)), "0");
    }

    // 3e. M3: macOS's ~/Library/Application Support/parnote is a Tier-3
    // root too, in the guard and the sandbox plan
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"/Users", "/Users/u", "/Users/u/Library", "/Users/u/Library/Application Support",
                      "/Users/u/Library/Application Support/parnote", "/Users/u/proj"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        Guard g = newguard(os, a, "/Users/u/proj", "/Users/u", {}, "", 0);
        Str blocked[] = {"/Users/u/Library/Application Support/parnote/walletd/state.db",
                         "~/Library/Application Support/parnote/run/x",
                         "../Library/Application Support/parnote"};
        for (iz i = 0; i < countof(blocked); i++) {
            expect(t, concat(a, "parnote.macos.deny.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 1).deny.data != 0), "1");
            expect(t, concat(a, "parnote.macos.deny.write.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 0).deny.data != 0), "1");
        }
        Str allowed[] = {"/Users/u/Library/Application Support/parnote-studio/x",
                         "/Users/u/proj/Library/Application Support/parnote.md"};
        for (iz i = 0; i < countof(allowed); i++) {
            expect(t, concat(a, "parnote.macos.allow.", allowed[i]),
                   istr(a, guardpath(os, a, &g, allowed[i], 1).deny.data != 0), "0");
        }
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_LANDLOCK;
        bg.peers   = "/tmp/p";
        SandboxPlan sp = sandboxplan(a, &bg, 0);
        Str k = "/Users/u/Library/Application Support/parnote/walletd/keystore.json";
        expect(t, "parnote.macos.sandbox.read", istr(a, sandboxallows(&sp, k, 0)), "0");
        expect(t, "parnote.macos.sandbox.write", istr(a, sandboxallows(&sp, k, 1)), "0");
    }

    // 3f. M3: Windows Tier-3 roots, compared without case and with either
    // separator: %LOCALAPPDATA%\parnote (walletd's data root), %APPDATA%\parnote
    // wherever the environment puts them, the profile's defaults, a
    // PARNOTE_WALLETD_DATA_DIR, and walletd's secret files by name
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"C:/W", "C:/W/Sub", "D:/Data", "D:/Data/Local", "E:/wd"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        addenv(os, a, "LOCALAPPDATA=D:\\Data\\Local");
        addenv(os, a, "APPDATA=C:\\Users\\U\\AppData\\Roaming");
        addenv(os, a, "PARNOTE_WALLETD_DATA_DIR=E:\\wd\\.\\pn");
        Guard g = newguard(os, a, "C:\\W", "C:\\Users\\U", {}, "", 1);
        Str blocked[] = {
            "D:\\Data\\Local\\parnote\\walletd\\keystore.json",   // %LOCALAPPDATA%
            "d:/data/LOCAL/PARNOTE/walletd/zephyr/wallet.json",  // case, separators
            "D:\\Data\\Local\\parnote",
            "C:\\Users\\U\\AppData\\Roaming\\parnote\\x",        // %APPDATA%
            "c:\\users\\u\\appdata\\local\\parnote\\walletd",    // the profile's default
            "~\\AppData\\Local\\Parnote\\walletd\\receipts\\r.json",
            "C:/Users/U/Library/Application Support/parnote/x",
            "C:/Users/U/.local/share/parnote/walletd/x",
            "E:\\wd\\pn\\walletd\\swaps\\ab.wal",                 // a --data-dir
            "E:/WD/PN/walletd/x",
            "C:\\W\\Sub\\KEYSTORE.JSON",                         // by name, any case
            "C:\\W\\walletd.json", "C:\\W\\x.job.json",
        };
        for (iz i = 0; i < countof(blocked); i++) {
            expect(t, concat(a, "parnote.win.deny.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 1).deny.data != 0), "1");
            expect(t, concat(a, "parnote.win.deny.write.", blocked[i]),
                   istr(a, guardpath(os, a, &g, blocked[i], 0).deny.data != 0), "1");
        }
        Str allowed[] = {"C:\\W\\readme.md", "D:\\Data\\Local\\parnote-studio\\x",
                         "C:\\Users\\U\\AppData\\Local\\Programs\\x", "C:/W/parnote/notes.txt"};
        for (iz i = 0; i < countof(allowed); i++) {
            expect(t, concat(a, "parnote.win.allow.", allowed[i]),
                   istr(a, guardpath(os, a, &g, allowed[i], 1).deny.data != 0), "0");
        }
        // The guard file carries the environment roots to the bash host
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_LANDLOCK;
        bg.peers   = "/tmp/p";
        BashGuard back = bashguarddecode(a, bashguardencode(a, &bg));
        b32 local = 0, roaming = 0;
        for (iz i = 0; i < back.g.walletd.len; i++) {
            local   |= back.g.walletd[i] == "D:/Data/Local/parnote";
            roaming |= back.g.walletd[i] == "C:/Users/U/AppData/Roaming/parnote";
        }
        expect(t, "parnote.win.guardfile.local", istr(a, back.ok && local), "1");
        expect(t, "parnote.win.guardfile.roaming", istr(a, roaming), "1");
        // No Windows roots on POSIX, whatever the environment says
        expect(t, "parnote.win.posix.none", istr(a, parnote_appdata_roots(os, a, 0).len), "0");
        expect(t, "parnote.win.roots", istr(a, parnote_appdata_roots(os, a, 1).len), "2");
    }

    // 3m. M3b (M3-08): on Windows a device, stream or network path is a
    // hard deny, lexically or for real: a UNC loopback (\\localhost\C$,
    // \\127.0.0.1\C$) reaches walletd's files by another name, and an
    // alternate data stream (keystore.json::$DATA) hides a name; so does a
    // WSL path onto a drive. None is ever inside or asked about
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"C:/W", "C:/W/Sub", "D:/Data", "D:/Data/Local"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        os_write(os, *a, "C:/W/readme.md", "x");
        addenv(os, a, "LOCALAPPDATA=D:\\Data\\Local");
        Guard g = newguard(os, a, "C:\\W", "C:\\Users\\U", {}, "", 1);
        guardadd(os, a, &g, "C:\\", ROOT_HIDDEN);  // even if C:\ were granted
        Str hard[] = {
            "\\\\localhost\\C$\\Users\\U\\AppData\\Local\\parnote\\walletd\\keystore.json",
            "\\\\localhost\\C$\\Users\\U\\AppData\\Local\\parnote\\walletd\\zephyr\\locks.json",
            "\\\\127.0.0.1\\C$\\Users\\U\\AppData\\Local\\parnote\\walletd\\wallet.json",
            "\\\\LOCALHOST\\c$\\users\\u\\appdata\\local\\parnote\\walletd\\receipts\\r.json",
            "//localhost/C$/W/readme.md",
            "\\\\?\\UNC\\localhost\\C$\\Users\\U\\AppData\\Local\\parnote\\x",
            "\\\\.\\C:\\Users\\U\\AppData\\Local\\parnote\\walletd\\keystore.json",
            "\\\\?\\GLOBALROOT\\Device\\HarddiskVolume3\\Users\\U\\x",
            "\\??\\C:\\Users\\U\\AppData\\Local\\parnote\\x",
            "C:\\W\\keystore.json::$DATA",
            "C:\\W\\Sub\\keystore.json:secret",
            "C:\\W\\readme.md:hidden",
            "keystore.json::$DATA",
            "\\\\wsl.localhost\\Ubuntu\\mnt\\c\\Users\\U\\AppData\\Local\\parnote\\walletd\\zephyr\\locks.json",
            "\\\\wsl$\\Debian\\mnt\\d\\Data\\Local\\parnote\\walletd\\x",
            "//wsl.localhost/Ubuntu/mnt/C/Users/U/.local/share/parnote/x",
            "D:\\Data\\Local\\parnote\\walletd\\keystore.json",  // Tier-3: hard too
        };
        for (iz i = 0; i < countof(hard); i++) {
            for (i32 rd = 0; rd < 2; rd++) {
                GuardPath gp = guardpath(os, a, &g, hard[i], rd);
                Str       k  = concat(a, rd ? Str("parnote.far.read.") : Str("parnote.far.write."), hard[i]);
                expect(t, concat(a, k, ".hard"), istr(a, gp.hard && gp.deny.data != 0), "1");
                expect(t, concat(a, k, ".inside"), istr(a, gp.inside), "0");
            }
        }
        expect(t, "parnote.far.lex.ads",
               istr(a, guarddenylex(&g, "C:/W/Sub/KEYSTORE.JSON:$DATA").data != 0), "1");
        // A local drive's extended-length form is the drive itself, judged
        // by the roots; a WSL path elsewhere than a drive is not a hard deny
        GuardPath ext = guardpath(os, a, &g, "\\\\?\\C:\\W\\readme.md", 1);
        expect(t, "parnote.far.extended.inside", istr(a, ext.inside && !ext.hard), "1");
        expect(t, "parnote.far.extended.path", ext.path, "C:/W/readme.md");
        GuardPath wsl = guardpath(os, a, &g, "\\\\wsl.localhost\\Ubuntu\\home\\u\\x.c", 1);
        expect(t, "parnote.far.wsl.home", istr(a, wsl.hard || wsl.inside), "0");
        GuardPath plain = guardpath(os, a, &g, "C:\\W\\readme.md", 0);
        expect(t, "parnote.far.plain", istr(a, plain.inside && !plain.hard && !plain.deny.data), "1");
        // The refusal says what it is, and that nothing was asked
        Str why = guardhardrefusal(a, "read", hard[0], hard[0], 1);
        expect(t, "parnote.far.refusal", istr(a, find(why, "network path") >= 0 &&
                                                 find(why, "nothing was asked") >= 0), "1");
    }

    // 3n. M3b (M3-17): Tier-3 names and roots match in any case on every
    // platform (macOS folds case); the Seatbelt plan folds them too
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"/Users", "/Users/u", "/Users/u/Library", "/Users/u/Library/Application Support",
                      "/Users/u/Library/Application Support/parnote", "/Users/u/proj"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        Guard g = newguard(os, a, "/Users/u/proj", "/Users/u", {}, "", 0);
        Str blocked[] = {"/Users/u/Library/Application Support/PARNOTE/walletd/keystore.json",
                         "/Users/u/library/application support/Parnote/walletd/x",
                         "/Users/u/.LOCAL/share/parnote/run/walletd.sock",
                         "/Users/u/proj/KEYSTORE.json", "/Users/u/proj/Walletd.JSON",
                         "/Users/u/proj/swaps/AB.WAL", "/Users/u/proj/KeyPair-dev.JSON"};
        for (iz i = 0; i < countof(blocked); i++) {
            GuardPath gp = guardpath(os, a, &g, blocked[i], 1);
            expect(t, concat(a, "parnote.fold.deny.", blocked[i]), istr(a, gp.hard && gp.deny.data != 0), "1");
        }
        expect(t, "parnote.fold.allow",
               istr(a, guardpath(os, a, &g, "/Users/u/proj/readme.md", 1).deny.data != 0), "0");
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_SEATBELT;
        bg.peers   = "/tmp/p";
        SandboxPlan sp  = sandboxplan(a, &bg, 0);
        Str         err = {};
        Str         sb  = sandboxsbpl(a, &sp, {}, &err);
        Str fold = "(deny file-read-data file-clone (subpath \"/Users/u/Library/Application Support/parnote\") "
                   "(require-all (subpath \"/Users/u/Library/Application Support\") (regex #\"^";
        expect(t, "parnote.fold.seatbelt.read", istr(a, sbhas(sb, fold)), "1");
        expect(t, "parnote.fold.seatbelt.name",
               istr(a, sbhas(sb, "/[Pp][Aa][Rr][Nn][Oo][Tt][Ee](/|$)\")))")), "1");
        expect(t, "parnote.fold.seatbelt.write",
               istr(a, sbhas(sb, "(deny file-write* file-link (subpath \"/Users/u/.local/share/parnote\") "
                                 "(require-all")), "1");
        bg.sandbox = SANDBOX_LANDLOCK;  // Linux: no fold (case-sensitive)
        SandboxPlan lp = sandboxplan(a, &bg, 0);
        b32 anyfold = 0;
        for (iz i = 0; i < lp.reads.len; i++) {
            anyfold |= lp.reads[i].tier==3 && lp.reads[i].fold;
        }
        expect(t, "parnote.fold.landlock", istr(a, anyfold), "0");
    }

    // 3o. M3b (M3-16): a command given a folder above a Tier-3 root (the
    // home folder, ~, %USERPROFILE%, the root) would be handed walletd's
    // secrets: refused by guarddenyunder, which names the root
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"/home", "/home/u", "/home/u/proj", "/home/u/.local", "/home/u/.local/share",
                      "/home/u/.local/share/parnote", "/wd", "/wd/pn"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        addenv(os, a, "PARNOTE_WALLETD_DATA_DIR=/wd/pn");
        Guard g = newguard(os, a, "/home/u/proj", "/home/u", {}, "", 0);
        Str above[] = {"/home/u", "/home", "/", "/wd"};
        for (iz i = 0; i < countof(above); i++) {
            b32 t3 = 0;
            Str d  = guarddenyunder(&g, above[i], above[i], 0, &t3);
            expect(t, concat(a, "parnote.under.", above[i]), istr(a, d.data != 0 && t3), "1");
        }
        b32 t3 = 0;
        expect(t, "parnote.under.home.root",
               guarddenyunder(&g, "/home/u", {}, 0, &t3), "/home/u/.config/parnote");
        Str clear[] = {"/home/u/proj", "/home/u/.local/share/parnote/walletd", "/wd/pn", "/tmp"};
        for (iz i = 0; i < countof(clear); i++) {
            b32 c3 = 0;
            Str d  = guarddenyunder(&g, clear[i], clear[i], 0, &c3);
            expect(t, concat(a, "parnote.under.clear.", clear[i]), istr(a, d.data != 0 || c3), "0");
        }
        Guard w = newguard(os, a, "C:\\W", "C:\\Users\\U", {}, "", 1);
        b32 w3 = 0;
        expect(t, "parnote.under.userprofile",
               istr(a, guarddenyunder(&w, "c:/users/u", {}, 0, &w3).data != 0 && w3), "1");
    }

    // 3p. M3b (M3-16): a Tier-3 path is refused in an attended session,
    // never put to the user as an ask; a path merely outside is still asked
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "\n");
        Str dirs[] = {"/home", "/home/u", "/home/u/proj", "/home/u/.local", "/home/u/.local/share",
                      "/home/u/.local/share/parnote", "/home/u/.local/share/parnote/walletd", "/else"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(v.os, ea, dirs[i]);
        }
        os_write(v.os, ea, "/home/u/.local/share/parnote/walletd/keystore.json", "{}");
        os_write(v.os, ea, "/else/notes.txt", "x");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<18, 0, 0);
        Str targets[] = {"/home/u/.local/share/parnote/walletd/keystore.json", "~/proj/keystore.json",
                         "/else/notes.txt"};
        for (iz i = 0; i < countof(targets); i++) {
            Session *s = alloc<Session>(&ea);
            s->e        = e;
            s->perm     = carve(&ea, 1<<18);
            s->sid      = "tier3";
            s->dir      = "/home/u/proj";
            s->cwd      = "/home/u/proj";
            s->attended = 1;
            s->guard    = newguard(v.os, &s->perm, "/home/u/proj", "/home/u", {}, "", 0);
            s->log      = logopen(v.os, &ea, v.scratch, "/home/u/proj/events.jsonl", "tier3", 1<<20);
            Block c = {};
            c.id   = "r1";
            c.name = "read";
            c.args = concat(&ea, concat(&ea, "{\"path\":\"", targets[i]), "\"}");
            s->calls   = push(&ea, s->calls, c);
            s->callidx = 0;
            mailtake(e->out);
            b32  done = runtool(s, v.scratch);
            Mail m    = mailtake(e->out);
            Str  out  = {};
            for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
                out = concat(&ea, out, r.data);
            }
            Str  k     = concat(&ea, "parnote.noask.", targets[i]);
            b32  tier3 = i < 2;
            expect(t, concat(&ea, k, ".asked"), istr(&ea, find(out, "\"ev\":\"ask\"") >= 0), tier3 ? "0" : "1");
            expect(t, concat(&ea, k, ".done"), istr(&ea, done), tier3 ? "1" : "0");
            if (tier3) {
                expect(t, concat(&ea, k, ".denied"),
                       istr(&ea, find(out, "\"status\":\"denied\"") >= 0 &&
                                 find(out, "Parnote wallet secret") >= 0), "1");
            }
        }
    }

    // 3q. M3b (M3-09): Bypass mode asks nothing, so it needs an OS sandbox
    // around the shell's programs; with none (Windows always, [sandbox]
    // mode = off, a probe that finds nothing) it is refused, failing
    // closed, and the session stays in Build
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "\n");
        os_write(v.os, ea, "/r/off.ini", "[sandbox]\nmode = off\n");
        os_mkdirs(v.os, ea, "/s");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<18, 0, 0);
        Session *s = alloc<Session>(&ea);
        s->e    = e;
        s->perm = carve(&ea, 1<<18);
        s->sid  = "bypass";
        s->dir  = "/s";
        s->cwd  = "/s";
        s->log  = logopen(v.os, &ea, v.scratch, "/s/events.jsonl", "bypass", 1<<20);
        // The test platform's probe finds no sandbox, as Windows' never does
        Str why = bypassrefusal(e, &ea);
        expect(t, "parnote.bypass.none", istr(&ea, find(why, "no sandbox in the tests") >= 0), "1");
        cmdmode(e, s, v.scratch, 1, jsonparse(&ea, "{\"mode\":\"bypass\"}").root);
        expect(t, "parnote.bypass.none.mode", modenames[s->mode], "default");
        Mail m   = mailtake(e->out);
        Str  out = {};
        for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
            out = concat(&ea, out, r.data);
        }
        expect(t, "parnote.bypass.none.reply",
               istr(&ea, find(out, "\"ok\":0") >= 0 && find(out, "needs an OS sandbox") >= 0), "1");
        // Plan mode and Build are unaffected
        cmdmode(e, s, v.scratch, 2, jsonparse(&ea, "{\"mode\":\"default\"}").root);
        expect(t, "parnote.bypass.default", modenames[s->mode], "default");
        // A sandbox there (Landlock, as the probe would report): allowed
        e->sbprobed = 1;
        e->sbbwrap  = {};
        e->sbprobe  = {};
        e->sbprobe.backend = SANDBOX_LANDLOCK;
        e->sbprobe.detail  = "landlock=8";
        expect(t, "parnote.bypass.sandboxed", istr(&ea, bypassrefusal(e, &ea).len), "0");
        mailtake(e->out);
        cmdmode(e, s, v.scratch, 3, jsonparse(&ea, "{\"mode\":\"bypass\"}").root);
        expect(t, "parnote.bypass.sandboxed.mode", modenames[s->mode], "bypass");
        // The user turned the sandbox off: refused again
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/off.ini", 0);
        e->ini = e->cfg->ini;
        expect(t, "parnote.bypass.off",
               istr(&ea, find(bypassrefusal(e, &ea), "[sandbox] mode = off") >= 0), "1");
    }

    // 3r. Razzer R2 S6 (mode gating): Bypass is refused while the engine's
    // wallet lock holds (Studio's wallet.lock, walletd's socket on disk,
    // PARNOTE_WALLET_ACTIVE=1), on every platform; a session already in
    // Bypass is put back in Build the moment it engages; and a mode left
    // as Bypass (restored from a session's log) never bypasses meanwhile
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "\n");
        os_mkdirs(v.os, ea, "/s");
        os_mkdirs(v.os, ea, "/s/run");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<18, 0, 0);
        e->sbprobed = 1;
        e->sbprobe  = {};
        e->sbprobe.backend = SANDBOX_LANDLOCK;  // a sandbox there: only the lock refuses
        e->sbprobe.detail  = "landlock=8";
        Session *s = alloc<Session>(&ea);
        s->e    = e;
        s->perm = carve(&ea, 1<<18);
        s->sid  = "s6";
        s->dir  = "/s";
        s->cwd  = "/s";
        s->log  = logopen(v.os, &ea, v.scratch, "/s/events.jsonl", "s6", 1<<20);
        e->sessions = s;
        auto replies = [&]() {
            Mail m   = mailtake(e->out);
            Str  out = {};
            for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
                out = concat(&ea, out, r.data);
            }
            return out;
        };
        expect(t, "parnote.s6.nolock", istr(&ea, bypassrefusal(e, &ea).len), "0");
        cmdmode(e, s, v.scratch, 1, jsonparse(&ea, "{\"mode\":\"bypass\"}").root);
        expect(t, "parnote.s6.nolock.mode", modenames[s->mode], "bypass");
        expect(t, "parnote.s6.nolock.bypassing", istr(&ea, bypassing(s)), "1");
        // walletd's session opens: Bypass ends at once, shown as Build
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":2,\"active\":true}");
        expect(t, "parnote.s6.lock.demoted", modenames[s->mode], "default");
        expect(t, "parnote.s6.lock.bypassing", istr(&ea, bypassing(s)), "0");
        expect(t, "parnote.s6.lock.told",
               istr(&ea, find(replies(), "\"by\":\"wallet\"") >= 0), "1");
        // ... and cannot be entered while it holds
        cmdmode(e, s, v.scratch, 3, jsonparse(&ea, "{\"mode\":\"bypass\"}").root);
        expect(t, "parnote.s6.lock.refused", modenames[s->mode], "default");
        Str out = replies();
        expect(t, "parnote.s6.lock.reply",
               istr(&ea, find(out, "\"ok\":0") >= 0 &&
                         find(out, "Parnote wallet or maker session is active") >= 0), "1");
        // A mode restored as Bypass never bypasses while the lock holds
        s->mode = MODE_BYPASS;
        expect(t, "parnote.s6.lock.restored", istr(&ea, bypassing(s)), "0");
        s->mode = MODE_BUILD;
        // The session ends: Bypass may be chosen again
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":4,\"active\":false}");
        expect(t, "parnote.s6.unlock", istr(&ea, bypassrefusal(e, &ea).len), "0");
        // walletd's socket on disk, with no Studio at all: refused, failing closed
        e->parnote_socks = push(&ea, e->parnote_socks, Str("/s/run/walletd.sock"));
        os_write(v.os, ea, "/s/run/walletd.sock", "");
        expect(t, "parnote.s6.socket",
               istr(&ea, find(bypassrefusal(e, &ea), "Parnote wallet") >= 0), "1");
        e->parnote_socks = {};
        e->parnote_wallet_active = 0;
        expect(t, "parnote.s6.socket.gone", istr(&ea, bypassrefusal(e, &ea).len), "0");
        // Pre-push P1-B: a mode restored as Bypass never bypasses without an
        // OS sandbox that confines the shell's programs: none (Windows'
        // SANDBOX_OFF, a Linux with neither bwrap nor Landlock), [sandbox]
        // mode = off, or Landlock below ABI 3 (no truncate)
        s->mode = MODE_BYPASS;
        expect(t, "parnote.p1b.sandboxed", istr(&ea, bypassing(s)), "1");
        SandboxProbe ll8 = e->sbprobe;
        e->sbprobe     = {};  // SANDBOX_OFF, as Windows' probe always reports
        e->sbprobe.why = "no sandbox";
        expect(t, "parnote.p1b.off.restored", istr(&ea, bypassing(s)), "0");
        expect(t, "parnote.p1b.off.mode", modenames[modeof(s)], "default");
        expect(t, "parnote.p1b.off.refused",
               istr(&ea, find(bypassrefusal(e, &ea), "needs an OS sandbox") >= 0), "1");
        e->sbprobe.backend = SANDBOX_LANDLOCK;
        e->sbprobe.detail  = "landlock=2";
        expect(t, "parnote.p1b.ll2.restored", istr(&ea, bypassing(s)), "0");
        expect(t, "parnote.p1b.ll2.refused",
               istr(&ea, find(bypassrefusal(e, &ea), "older than ABI 3") >= 0), "1");
        e->sbprobe.detail = {};  // no ABI reported: fails closed
        expect(t, "parnote.p1b.llnone.restored", istr(&ea, bypassing(s)), "0");
        e->sbprobe.detail = "landlock=3";
        expect(t, "parnote.p1b.ll3.restored", istr(&ea, bypassing(s)), "1");
        os_write(v.os, ea, "/r/off.ini", "[sandbox]\nmode = off\n");
        Config *on = e->cfg;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/off.ini", 0);
        e->ini = e->cfg->ini;
        expect(t, "parnote.p1b.cfgoff.restored", istr(&ea, bypassing(s)), "0");
        e->cfg     = on;
        e->ini     = on->ini;
        e->sbprobe = ll8;
        s->mode    = MODE_BUILD;
        // PARNOTE_WALLET_ACTIVE=1, for good
        e->parnote_wallet_env = 1;
        expect(t, "parnote.s6.env",
               istr(&ea, find(bypassrefusal(e, &ea), "Parnote wallet") >= 0), "1");
        replies();
    }

    // 3s. Razzer R2 S6 (Landlock parity): in Bypass, Linux Landlock still
    // handles writes and holds Parnote's Tier-3 walletd roots, as macOS
    // Seatbelt's Bypass does: no program writes, makes, removes or renames
    // at or below ~/.config/parnote, ~/.local/share/parnote or a walletd
    // --data-dir, nor makes a missing root; everywhere else stays writable
    {
        Os *os = newos(a, 1 << 16);
        Str dirs[] = {"/home", "/home/u", "/home/u/proj", "/home/u/.config",
                      "/home/u/.config/parnote", "/home/u/.config/other", "/home/u/.local",
                      "/home/u/.local/share", "/home/u/.local/share/parnote",
                      "/home/u/.local/share/parnote/walletd", "/wd", "/wd/pn", "/tmp", "/usr",
                      "/usr/bin"};
        for (iz i = 0; i < countof(dirs); i++) {
            os_mkdirs(os, *a, dirs[i]);
        }
        Str files[] = {"/home/u/.config/parnote/studio.json",
                       "/home/u/.local/share/parnote/walletd/keystore.json",
                       "/wd/pn/walletd.json", "/home/u/.config/other/settings.ini",
                       "/home/u/notes.txt", "/home/u/proj/a.c", "/wd/other.txt", "/tmp/x",
                       "/usr/bin/sh"};
        for (iz i = 0; i < countof(files); i++) {
            os_write(os, *a, files[i], "x");
        }
        addenv(os, a, "PARNOTE_WALLETD_DATA_DIR=/wd/pn");
        Guard g = newguard(os, a, "/home/u/proj", "/home/u", {}, "", 0);
        BashGuard bg = {};
        bg.g       = g;
        bg.sandbox = SANDBOX_LANDLOCK;
        bg.peers   = "/tmp/p";
        bg.mode    = BASHG_BYPASS;
        SandboxPlan     p  = sandboxplan(a, &bg, 0);
        SandboxLandlock ll = sandboxlandlock(a, os, &p, 8);
        expect(t, "parnote.s6.landlock.err", ll.err, "");
        expect(t, "parnote.s6.landlock.handled",
               istr(a, (ll.handled & (LL_WRITE_FILE|LL_MAKE_REG|LL_REMOVE_FILE)) ==
                       (LL_WRITE_FILE|LL_MAKE_REG|LL_REMOVE_FILE)), "1");
        auto rights = [&](Str q, b32 file) {
            u64 r = 0;
            for (iz i = 0; i < ll.rules.len; i++) {
                if (within(ll.rules[i].path, q, 0)) {
                    u64 acc = ll.rules[i].access;
                    if (ll.rules[i].path == q && file) {
                        acc &= LL_FILE;
                    }
                    r |= acc;
                }
            }
            return r | ~ll.handled;  // what it handles not, it allows
        };
        Str held[] = {"/home/u/.config/parnote/studio.json",
                      "/home/u/.local/share/parnote/walletd/keystore.json", "/wd/pn/walletd.json"};
        for (iz i = 0; i < countof(held); i++) {
            expect(t, concat(a, "parnote.s6.landlock.write.", held[i]),
                   istr(a, !!(rights(held[i], 1) & LL_WRITE_FILE)), "0");
            expect(t, concat(a, "parnote.s6.landlock.read.", held[i]),
                   istr(a, !!(rights(held[i], 1) & LL_READ_FILE)), "0");
        }
        // Nothing made, removed or renamed in a root or below it ...
        Str roots[] = {"/home/u/.config/parnote", "/home/u/.local/share/parnote",
                       "/home/u/.local/share/parnote/walletd", "/wd/pn"};
        for (iz i = 0; i < countof(roots); i++) {
            expect(t, concat(a, "parnote.s6.landlock.in.", roots[i]),
                   istr(a, !!(rights(roots[i], 0) & (LL_MAKE|LL_REMOVE_FILE|LL_REMOVE_DIR))), "0");
        }
        // ... nor the root itself removed, renamed away or made again
        Str above[] = {"/home/u/.config", "/home/u/.local/share", "/wd"};
        for (iz i = 0; i < countof(above); i++) {
            expect(t, concat(a, "parnote.s6.landlock.above.", above[i]),
                   istr(a, !!(rights(above[i], 0) & (LL_MAKE_DIR|LL_REMOVE_DIR))), "0");
        }
        // Everywhere else, Bypass writes as before
        Str open_[] = {"/home/u/.config/other/settings.ini", "/home/u/notes.txt", "/home/u/proj/a.c",
                       "/wd/other.txt", "/tmp/x", "/usr/bin/sh"};
        for (iz i = 0; i < countof(open_); i++) {
            expect(t, concat(a, "parnote.s6.landlock.open.", open_[i]),
                   istr(a, !!(rights(open_[i], 1) & LL_WRITE_FILE)), "1");
        }
        Str makes[] = {"/home/u/proj", "/home/u/.config/other", "/tmp"};
        for (iz i = 0; i < countof(makes); i++) {
            expect(t, concat(a, "parnote.s6.landlock.makes.", makes[i]),
                   istr(a, !!(rights(makes[i], 0) & LL_MAKE_REG)), "1");
        }
        // The parity reference: Seatbelt's Bypass keeps the same write denies
        bg.sandbox = SANDBOX_SEATBELT;
        SandboxPlan sp  = sandboxplan(a, &bg, 0);
        Str         err = {};
        Str         sb  = sandboxsbpl(a, &sp, {}, &err);
        expect(t, "parnote.s6.seatbelt.write",
               istr(a, sbhas(sb, "(deny file-write* file-link (subpath \"/home/u/.config/parnote\")") &&
                       sbhas(sb, "(deny file-write* file-link (subpath \"/wd/pn\")")), "1");
    }

    // 3g. M3: on Windows the engine's wallet lock watches walletd's named
    // pipe the way it watches the socket: held while the pipe exists, and
    // held when its name is unknown (no user SID); Studio's own check too
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=1");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<16, 0, 0);
        Str pipe = "/pipe/parnote-walletd-S-1-5-21-1-2-3-1001";
        e->parnote_pipe_watch = 1;
        e->parnote_pipe       = pipe;
        expect(t, "parnote.pipe.absent", istr(&ea, deskusable(e, v.scratch)), "1");
        os_mkdirs(v.os, ea, "/pipe");
        os_write(v.os, ea, pipe, "");  // walletd listening
        expect(t, "parnote.pipe.present", istr(&ea, deskusable(e, v.scratch)), "0");
        expect(t, "parnote.pipe.present.offer", deskoffer(e, v.scratch), "none");
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":1,\"active\":false}");
        expect(t, "parnote.pipe.studio_off", istr(&ea, e->parnote_wallet_active), "1");
        os_remove(v.os, ea, pipe);
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":2,\"active\":false}");
        expect(t, "parnote.pipe.gone", istr(&ea, deskusable(e, v.scratch)), "1");
        e->parnote_pipe = {};  // the user's SID unknown: fail closed
        expect(t, "parnote.pipe.unknown", istr(&ea, deskusable(e, v.scratch)), "0");
        e->parnote_pipe_watch = 0;  // POSIX: no pipe to watch
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":3,\"active\":false}");
        expect(t, "parnote.pipe.posix", istr(&ea, deskusable(e, v.scratch)), "1");
        // The platform's own answer, simulated by the test platform
        addenv(v.os, &ea, concat(&ea, "PROSPERO_TEST_WALLETD_PIPE=", pipe));
        expect(t, "parnote.pipe.name", os_walletd_pipe(v.os, &ea), pipe);
        expect(t, "parnote.pipe.os.absent", istr(&ea, os_pipe_exists(v.os, v.scratch, pipe)), "0");
        os_write(v.os, ea, pipe, "");
        expect(t, "parnote.pipe.os.present", istr(&ea, os_pipe_exists(v.os, v.scratch, pipe)), "1");
    }

    // 4. Env stripping for PARNOTE_* and [desktop] offer default + wallet lock
    {
        Str inherited[] = {"PATH=/usr/bin", "PARNOTE_SECRET_KEY=abc",
                           "PARNOTE_WALLET_PASS=xyz", "HOME=/home/u"};
        Slice<Str> env = shellenv(
            a, {inherited, countof(inherited), countof(inherited)}, 0, {});
        b32 has_parnote = 0, has_home = 0;
        for (iz i = 0; i < env.len; i++) {
            has_parnote |= startswith(env[i], "PARNOTE_");
            has_home    |= env[i] == "HOME=/home/u";
        }
        expect(t, "parnote.env.strip", istr(a, !has_parnote && has_home), "1");

        CfgKey *dk = cfgkey("desktop", "offer");
        expect(t, "parnote.desktop.default", dk ? dk->dflt : Str{}, "none");

        Engine e = {};
        e.parnote_wallet_active = 1;
        expect(t, "parnote.desktop.lock.offer", deskoffer(&e, *a), "none");
        expect(t, "parnote.desktop.lock.usable", istr(a, deskusable(&e, *a)), "0");
    }

    // 6. walletd framing: a u32 big-endian length, 1 to 65536 bytes, a
    // bad header refused from its four bytes alone
    {
        Str  f   = parnote_frame_encode(a, "{\"v\":1}");
        Str  got = {};
        iz   used = 0;
        expect(t, "parnote.frame.encode", istr(a, f.len==11 && f.data[0]==0 && f.data[3]==7), "1");
        expect(t, "parnote.frame.need.header",
               istr(a, parnote_frame_next(f.data, 3, &got, &used)), istr(a, PFRAME_NEED));
        expect(t, "parnote.frame.need.body",
               istr(a, parnote_frame_next(f.data, 10, &got, &used)), istr(a, PFRAME_NEED));
        expect(t, "parnote.frame.ok",
               istr(a, parnote_frame_next(f.data, f.len, &got, &used)), istr(a, PFRAME_OK));
        expect(t, "parnote.frame.payload", got, "{\"v\":1}");
        expect(t, "parnote.frame.used", istr(a, used), "11");
        u8 empty[4] = {0, 0, 0, 0};
        u8 big[4]   = {0, 1, 0, 1};
        u8 max[4]   = {0, 1, 0, 0};
        expect(t, "parnote.frame.empty",
               istr(a, parnote_frame_next(empty, 4, &got, &used)), istr(a, PFRAME_EMPTY));
        expect(t, "parnote.frame.oversized",
               istr(a, parnote_frame_next(big, 4, &got, &used)), istr(a, PFRAME_OVERSIZED));
        expect(t, "parnote.frame.max.waits",
               istr(a, parnote_frame_next(max, 4, &got, &used)), istr(a, PFRAME_NEED));
        Str huge = {alloc<u8>(a, PIPC_MAXFRAME+1), PIPC_MAXFRAME+1};
        expect(t, "parnote.frame.encode.oversized",
               istr(a, parnote_frame_encode(a, huge).len), "0");
        expect(t, "parnote.frame.encode.max",
               istr(a, parnote_frame_encode(a, takehead(huge, PIPC_MAXFRAME)).len),
               istr(a, PIPC_MAXFRAME + 4));
        expect(t, "parnote.frame.encode.empty", istr(a, parnote_frame_encode(a, {}).len), "0");
    }

    // 7. JCS and the summary digest, byte for byte with walletd: its
    // pinned vector (intent.rs digest_vector), then a summary walletd's
    // own Summary::digest and confirm_code were run on (nested objects,
    // escapes, non-ASCII, negative numbers), and what has no form
    {
        JsonDoc d   = jsonparse(a, "{\"pair\":\"zephyr:ZPH\",\"amount_in\":\"1000000000\"}");
        Str     jcs = {};
        expect(t, "parnote.jcs.pinned.ok", istr(a, parnote_jcs(a, d.root, &jcs)), "1");
        expect(t, "parnote.jcs.pinned", jcs, "{\"amount_in\":\"1000000000\",\"pair\":\"zephyr:ZPH\"}");
        Str dg = parnote_summary_digest(a, jcs);
        expect(t, "parnote.digest.pinned", dg,
               "bde0ed5233fce370f4c0b9fcf1e9a1b287ff49d321113a0716239032c726b7d9");
        char code[7] = {};
        parnote_confirm_code(dg, code);
        expect(t, "parnote.code.pinned", parnote_cstr(code), "879344");

        d = jsonparse(a,
            R"({"intent_id":"0123456789abcdef0123456789abcdef","pair":"zephyr:ZPH",)"
            R"("direction":"sol_to_zph","amount_in":"1000000000","min_out":"49000000000000",)"
            R"("quoted_out":"49786400422025","max_slippage_bps":100,)"
            R"("maker_id":"4Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4",)"
            R"("quote_id":"a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0","node_a":{"top_hash":"07","height":1200},)"
            R"("node_b":{"height":1201,"top_hash":"07"},"note":"tab\there \"q\" \\ \u0001 \u00e9",)"
            R"("list":[1,-2,true,null],"created_at_ms":1796350000000,"expires_at_ms":1796350120000})");
        parnote_jcs(a, d.root, &jcs);
        expect(t, "parnote.jcs.walletd", jcs,
               R"({"amount_in":"1000000000","created_at_ms":1796350000000,"direction":"sol_to_zph",)"
               R"("expires_at_ms":1796350120000,"intent_id":"0123456789abcdef0123456789abcdef",)"
               R"("list":[1,-2,true,null],"maker_id":"4Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4",)"
               R"("max_slippage_bps":100,"min_out":"49000000000000","node_a":{"height":1200,"top_hash":"07"},)"
               R"("node_b":{"height":1201,"top_hash":"07"},"note":"tab\there \"q\" \\ \u0001 )"
               "\xc3\xa9"
               R"(","pair":"zephyr:ZPH","quote_id":"a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0",)"
               R"("quoted_out":"49786400422025"})");
        dg = parnote_summary_digest(a, jcs);
        expect(t, "parnote.digest.walletd", dg,
               "84d2d2c660dcd617a8fdcd59482b4afeab2216b1a3b959738ea6ec2a18a9ddb5");
        parnote_confirm_code(dg, code);
        expect(t, "parnote.code.walletd", parnote_cstr(code), "168343");

        Str zero = "0000000000000000000000000000000000000000000000000000000000000000";
        parnote_confirm_code(zero, code);
        expect(t, "parnote.code.zero", parnote_cstr(code), "000000");
        Str seven = "000000000012d687000000000000000000000000000000000000000000000000";
        parnote_confirm_code(seven, code);
        expect(t, "parnote.code.mod", parnote_cstr(code), "234567");
        expect(t, "parnote.code.upper",
               istr(a, parnote_confirm_code("ABCDEF0000000000000000000000000000000000000000000000000000000000", code)), "0");

        Str nope[] = {"{\"a\":1.5}", "{\"a\":1e3}", "{\"a\":-0}", "{\"a\":1,\"a\":2}",
                      "{\"\\u00e9\":1}", "{\"a\":{\"b\":1,\"b\":1}}"};
        for (iz i = 0; i < countof(nope); i++) {
            JsonDoc nd = jsonparse(a, nope[i]);
            expect(t, concat(a, "parnote.jcs.refuses.", nope[i]),
                   istr(a, nd.ok && parnote_jcs(a, nd.root, &jcs)), "0");
        }
    }

    // 8. Amounts as the wire has them, exactly, never through a float
    {
        char out[24];
        struct { char const *in; i32 dec; char const *want; } cases[] = {
            {"1",           9,  "1000000000"},
            {"1.5",         9,  "1500000000"},
            {" 0.000000001", 9, "1"},
            {"2.5",         12, "2500000000000"},
            {".5",          9,  "500000000"},
            {"0.0000000001", 9, ""},
            {"0",           9,  ""},
            {"-1",          9,  ""},
            {"1e9",         9,  ""},
            {"1.2.3",       9,  ""},
            {"99999999999", 9,  ""},
        };
        for (iz i = 0; i < countof(cases); i++) {
            b32 ok = parnote_amount_atomic(parnote_cstr(cases[i].in), cases[i].dec, out, sizeof(out));
            expect(t, concat(a, "parnote.amount.", parnote_cstr(cases[i].in)),
                   ok ? parnote_cstr(out) : Str(""), parnote_cstr(cases[i].want));
        }
        expect(t, "parnote.minout", istr(a, parnote_min_out(1000000.0, 100)), "990000");
        expect(t, "parnote.minout.none", istr(a, parnote_min_out(0.0, 100)), "0");
        expect(t, "parnote.base58", istr(a, parnote_isbase58("4Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4")), "1");
        expect(t, "parnote.base58.bad", istr(a, parnote_isbase58("0Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4")), "0");
    }

    // 9. The runtime wallet lock (WP5): wallet.lock turns the engine's
    // desktop tool off while walletd's session is open, and back on once
    // it is locked or gone, but never past PARNOTE_WALLET_ACTIVE=1
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=1");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<16, 0, 0);
        expect(t, "parnote.walletlock.before", deskoffer(e, v.scratch), "all");
        expect(t, "parnote.walletlock.before.usable", istr(&ea, deskusable(e, v.scratch)), "1");
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":1,\"active\":true}");
        expect(t, "parnote.walletlock.on", istr(&ea, e->parnote_wallet_active), "1");
        expect(t, "parnote.walletlock.on.offer", deskoffer(e, v.scratch), "none");
        expect(t, "parnote.walletlock.on.usable", istr(&ea, deskusable(e, v.scratch)), "0");
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":2,\"active\":false}");
        expect(t, "parnote.walletlock.off", istr(&ea, e->parnote_wallet_active), "0");
        expect(t, "parnote.walletlock.off.offer", deskoffer(e, v.scratch), "all");
        expect(t, "parnote.walletlock.off.usable", istr(&ea, deskusable(e, v.scratch)), "1");
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":3,\"active\":1}");
        expect(t, "parnote.walletlock.typed", istr(&ea, e->parnote_wallet_active), "0");
        Mail m = mailtake(e->out);
        Str  replies = {};
        for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
            replies = concat(&ea, replies, r.data);
        }
        expect(t, "parnote.walletlock.replies.ok", istr(&ea, find(replies, "\"ok\":1") >= 0), "1");
        expect(t, "parnote.walletlock.replies.err",
               istr(&ea, find(replies, "wallet.lock needs active") >= 0), "1");
        e->parnote_wallet_env = 1;
        parnote_walletlock(e, v.scratch, 0);
        expect(t, "parnote.walletlock.env.sticky", istr(&ea, e->parnote_wallet_active), "1");
        e->parnote_wallet_env = 0;
        parnote_walletlock(e, v.scratch, 0);

        // What Studio tells the engine follows walletd's session: open
        // while connected and not known to be locked, closed when walletd
        // says it is locked, and when the connection ends
        ParnoteWalletd w = {};
        w.torseq  = -1;
        w.current = -1;
        expect(t, "parnote.session.off", istr(&ea, parnote_wd_session(&w)), "0");
        w.phase = PWD_HELLO;
        expect(t, "parnote.session.unknown", istr(&ea, parnote_wd_session(&w)), "1");
        w.lockknown = 1;
        w.locked    = 1;
        expect(t, "parnote.session.locked", istr(&ea, parnote_wd_session(&w)), "0");
        w.locked = 0;
        parnote_walletlock(e, v.scratch, parnote_wd_session(&w));
        expect(t, "parnote.session.desktop.blocked", istr(&ea, deskusable(e, v.scratch)), "0");
        parnote_wd_end(&w, Str("\x01"));
        expect(t, "parnote.session.ended", istr(&ea, parnote_wd_session(&w)), "0");
        expect(t, "parnote.session.ended.why", parnote_cstr(w.err), "walletd closed the connection");
        parnote_walletlock(e, v.scratch, parnote_wd_session(&w));
        expect(t, "parnote.session.desktop.restored", istr(&ea, deskusable(e, v.scratch)), "1");
    }

    // 9b. The deskrun TOCTOU (WP5): a desktop action asked about BEFORE
    // wallet.lock engages and approved AFTER it engages is refused by
    // deskrun, where every desktop action starts: no helper is started,
    // and the call ends denied with the wallet lock's reason
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\nask = true\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=[\"/nonexistent/parnote-test-helper\"]");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<18, 0, 0);
        os_mkdirs(v.os, ea, "/s");
        Session *s = alloc<Session>(&ea);
        s->e        = e;
        s->perm     = carve(&ea, 1<<18);
        s->sid      = "toctou";
        s->dir      = "/s";
        s->cwd      = "/s";
        s->attended = 1;
        s->log      = logopen(v.os, &ea, v.scratch, "/s/events.jsonl", "toctou", 1<<20);
        Block c = {};
        c.id   = "d1";
        c.name = "desktop";
        c.args = "{\"action\":\"screenshot\"}";
        s->calls   = push(&ea, s->calls, c);
        s->callidx = 0;

        // Asked while no walletd session holds the lock
        expect(t, "parnote.toctou.unlocked", istr(&ea, deskusable(e, v.scratch)), "1");
        Args args = parseargs(&v.scratch, TOOL_DESKTOP, c.args, s->te.edit);
        b32  done = deskcall(s, v.scratch, &args.desk);
        expect(t, "parnote.toctou.asked", istr(&ea, !done && s->ask.tool==TOOL_DESKTOP), "1");
        expect(t, "parnote.toctou.waiting", istr(&ea, s->callidx), "0");

        // walletd's session opens meanwhile
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":1,\"active\":true}");
        expect(t, "parnote.toctou.locked", istr(&ea, e->parnote_wallet_active), "1");

        // The user approves the ask after the lock engaged
        resolve(s, v.scratch, 1, DENY_USER, {});
        expect(t, "parnote.toctou.ended", istr(&ea, s->callidx), "1");
        expect(t, "parnote.toctou.nohelper", istr(&ea, s->desk.proc != 0), "0");
        Mail m   = mailtake(e->out);
        Str  out = {};
        for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
            out = concat(&ea, out, r.data);
        }
        iz end = find(out, "\"ev\":\"tool.end\"");
        expect(t, "parnote.toctou.toolend", istr(&ea, end >= 0), "1");
        Str tail = end >= 0 ? cuthead(out, end) : Str{};
        expect(t, "parnote.toctou.denied", istr(&ea, find(tail, "\"status\":\"denied\"") >= 0), "1");
        expect(t, "parnote.toctou.reason",
               istr(&ea, find(tail, "disabled while a Parnote wallet or maker session is active") >= 0), "1");
        expect(t, "parnote.toctou.allowed.answer",
               istr(&ea, find(out, "\"decision\":\"allow\"") >= 0), "1");
        expect(t, "parnote.toctou.noshot", istr(&ea, s->desk.shot.ok), "0");
    }

    // 9c. WP8 P0: wallet.lock fails CLOSED in the Engine itself. With a
    // walletd socket on disk (live or stale), the desktop tool is off in
    // a headless engine no Studio ever told anything, and Studio's
    // active:false (its connection down, at E_CAPACITY, in backoff, every
    // Parnote pane hidden) never lifts it; Studio's own decision agrees
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=1");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<16, 0, 0);
        Str sock = "/h/.local/share/parnote/run/walletd.sock";
        e->parnote_socks = push(&ea, e->parnote_socks, sock);
        expect(t, "parnote.lockfc.nosock", istr(&ea, deskusable(e, v.scratch)), "1");
        os_mkdirs(v.os, ea, "/h/.local/share/parnote/run");
        os_write(v.os, ea, sock, "");  // a stale socket left by a crashed walletd
        expect(t, "parnote.lockfc.headless.usable", istr(&ea, deskusable(e, v.scratch)), "0");
        expect(t, "parnote.lockfc.headless.offer", deskoffer(e, v.scratch), "none");
        expect(t, "parnote.lockfc.headless.active", istr(&ea, e->parnote_wallet_active), "1");
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":1,\"active\":false}");
        expect(t, "parnote.lockfc.studio_off.active", istr(&ea, e->parnote_wallet_active), "1");
        expect(t, "parnote.lockfc.studio_off.usable", istr(&ea, deskusable(e, v.scratch)), "0");
        os_remove(v.os, ea, sock);  // walletd gone, its socket with it
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":2,\"active\":false}");
        expect(t, "parnote.lockfc.gone.active", istr(&ea, e->parnote_wallet_active), "0");
        expect(t, "parnote.lockfc.gone.usable", istr(&ea, deskusable(e, v.scratch)), "1");

        // Studio's decision: engaged with the socket on disk whatever the
        // connection does, and while connected whatever walletd says
        // parnote_lock_want takes no pane visibility at all: hidden panes,
        // Contributor mode and a headless engine decide alike
        ParnoteWalletd  wd = {};
        ParnoteWalletd *w  = &wd;
        w->torseq  = -1;
        w->current = -1;
        expect(t, "parnote.lockfc.want.stale", istr(&ea, parnote_lock_want(w, 1)), "1");
        expect(t, "parnote.lockfc.want.none", istr(&ea, parnote_lock_want(w, 0)), "0");
        w->phase     = PWD_READY;
        w->lockknown = 1;
        w->locked    = 1;
        expect(t, "parnote.lockfc.want.locked_but_there", istr(&ea, parnote_lock_want(w, 0)), "1");
        Os *gos = newos(&ea, 1<<16);
        parnote_wd_frame(w, gos, v.scratch,
                         R"({"v":1,"id":0,"err":{"code":"E_CAPACITY","detail":{"table":"connections","limit":16}}})", 1);
        parnote_wd_end(w, Str("\x01"));  // disconnected, now in backoff
        w->nextretry = 30000000;
        expect(t, "parnote.lockfc.want.disconnected.sock", istr(&ea, parnote_lock_want(w, 1)), "1");
        expect(t, "parnote.lockfc.want.disconnected.nosock", istr(&ea, parnote_lock_want(w, 0)), "0");

    }

    // 9d. WP8 P1: a desktop helper already running is killed at once when
    // the wallet lock engages, by wallet.lock or by its first record after
    // a walletd socket appears
    {
        Arena  ea = t->perm;
        CfgEnv v  = newcfgenv(&ea);
        os_write(v.os, ea, "/r/h.ini", "[desktop]\noffer = all\n");
        addenv(v.os, &ea, "PROSPERO_TEST_DESKTOP=1");
        Engine *e = alloc<Engine>(&ea);
        e->os  = v.os;
        e->cfg = newconfig(v.os, &ea, v.scratch, "/r/h.ini", 0);
        e->ini = e->cfg->ini;
        e->out = newmailbox(&ea, 1<<18, 0, 0);
        os_mkdirs(v.os, ea, "/s");
        Session *s = alloc<Session>(&ea);
        s->e        = e;
        s->perm     = carve(&ea, 1<<18);
        s->sid      = "deskkill";
        s->dir      = "/s";
        s->outdir   = "/s";
        s->cwd      = "/s";
        s->attended = 1;
        s->log      = logopen(v.os, &ea, v.scratch, "/s/events.jsonl", "deskkill", 1<<20);
        Block c = {};
        c.id   = "d1";
        c.name = "desktop";
        c.args = "{\"action\":\"screenshot\"}";
        s->calls   = push(&ea, s->calls, c);
        s->callidx = 0;
        e->sessions = s;
        // A helper already running, between calls (the test platform runs
        // no processes: a stand-in handle, which its os_kill and
        // os_procfree ignore; a call waiting on the helper is ended by
        // deskbroke as every helper failure is)
        s->desk.proc  = (Proc *)alloc<u8>(&ea, 64);
        s->desk.id    = 41;
        s->desk.hello = 1;
        s->desk.busy  = 0;
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":1,\"active\":true}");
        expect(t, "parnote.deskkill.lock.proc", istr(&ea, s->desk.proc != 0), "0");
        expect(t, "parnote.deskkill.lock.id", istr(&ea, s->desk.id), "0");
        expect(t, "parnote.deskkill.lock.hello", istr(&ea, s->desk.hello), "0");
        expect(t, "parnote.deskkill.lock.records", istr(&ea, deskbyid(e, 41) != 0), "0");

        // The socket path: an idle helper, the lock off, then walletd.sock
        // appears; the helper's next record kills it, whatever it says
        command(e, v.scratch, "{\"cmd\":\"wallet.lock\",\"id\":2,\"active\":false}");
        Str sock = "/h/.local/share/parnote/run/walletd.sock";
        e->parnote_socks = push(&ea, e->parnote_socks, sock);
        s->desk.proc  = (Proc *)alloc<u8>(&ea, 64);
        s->desk.id    = 42;
        s->desk.hello = 1;
        s->desk.busy  = 0;
        expect(t, "parnote.deskkill.sock.before", istr(&ea, e->parnote_wallet_active), "0");
        os_write(v.os, ea, sock, "");
        Record rec = {};
        rec.type = PROC_DATA;
        rec.id   = 42;
        rec.data = "prospero-desktop reply";
        rec.ok   = 1;
        deskrecord(s, v.scratch, rec);
        expect(t, "parnote.deskkill.sock.proc", istr(&ea, s->desk.proc != 0), "0");
        expect(t, "parnote.deskkill.sock.active", istr(&ea, e->parnote_wallet_active), "1");
    }

    // 9e. WP8 P0: a swap walletd resumed from its WAL stays visible:
    // swap.status with state confirmed and reason resumed_from_wal checks
    // out with the code walletd recomputed, and without any code at all
    {
        Os            *os = newos(&t->perm, 1<<16);
        Arena          ea = t->perm;
        ParnoteWalletd w  = {};
        w.phase   = PWD_READY;
        w.torseq  = -1;
        w.current = -1;
        Str summary = R"({"intent_id":"0123456789abcdef0123456789abcdef","pair":"zephyr:ZPH",)"
                      R"("direction":"sol_to_zph","amount_in":"1000000000","min_out":"49000000000000",)"
                      R"("quoted_out":"49786400422025","max_slippage_bps":100,)"
                      R"("maker_id":"4Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4",)"
                      R"("quote_id":"a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0","node_a":{"top_hash":"07","height":1200},)"
                      R"("node_b":{"height":1201,"top_hash":"07"},"note":"tab\there \"q\" \\ \u0001 \u00e9",)"
                      R"("list":[1,-2,true,null],"created_at_ms":1796350000000,"expires_at_ms":1796350120000})";
        Str dg = "84d2d2c660dcd617a8fdcd59482b4afeab2216b1a3b959738ea6ec2a18a9ddb5";
        for (i32 variant = 0; variant < 3; variant++) {
            Str code = variant==0 ? Str("\"168343\"") : variant==1 ? Str("null") : Str("\"000000\"");
            w = {};
            w.phase   = PWD_READY;
            w.torseq  = -1;
            w.current = -1;
            w.pend[0] = {9, PREQ_SWAPSTATUS, "0123456789abcdef0123456789abcdef"};
            Str f = concat(&ea, concat(&ea, R"({"v":1,"id":9,"ok":{"intent_id":"0123456789abcdef0123456789abcdef",)"
                                        R"("state":"confirmed","reason":"resumed_from_wal","summary":)", summary),
                           concat(&ea, concat(&ea, R"(,"summary_digest":")", dg),
                                  concat(&ea, concat(&ea, R"(","confirm_code":)", code),
                                         R"(,"escrow":{"phase":"waiting","state":null,"reason":"waiting_for_tor","at_ms":1}}})")));
            parnote_wd_frame(&w, os, ea, f, 1);
            Str name = concat(&ea, "parnote.resumed.visible.", istr(&ea, variant));
            // A wrong code is still refused; a recomputed or absent one is shown
            expect(t, name, istr(&ea, w.nswaps), variant==2 ? "0" : "1");
            if (variant < 2 && w.nswaps) {
                expect(t, concat(&ea, name, ".code"), parnote_cstr(w.swaps[0].code), "168343");
                expect(t, concat(&ea, name, ".state"), parnote_cstr(w.swaps[0].state), "confirmed");
                expect(t, concat(&ea, name, ".event"), parnote_cstr(w.swaps[0].events[0].state), "resumed");
            }
        }
    }

    // 9f. WP8: labels built from a Str (not NUL-terminated) are copied
    // with their length before ImGui reads them as C strings
    {
        Arena ea = t->perm;
        u8    raw[8] = {'T', 'o', 'r', 'X', 'X', 'X', 'X', 'X'};  // no NUL after "Tor"
        char const *z = parnote_z(&ea, Str(raw, 3));
        expect(t, "parnote.zlabel", parnote_cstr(z), "Tor");
        expect(t, "parnote.zlabel.empty", parnote_cstr(parnote_z(&ea, Str{})), "");
    }

    // 9g. M3-15: the Windows reader's decision after a read, on every
    // platform. A send that failed sets the (manual reset) stop event
    // without closing: the reader must end with an I/O error, never take
    // the cancelled read as a pump timeout and spin
    {
        expect(t, "parnote.readend.closing", istr(a, parnote_ipc_readend(1, 1, 0, PIPC_ERR_ABORTED)), "-1");
        expect(t, "parnote.readend.closing.ok", istr(a, parnote_ipc_readend(1, 0, 1, 0)), "-1");
        expect(t, "parnote.readend.broken.cancelled",
               istr(a, parnote_ipc_readend(0, 1, 0, PIPC_ERR_ABORTED)), istr(a, PIPC_END_IOERR));
        expect(t, "parnote.readend.broken.delivered",
               istr(a, parnote_ipc_readend(0, 1, 1, 0)), istr(a, PIPC_END_IOERR));
        expect(t, "parnote.readend.timeout", istr(a, parnote_ipc_readend(0, 0, 0, PIPC_ERR_ABORTED)), "0");
        expect(t, "parnote.readend.delivered", istr(a, parnote_ipc_readend(0, 0, 1, 0)), "0");
        expect(t, "parnote.readend.eof",
               istr(a, parnote_ipc_readend(0, 0, 0, PIPC_ERR_BROKEN)), istr(a, PIPC_END_EOF));
        expect(t, "parnote.readend.notconnected",
               istr(a, parnote_ipc_readend(0, 0, 0, PIPC_ERR_NOT_CONNECTED)), istr(a, PIPC_END_EOF));
        expect(t, "parnote.readend.ioerr", istr(a, parnote_ipc_readend(0, 0, 0, 5)), istr(a, PIPC_END_IOERR));
    }

    #if !defined(_WIN32)
    // 10. The socket transport against a fake walletd on a real socket
    {
        Arena    sa = t->perm;
        Os      *os = newos(&sa, 1<<16);
        Mailbox *mb = newmailbox(&sa, 1<<18, 0, 0);
        char     err[160];

        // Nobody listening: refused at once, and why
        err[0] = 0;
        ParnoteIpc *none = parnote_ipc_open("/tmp/parnote-ipc-test-none/walletd.sock", mb,
                                            PIPC_REC_FRAME, 1, 0, 0, err, sizeof(err));
        expect(t, "parnote.ipc.none", istr(&sa, none != 0), "0");
        expect(t, "parnote.ipc.none.why", parnote_cstr(err), "walletd is not running");

        // The whole flow, the client pumped on this thread: hello,
        // subscribe (Tor from the snapshot, then its push), status, a
        // prepare checked and shown, its confirmation pushed twice and
        // recorded once, its escrow from swap.status, a lying prepare
        // refused and cancelled, then an oversized frame ending it all
        FakeWdRun run;
        fakewd_start(&run, &sa, FAKEWD_FLOW);
        ParnoteWalletd w = {};
        w.torseq     = -1;
        w.current    = -1;
        w.ipc = parnote_ipc_open(parnote_cstr(run.path), mb, PIPC_REC_FRAME, 1, 0, 0,
                                 err, sizeof(err));
        expect(t, "parnote.ipc.open", istr(&sa, run.ok && w.ipc != 0), "1");
        if (w.ipc) {
            Arena fa = carve(&sa, 1<<20);
            parnote_wd_connected(&w, os, fa);
            expect(t, "parnote.ipc.session.connecting", istr(&sa, parnote_wd_session(&w)), "1");
            fakewd_pump(w.ipc, mb, &w, os, fa);  // hello's ok
            expect(t, "parnote.ipc.hello", parnote_cstr(w.network), "devnet");
            expect(t, "parnote.ipc.hello.unlocked",
                   istr(&sa, w.lockknown && !w.locked && parnote_wd_session(&w)), "1");
            for (i32 i = 0; i < 4 && (w.phase!=PWD_READY || w.tor!=PTOR_READY); i++) {
                fakewd_pump(w.ipc, mb, &w, os, fa);
            }
            expect(t, "parnote.ipc.ready", istr(&sa, w.phase), istr(&sa, PWD_READY));
            expect(t, "parnote.ipc.tor", parnote_tornames[w.tor], "READY");
            expect(t, "parnote.ipc.torseq", istr(&sa, w.torseq), "1");
            fakewd_pump(w.ipc, mb, &w, os, fa);  // status

            ParnotePrepareReq req = {};
            parnote_copy_cstr(req.pair, sizeof(req.pair), "zephyr:ZPH");
            parnote_copy_cstr(req.direction, sizeof(req.direction), "sol_to_zph");
            parnote_copy_cstr(req.amount_in, sizeof(req.amount_in), "1000000000");
            parnote_copy_cstr(req.min_out, sizeof(req.min_out), "49000000000000");
            parnote_copy_cstr(req.maker_id, sizeof(req.maker_id),
                              "4Ss5JMkXAD9Z7cktFEdrqeMuT6jGMF1pVozTyPHZ6zT4");
            parnote_copy_cstr(req.quote_id, sizeof(req.quote_id), "a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0");
            req.max_slippage_bps = 100;
            expect(t, "parnote.ipc.prepwhy", parnote_wd_prepwhy(&w, &req), "");
            expect(t, "parnote.ipc.prepare.sent", istr(&sa, parnote_wd_prepare(&w, os, fa, &req)), "1");
            fakewd_pump(w.ipc, mb, &w, os, fa);
            expect(t, "parnote.ipc.prepare.shown", istr(&sa, w.current), "0");
            expect(t, "parnote.ipc.prepare.err", parnote_cstr(w.preperr), "");
            ParnoteSwap *s = w.nswaps ? &w.swaps[0] : 0;
            expect(t, "parnote.ipc.prepare.code", istr(&sa, s && __builtin_strlen(s->code)==6), "1");
            for (i32 i = 0; i < 4 && s && !s->escrowlen; i++) {
                fakewd_pump(w.ipc, mb, &w, os, fa);
            }
            expect(t, "parnote.ipc.pushed.state", s ? parnote_cstr(s->state) : Str{}, "confirmed");
            i32 confirmed = 0;
            for (i32 i = 0; s && i < s->nevents; i++) {
                confirmed += parnote_cstr(s->events[i].state) == "confirmed";
            }
            expect(t, "parnote.ipc.pushed.once", istr(&sa, confirmed), "1");
            expect(t, "parnote.ipc.escrow",
                   istr(&sa, s && s->nevents && parnote_cstr(s->events[s->nevents-1].state)=="Open"), "1");

            parnote_wd_prepare(&w, os, fa, &req);
            fakewd_pump(w.ipc, mb, &w, os, fa);
            expect(t, "parnote.ipc.lie.refused", parnote_cstr(w.prepcode), "STUDIO_REFUSED");
            expect(t, "parnote.ipc.lie.why", parnote_cstr(w.preperr),
                   "Refused, not shown: Studio's summary digest disagrees with walletd's");
            expect(t, "parnote.ipc.lie.notshown", istr(&sa, w.nswaps), "1");
            i32 end = 0;
            for (i32 i = 0; i < 4 && !end; i++) {
                end = fakewd_pump(w.ipc, mb, &w, os, fa);
            }
            expect(t, "parnote.ipc.oversized", istr(&sa, end), istr(&sa, PIPC_END_OVERSIZED));
            parnote_wd_end(&w, Str((u8 *)&end, 1));
            expect(t, "parnote.ipc.ended.pill", parnote_tornames[w.tor], "NO WALLETD");
            expect(t, "parnote.ipc.ended.session", istr(&sa, parnote_wd_session(&w)), "0");
        }
        fakewd_stop(&run);
        expect(t, "parnote.ipc.fake.fail", parnote_cstr(run.f.fail), "");
        expect(t, "parnote.ipc.fake.seen", parnote_cstr(run.f.seen),
               "hello subscribe status swap.prepare swap.status swap.prepare swap.cancel ");

        // The reader thread: three frames in one burst, the last the
        // largest allowed, then walletd's EOF, all through the mailbox
        // once the thread is done
        fakewd_start(&run, &sa, FAKEWD_BURST);
        i32 done = 0;
        ParnoteIpc *c = parnote_ipc_open(parnote_cstr(run.path), mb, 10, 7, 1, &done,
                                         err, sizeof(err));
        expect(t, "parnote.ipc.thread.open", istr(&sa, c != 0), "1");
        for (i32 i = 0; i < 5000 && !__atomic_load_n(&done, __ATOMIC_ACQUIRE); i++) {
            fakewd_nap();
        }
        expect(t, "parnote.ipc.thread.done", istr(&sa, __atomic_load_n(&done, __ATOMIC_ACQUIRE)), "1");
        Mail m = mailtake(mb);
        Buf  seen(&sa, 128);
        for (Record r = mailnext(&m); r.ok; r = mailnext(&m)) {
            print(&seen, (i64)r.type);
            print(&seen, ":");
            print(&seen, (i64)r.id);
            print(&seen, ":");
            print(&seen, r.type==10 ? (i64)r.data.len : (i64)r.data[0]);
            print(&seen, " ");
        }
        expect(t, "parnote.ipc.thread.records", finish(&seen),
               "10:7:60 10:7:62 10:7:65536 11:7:1 ");
        parnote_ipc_close(c);
        fakewd_stop(&run);

        // Closing wakes a reader blocked on a silent walletd, which then
        // posts nothing and exits
        fakewd_start(&run, &sa, FAKEWD_HOLD);
        done = 0;
        c = parnote_ipc_open(parnote_cstr(run.path), mb, 10, 8, 1, &done, err, sizeof(err));
        for (i32 i = 0; i < 20; i++) {
            fakewd_nap();
        }
        expect(t, "parnote.ipc.hold.idle", istr(&sa, __atomic_load_n(&done, __ATOMIC_ACQUIRE)), "0");
        parnote_ipc_close(c);
        for (i32 i = 0; i < 5000 && !__atomic_load_n(&done, __ATOMIC_ACQUIRE); i++) {
            fakewd_nap();
        }
        expect(t, "parnote.ipc.hold.closed", istr(&sa, __atomic_load_n(&done, __ATOMIC_ACQUIRE)), "1");
        m = mailtake(mb);
        expect(t, "parnote.ipc.hold.quiet", istr(&sa, m.len), "0");
        fakewd_stop(&run);

        // A zero-length frame ends the connection
        fakewd_start(&run, &sa, FAKEWD_EMPTY);
        c = parnote_ipc_open(parnote_cstr(run.path), mb, 10, 9, 0, 0, err, sizeof(err));
        i32 r = 0;
        for (i32 i = 0; i < 50 && !r; i++) {
            r = c ? parnote_ipc_pump(c, 100) : -1;
        }
        expect(t, "parnote.ipc.empty", istr(&sa, r), istr(&sa, PIPC_END_EMPTY));
        parnote_ipc_close(c);
        fakewd_stop(&run);
    }
    #endif

    #if PROSPERO_GUI
    // 5. Pane / view table consistency and presets
    {
        expect(t, "parnote.pane.count_bound", istr(a, PANE_COUNT <= 32), "1");
        expect(t, "parnote.pane.names_match",
               istr(a, countof(panenames) == countof(viewnames)), "1");
        expect(t, "parnote.pane.telemetry",
               concat(a, panestr(PANE_TELEMETRY), concat(a, "/", viewnames[PANE_TELEMETRY])),
               "Telemetry/telemetry");
        expect(t, "parnote.pane.maker",
               concat(a, panestr(PANE_MAKER), concat(a, "/", viewnames[PANE_MAKER])),
               "Maker/maker");
        expect(t, "parnote.pane.swap",
               concat(a, panestr(PANE_SWAP), concat(a, "/", viewnames[PANE_SWAP])),
               "Swap/swap");
        expect(t, "parnote.pane.inspector",
               concat(a, panestr(PANE_INSPECTOR), concat(a, "/", viewnames[PANE_INSPECTOR])),
               "Inspector/inspector");
        expect(t, "parnote.pane.inspector.hidden", istr(a, panehidden(PANE_INSPECTOR)), "1");
        DockLayout taker = dockpreset(PRESET_TAKER);
        expect(t, "parnote.preset.taker.layout", dockstr(a, &taker),
               "Shown=Telemetry,Swap,Inspector\n"
               "Split=X,0.62\n"
               "Center=*Swap,Maker,Transcript,Prompt,Sessions,Todo,Plan,Changes,Jobs,Log,"
               "Terminal,Files,Hosts,Permissions,Settings,Help\n"
               "Split=Y,0.5\n"
               "Tabs=Telemetry\n"
               "Tabs=Inspector\n");
        DockLayout maker = dockpreset(PRESET_MAKER);
        expect(t, "parnote.preset.maker.tabs",
               istr(a, find(dockstr(a, &maker), "Split=X,0.65\n") >= 0 &&
                       find(dockstr(a, &maker), "Tabs=*Telemetry,Inspector\n") >= 0), "1");
        DockLayout contrib = dockpreset(PRESET_CONTRIBUTOR);
        expect(t, "parnote.preset.contributor.tabs",
               istr(a, find(dockstr(a, &contrib), "Tabs=*Jobs,Log,Telemetry,Inspector,Help,Hosts\n") >= 0), "1");
        expect(t, "parnote.preset.taker", presetnames[PRESET_TAKER], "Taker");
        expect(t, "parnote.preset.maker", presetnames[PRESET_MAKER], "Maker");
        expect(t, "parnote.preset.contributor", presetnames[PRESET_CONTRIBUTOR], "Contributor");
    }
    #endif
}
