// Parnote Studio pure core: JSON telemetry/quote parsers, ring buffers,
// and read-only swap quote preview math. Zero STL, zero exceptions.

enum : i32 {
    PARNOTE_HIST  = 120,
    PARNOTE_PAIRS = 8,
};

// One Zephyr node as walletd last observed it over Tor (telemetry.nodes).
struct ParnoteNodeInfo {
    b32  ok;
    i64  height;
    char top_hash[80];
    char err[128];
    char url[96];
    i64  updated_us;
};

// The pool mirror's /health, as walletd last fetched it over Tor.
struct ParnoteMirrorInfo {
    b32  ok;
    b32  configured;
    i64  slot;
    i64  next_leaf;
    char url[96];
    char err[128];
    i64  updated_us;
};

// Where the telemetry shown came from: nothing yet, a telemetry.nodes
// answer, or one of its refusals.
enum : i32 {
    PARNOTE_TSRC_NONE,
    PARNOTE_TSRC_OK,
    PARNOTE_TSRC_TORDOWN,       // E_TOR_DOWN: walletd sent nothing
    PARNOTE_TSRC_UNCONFIGURED,  // E_NODES_DIVERGED unconfigured
    PARNOTE_TSRC_ERROR,         // any other refusal
};

struct ParnoteTelemetry {
    ParnoteNodeInfo   node_a;
    ParnoteNodeInfo   node_b;
    ParnoteMirrorInfo mirror;
    i32  src;               // PARNOTE_TSRC_*
    char why[160];          // the refusal, as a line
    char agreement[16];     // agree, diverged, unknown
    char agreement_reason[40];
    i64  observed_ms;       // walletd's clock
    i64  sampled_ms;        // the observation the last sample came from
    i64  base_ms;           // the first sample's observation
    i64  max_skew;
    f64 ts[PARNOTE_HIST];
    f64 a_height[PARNOTE_HIST];
    f64 b_height[PARNOTE_HIST];
    i32 count;
};

// status.balances, null until walletd's backends report: never zero
// when unknown.
struct ParnoteBalances {
    b32  known;
    b32  stale;
    i64  observed_ms;
    b32  solknown;
    char sol_address[48];
    char sol_lamports[24];
    b32  zknown;
    char zbackend[24];
    char zephyr[4][24];     // ZPH, ZSD, ZRS, ZYS atomic units
    char solerr[64];
    char zerr[64];
};

struct ParnotePairQuote {
    char pair[32];
    f64  bid_bps;
    f64  ask_bps;
    f64  bid_rate;
    f64  ask_rate;
    f64  min_sol;
    f64  max_sol;
};

struct ParnoteMakerState {
    b32              ok;
    char             maker_id[80];
    char             err[128];
    ParnotePairQuote pairs[PARNOTE_PAIRS];
    i32              npairs;
    f64              spot;
    f64              ma;
    f64              rr_pct;
    f64              bid_bps;
    f64              ask_bps;
    f64              ts[PARNOTE_HIST];
    f64              spot_hist[PARNOTE_HIST];
    f64              ma_hist[PARNOTE_HIST];
    f64              rr_hist[PARNOTE_HIST];
    f64              bid_hist[PARNOTE_HIST];
    f64              ask_hist[PARNOTE_HIST];
    i32              hist_count;
    i64              updated_us;
};

struct ParnoteSwapPreview {
    b32 valid;
    f64 amount;
    f64 bid_rate;
    f64 ask_rate;
    f64 mid_rate;
    f64 out_amount;
    f64 min_out_1pct;
    f64 max_in_1pct;
};

static char const * const parnote_swap_assets[] = {"ZPH", "ZSD", "ZRS", "ZYS"};
static char const * const parnote_swap_labels[] = {
    "SOL <-> ZPH",
    "SOL <-> ZSD",
    "SOL <-> ZRS",
    "SOL <-> ZYS",
};

static void parnote_copy_cstr(char *dst, iz cap, Str s)
{
    if (!dst || cap <= 0) {
        return;
    }
    iz n = s.len < cap - 1 ? s.len : cap - 1;
    if (n > 0 && s.data) {
        __builtin_memcpy(dst, s.data, (uz)n);
    }
    dst[n] = 0;
}

static Str parnote_cstr(char const *s)
{
    return s ? Str{(u8 *)s, (iz)__builtin_strlen(s)} : Str{};
}

// A NUL-terminated copy of s for ImGui's C string labels. A Str is a
// pointer and a length: never assume a NUL byte after its last one
// (concat, JSON slices and copies end wherever the arena goes on).
static char const *parnote_z(Arena *a, Str s)
{
    char *z = alloc<char>(a, s.len + 1);
    if (s.len > 0 && s.data) {
        copybytes(z, s.data, s.len);
    }
    z[s.len] = 0;
    return z;
}

static f64 parnote_json_num(Json *obj, char const *k1, char const *k2, f64 dflt)
{
    Json *v = jsonget(obj, parnote_cstr(k1));
    if (v->type == JSON_MISSING && k2) {
        v = jsonget(obj, parnote_cstr(k2));
    }
    if (v->type == JSON_NUMBER) {
        return jsonfloat(v, dflt);
    }
    if (v->type == JSON_STRING) {
        Float f = parsefloat(jsonstr(v));
        return f.ok ? f.val : dflt;
    }
    return dflt;
}

// A block hash as walletd reports one: exactly 64 lowercase hex digits.
static b32 parnote_ishash64(Str h)
{
    if (h.len != 64) {
        return 0;
    }
    for (iz i = 0; i < h.len; i++) {
        u8 c = h.data[i];
        if (!(c>='0' && c<='9') && !(c>='a' && c<='f')) {
            return 0;
        }
    }
    return 1;
}

// A hash of zeros only: no block at all.
static b32 parnote_iszerohash(Str h)
{
    for (iz i = 0; i < h.len; i++) {
        if (h.data[i] != '0') {
            return 0;
        }
    }
    return 1;
}

// SYNCED only for both nodes answering at the same height above 0 with
// the same, valid top hash. Fails closed: an empty, short, malformed,
// all-zero or differing hash, a height of 0, or a height mismatch, is
// never SYNCED.
static b32 parnote_nodes_synced(ParnoteTelemetry const *t)
{
    if (!t || !t->node_a.ok || !t->node_b.ok) {
        return 0;
    }
    if (t->node_a.height <= 0 || t->node_b.height <= 0 || t->node_a.height != t->node_b.height) {
        return 0;
    }
    Str ha = parnote_cstr(t->node_a.top_hash);
    Str hb = parnote_cstr(t->node_b.top_hash);
    return parnote_ishash64(ha) && parnote_ishash64(hb) && ha == hb && !parnote_iszerohash(ha);
}

// The top bar's dual-node pill (parnote_drawtopbar), fed only by
// walletd's telemetry.nodes. NO WALLETD without walletd; IDLE while no
// Telemetry pane asks; TOR DOWN and UNCONFIGURED from walletd's
// refusals; WAITING until both nodes answer; DEGRADED when either
// failed.
enum : i32 {
    PARNOTE_PILL_IDLE,
    PARNOTE_PILL_WAITING,
    PARNOTE_PILL_SYNCED,
    PARNOTE_PILL_DIVERGED,
    PARNOTE_PILL_DEGRADED,
    PARNOTE_PILL_NOWALLETD,
    PARNOTE_PILL_TORDOWN,
    PARNOTE_PILL_UNCONFIGURED,
    PARNOTE_PILL_COUNT,
};

static char const * const parnote_pill_labels[] = {
    "ZPH: IDLE", "ZPH: WAITING", "ZPH: SYNCED", "ZPH: DIVERGED", "ZPH: DEGRADED",
    "ZPH: NO WALLETD", "ZPH: TOR DOWN", "ZPH: UNCONFIGURED",
};
static_assert(countof(parnote_pill_labels) == PARNOTE_PILL_COUNT);

static i32 parnote_pill_state(ParnoteTelemetry const *t, b32 polling, b32 connected)
{
    if (!connected) {
        return PARNOTE_PILL_NOWALLETD;
    }
    if (!t || !polling) {
        return PARNOTE_PILL_IDLE;
    }
    if (t->src == PARNOTE_TSRC_TORDOWN) {
        return PARNOTE_PILL_TORDOWN;
    } else if (t->src == PARNOTE_TSRC_UNCONFIGURED) {
        return PARNOTE_PILL_UNCONFIGURED;
    }
    if (t->node_a.ok && t->node_b.ok) {
        return parnote_nodes_synced(t) ? PARNOTE_PILL_SYNCED : PARNOTE_PILL_DIVERGED;
    }
    if (t->src == PARNOTE_TSRC_ERROR ||
            (!t->node_a.ok && t->node_a.err[0]) || (!t->node_b.ok && t->node_b.err[0])) {
        return PARNOTE_PILL_DEGRADED;
    }
    return PARNOTE_PILL_WAITING;
}

// A height sample, only from an observation where both nodes report a
// valid non-zero height: a node that has not answered never pulls the
// chart's axis down to 0. Returns whether one was recorded.
static b32 parnote_push_heights(ParnoteTelemetry *t, f64 sec)
{
    if (!t || !t->node_a.ok || !t->node_b.ok ||
            t->node_a.height <= 0 || t->node_b.height <= 0) {
        return 0;
    }
    if (t->count >= PARNOTE_HIST) {
        for (i32 i = 1; i < PARNOTE_HIST; i++) {
            t->ts[i - 1]       = t->ts[i];
            t->a_height[i - 1] = t->a_height[i];
            t->b_height[i - 1] = t->b_height[i];
        }
        t->count = PARNOTE_HIST - 1;
    }
    i32 idx          = t->count++;
    t->ts[idx]       = sec;
    t->a_height[idx] = (f64)t->node_a.height;
    t->b_height[idx] = (f64)t->node_b.height;
    return 1;
}

// The height chart's Y-axis, clamped to the heights observed: their
// least and greatest, padded by a tenth of the span and at least one
// block, never below 0. Returns 0 when there is nothing to bound.
static b32 parnote_height_bounds(f64 const *a, f64 const *b, i32 count, f64 *lo, f64 *hi)
{
    f64 mn = 0.0, mx = 0.0;
    b32 any = 0;
    for (i32 i = 0; i < count; i++) {
        f64 v[2] = {a ? a[i] : 0.0, b ? b[i] : 0.0};
        for (i32 k = 0; k < 2; k++) {
            if (v[k] <= 0.0) {
                continue;
            }
            mn  = !any || v[k] < mn ? v[k] : mn;
            mx  = !any || v[k] > mx ? v[k] : mx;
            any = 1;
        }
    }
    if (!any) {
        return 0;
    }
    f64 pad = (mx - mn) * 0.1;
    pad = pad < 1.0 ? 1.0 : pad;
    *lo = mn - pad < 0.0 ? 0.0 : mn - pad;
    *hi = mx + pad;
    return 1;
}

// One node or the mirror's error object: "E_NODE_UNREACHABLE:
// connect_failed (HTTP 502)".
static void parnote_errobj(Json *e, char *out, iz cap)
{
    Str code   = jsonstr(jsonget(e, "code"));
    Str reason = jsonstr(jsonget(e, "reason"));
    i64 http   = jsonint(jsonget(e, "http_status"), 0);
    char buf[160];
    iz   n = 0;
    auto add = [&](Str s) {
        for (iz i = 0; i < s.len && n < (iz)sizeof(buf)-1; i++) {
            buf[n++] = (char)s.data[i];
        }
    };
    add(code.len ? code : Str("error"));
    if (reason.len) {
        add(": ");
        add(reason);
    }
    if (http > 0) {
        char num[24];
        iz   k = 0;
        for (i64 v = http; v && k < (iz)sizeof(num); v /= 10) {
            num[k++] = (char)('0' + v%10);
        }
        add(" (HTTP ");
        while (k > 0 && n < (iz)sizeof(buf)-1) {
            buf[n++] = num[--k];
        }
        add(")");
    }
    buf[n] = 0;
    parnote_copy_cstr(out, cap, Str((u8 *)buf, n));
}

static void parnote_parse_node(Json *n, ParnoteNodeInfo *out, i64 now_us)
{
    parnote_copy_cstr(out->url, sizeof(out->url), jsonstr(jsonget(n, "url")));
    i64 h  = jsonint(jsonget(n, "height"), -1);
    Str th = jsonstr(jsonget(n, "top_hash"));
    if (n->type==JSON_OBJECT && jsonbool(jsonget(n, "ok"), 0) && h >= 0) {
        out->ok     = 1;
        out->height = h;
        parnote_copy_cstr(out->top_hash, sizeof(out->top_hash), th);
        out->err[0] = 0;
        out->updated_us = now_us;
        return;
    }
    out->ok          = 0;
    out->top_hash[0] = 0;
    Json *e = jsonget(n, "error");
    if (e->type == JSON_OBJECT) {
        parnote_errobj(e, out->err, sizeof(out->err));
    } else {
        parnote_copy_cstr(out->err, sizeof(out->err), "no answer");
    }
}

// A telemetry.nodes ok answer: both nodes, their agreement, the mirror,
// and a chart sample once per fresh observation (a cached answer
// repeats its observed_at_ms and adds none). Returns whether a sample
// was recorded.
static b32 parnote_parse_telemetry(Json *ok, ParnoteTelemetry *t, i64 now_us)
{
    t->src    = PARNOTE_TSRC_OK;
    t->why[0] = 0;
    parnote_parse_node(jsonget(ok, "node_a"), &t->node_a, now_us);
    parnote_parse_node(jsonget(ok, "node_b"), &t->node_b, now_us);
    parnote_copy_cstr(t->agreement, sizeof(t->agreement), jsonstr(jsonget(ok, "agreement")));
    parnote_copy_cstr(t->agreement_reason, sizeof(t->agreement_reason),
                      jsonstr(jsonget(ok, "agreement_reason")));
    t->observed_ms = jsonint(jsonget(ok, "observed_at_ms"), 0);
    t->max_skew    = jsonint(jsonget(ok, "max_height_skew"), 0);

    Json *m = jsonget(ok, "mirror");
    ParnoteMirrorInfo *mi = &t->mirror;
    if (m->type != JSON_OBJECT) {
        *mi = {};
    } else {
        mi->configured = 1;
        parnote_copy_cstr(mi->url, sizeof(mi->url), jsonstr(jsonget(m, "url")));
        mi->ok        = jsonbool(jsonget(m, "ok"), 0);
        mi->slot      = jsonint(jsonget(m, "slot"), 0);
        mi->next_leaf = jsonint(jsonget(m, "next_leaf_index"), 0);
        Json *e = jsonget(m, "error");
        if (mi->ok) {
            mi->err[0]     = 0;
            mi->updated_us = now_us;
        } else if (e->type == JSON_OBJECT) {
            parnote_errobj(e, mi->err, sizeof(mi->err));
        } else {
            parnote_copy_cstr(mi->err, sizeof(mi->err), "no answer");
        }
    }

    if (t->observed_ms && t->observed_ms == t->sampled_ms) {
        return 0;  // the same observation again (cached)
    }
    if (!t->count) {
        t->base_ms = t->observed_ms;
    }
    f64 sec = (f64)(t->observed_ms - t->base_ms) / 1000.0;
    if (parnote_push_heights(t, sec)) {
        t->sampled_ms = t->observed_ms;
        return 1;
    }
    return 0;
}

// A telemetry.nodes refusal: Tor down and unconfigured nodes are states
// of their own; walletd made no network call for either.
static void parnote_telemetry_fail(ParnoteTelemetry *t, Json *err, Str line)
{
    Str code   = jsonstr(jsonget(err, "code"));
    Str reason = jsonstr(jsonget(jsonget(err, "detail"), "reason"));
    char const *nodeerr = "walletd refused";
    if (code == "E_TOR_DOWN") {
        t->src  = PARNOTE_TSRC_TORDOWN;
        nodeerr = "Tor not READY: walletd made no network call";
    } else if (code=="E_NODES_DIVERGED" && reason=="unconfigured") {
        t->src  = PARNOTE_TSRC_UNCONFIGURED;
        nodeerr = "no Node A and Node B configured in walletd";
    } else {
        t->src = PARNOTE_TSRC_ERROR;
    }
    parnote_copy_cstr(t->why, sizeof(t->why), line);
    ParnoteNodeInfo *nodes[] = {&t->node_a, &t->node_b};
    for (iz i = 0; i < countof(nodes); i++) {
        nodes[i]->ok          = 0;
        nodes[i]->top_hash[0] = 0;
        parnote_copy_cstr(nodes[i]->err, sizeof(nodes[i]->err), parnote_cstr(nodeerr));
    }
    t->mirror.ok = 0;
}

// The connection to walletd ended: nothing shown is current any more,
// though the chart's history stays.
static void parnote_telemetry_reset(ParnoteTelemetry *t)
{
    t->src    = PARNOTE_TSRC_NONE;
    t->why[0] = 0;
    t->node_a.ok = t->node_b.ok = 0;
    t->node_a.err[0] = t->node_b.err[0] = 0;
    t->mirror = {};
    t->agreement[0] = t->agreement_reason[0] = 0;
}

// status.balances: null is unknown, never zero.
static void parnote_parse_balances(Json *b, ParnoteBalances *out)
{
    *out = {};
    if (b->type != JSON_OBJECT) {
        return;
    }
    out->known       = 1;
    out->stale       = jsonbool(jsonget(b, "stale"), 0);
    out->observed_ms = jsonint(jsonget(b, "observed_at_ms"), 0);
    Json *sol = jsonget(b, "sol");
    if (sol->type == JSON_OBJECT) {
        Str lam = jsonstr(jsonget(sol, "lamports"));
        out->solknown = lam.len > 0;
        parnote_copy_cstr(out->sol_address, sizeof(out->sol_address),
                          jsonstr(jsonget(sol, "address")));
        parnote_copy_cstr(out->sol_lamports, sizeof(out->sol_lamports), lam);
    }
    Json *z = jsonget(b, "zephyr");
    if (z->type == JSON_OBJECT) {
        out->zknown = 1;
        parnote_copy_cstr(out->zbackend, sizeof(out->zbackend), jsonstr(jsonget(z, "backend")));
        for (i32 i = 0; i < 4; i++) {
            parnote_copy_cstr(out->zephyr[i], sizeof(out->zephyr[i]),
                              jsonstr(jsonget(z, parnote_cstr(parnote_swap_assets[i]))));
        }
    }
    Json *e = jsonget(b, "errors");
    parnote_copy_cstr(out->solerr, sizeof(out->solerr), jsonstr(jsonget(e, "sol")));
    parnote_copy_cstr(out->zerr, sizeof(out->zerr), jsonstr(jsonget(e, "zephyr")));
}

static b32 parnote_parse_announcement(Arena scratch, Str body, ParnoteMakerState *out)
{
    JsonDoc d = jsonparse(&scratch, body);
    if (!d.ok || d.root->type != JSON_OBJECT) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "invalid announcement JSON");
        return 0;
    }
    Str id = jsonstr(jsonget(d.root, "maker_id"));
    if (!id.len) {
        id = jsonstr(jsonget(d.root, "id"));
    }
    if (!id.len) {
        id = jsonstr(jsonget(d.root, "maker_key"));
    }
    if (!id.len) {
        id = jsonstr(jsonget(d.root, "pubkey"));
    }
    parnote_copy_cstr(out->maker_id, sizeof(out->maker_id), id);

    f64 spot = parnote_json_num(d.root, "spot", "spot_price", out->spot);
    f64 ma   = parnote_json_num(d.root, "ma", "moving_average", out->ma);
    f64 rr   = parnote_json_num(d.root, "rr_pct", "reserve_ratio_pct", out->rr_pct);
    if (rr <= 0.0) {
        f64 raw_rr = parnote_json_num(d.root, "reserve_ratio", 0, 0.0);
        if (raw_rr > 0.0) {
            rr = raw_rr < 20.0 ? raw_rr * 100.0 : raw_rr;
        }
    }
    out->spot   = spot;
    out->ma     = ma;
    out->rr_pct = rr;

    Json *arr = jsonget(d.root, "pairs");
    if (arr->type != JSON_ARRAY) {
        arr = jsonget(d.root, "markets");
    }
    if (arr->type == JSON_ARRAY) {
        i32 n = 0;
        for (Json *e = arr->child; e && n < PARNOTE_PAIRS; e = e->next) {
            if (e->type != JSON_OBJECT) {
                continue;
            }
            Str name = jsonstr(jsonget(e, "pair"));
            if (!name.len) {
                name = jsonstr(jsonget(e, "symbol"));
            }
            if (!name.len) {
                name = jsonstr(jsonget(e, "asset"));
            }
            if (!name.len) {
                continue;
            }
            ParnotePairQuote *pq = &out->pairs[n++];
            *pq = {};
            parnote_copy_cstr(pq->pair, sizeof(pq->pair), name);
            pq->bid_bps  = parnote_json_num(e, "bid_bps", 0, 0.0);
            pq->ask_bps  = parnote_json_num(e, "ask_bps", 0, 0.0);
            pq->bid_rate = parnote_json_num(e, "bid_rate", "bid", 0.0);
            pq->ask_rate = parnote_json_num(e, "ask_rate", "ask", 0.0);
            pq->min_sol  = parnote_json_num(e, "min_sol", "min_amount", 0.0);
            pq->max_sol  = parnote_json_num(e, "max_sol", "max_amount", 0.0);
        }
        out->npairs = n;
    }
    out->ok     = 1;
    out->err[0] = 0;
    return 1;
}

static b32 parnote_parse_quote(Arena scratch, Str body, ParnoteMakerState *out,
                               f64 sec, b32 append_hist)
{
    JsonDoc d = jsonparse(&scratch, body);
    if (!d.ok || d.root->type != JSON_OBJECT) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "invalid quote JSON");
        return 0;
    }
    f64 bid_bps  = parnote_json_num(d.root, "bid_bps", 0, out->bid_bps);
    f64 ask_bps  = parnote_json_num(d.root, "ask_bps", 0, out->ask_bps);
    f64 bid_rate = parnote_json_num(d.root, "bid_rate", "bid", 0.0);
    f64 ask_rate = parnote_json_num(d.root, "ask_rate", "ask", 0.0);
    f64 spot     = parnote_json_num(d.root, "spot", "spot_price", out->spot);
    f64 ma       = parnote_json_num(d.root, "ma", "moving_average", out->ma);
    f64 rr       = parnote_json_num(d.root, "rr_pct", "reserve_ratio_pct", out->rr_pct);
    if (rr <= 0.0) {
        f64 raw_rr = parnote_json_num(d.root, "reserve_ratio", 0, 0.0);
        if (raw_rr > 0.0) {
            rr = raw_rr < 20.0 ? raw_rr * 100.0 : raw_rr;
        }
    }
    out->bid_bps = bid_bps;
    out->ask_bps = ask_bps;
    out->spot    = spot;
    out->ma      = ma;
    out->rr_pct  = rr;

    Str pair = jsonstr(jsonget(d.root, "pair"));
    if (pair.len) {
        i32 slot = -1;
        for (i32 i = 0; i < out->npairs; i++) {
            if (equalfold(parnote_cstr(out->pairs[i].pair), pair)) {
                slot = i;
                break;
            }
        }
        if (slot < 0 && out->npairs < PARNOTE_PAIRS) {
            slot = out->npairs++;
            out->pairs[slot] = {};
            parnote_copy_cstr(out->pairs[slot].pair, sizeof(out->pairs[slot].pair), pair);
        }
        if (slot >= 0) {
            out->pairs[slot].bid_bps = bid_bps;
            out->pairs[slot].ask_bps = ask_bps;
            if (bid_rate > 0.0) {
                out->pairs[slot].bid_rate = bid_rate;
            }
            if (ask_rate > 0.0) {
                out->pairs[slot].ask_rate = ask_rate;
            }
        }
    }

    if (append_hist) {
        if (out->hist_count >= PARNOTE_HIST) {
            for (i32 i = 1; i < PARNOTE_HIST; i++) {
                out->ts[i - 1]        = out->ts[i];
                out->spot_hist[i - 1] = out->spot_hist[i];
                out->ma_hist[i - 1]   = out->ma_hist[i];
                out->rr_hist[i - 1]   = out->rr_hist[i];
                out->bid_hist[i - 1]  = out->bid_hist[i];
                out->ask_hist[i - 1]  = out->ask_hist[i];
            }
            out->hist_count = PARNOTE_HIST - 1;
        }
        i32 idx = out->hist_count++;
        out->ts[idx]        = sec;
        out->spot_hist[idx] = out->spot;
        out->ma_hist[idx]   = out->ma;
        out->rr_hist[idx]   = out->rr_pct;
        out->bid_hist[idx]  = out->bid_bps;
        out->ask_hist[idx]  = out->ask_bps;
    }
    out->ok     = 1;
    out->err[0] = 0;
    return 1;
}

// A signed indicative quote's payload (MAKER_API.md Section 4):
// bid_e8 and ask_e8 are whole units of the asset per 1 SOL, scaled by
// 1e8, as base-10 strings. Its pair row (SOL/ZPH and so on) takes the
// rates, the spread either side of their mid and the payout bounds.
static b32 parnote_parse_indicative(Json *pl, ParnoteMakerState *out, f64 sec)
{
    Float bid = parsefloat(jsonstr(jsonget(pl, "bid_e8")));
    Float ask = parsefloat(jsonstr(jsonget(pl, "ask_e8")));
    Str   tag = jsonstr(jsonget(pl, "asset"));
    if (!bid.ok || !ask.ok || bid.val <= 0.0 || ask.val < bid.val || !tag.len) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "invalid indicative quote");
        return 0;
    }
    iz  colon = find(tag, ":");
    Str asset = colon >= 0 ? cuthead(tag, colon+1) : tag;
    f64 bidr  = bid.val / 1e8;
    f64 askr  = ask.val / 1e8;
    f64 mid   = 0.5 * (bidr + askr);
    char name[32];
    parnote_copy_cstr(name, sizeof(name), asset);
    Str pair = parnote_cstr(name);
    i32 slot = -1;
    for (i32 i = 0; i < out->npairs; i++) {
        if (find(parnote_cstr(out->pairs[i].pair), pair) >= 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0 && out->npairs < PARNOTE_PAIRS) {
        slot = out->npairs++;
        out->pairs[slot] = {};
        char full[32] = "SOL/";
        parnote_copy_cstr(full+4, sizeof(full)-4, pair);
        parnote_copy_cstr(out->pairs[slot].pair, sizeof(out->pairs[slot].pair), parnote_cstr(full));
    }
    out->bid_bps = (mid - bidr) / mid * 10000.0;
    out->ask_bps = (askr - mid) / mid * 10000.0;
    out->spot    = mid;
    if (slot >= 0) {
        ParnotePairQuote *pq = &out->pairs[slot];
        pq->bid_rate = bidr;
        pq->ask_rate = askr;
        pq->bid_bps  = out->bid_bps;
        pq->ask_bps  = out->ask_bps;
        Float mn = parsefloat(jsonstr(jsonget(pl, "min_payout_lamports")));
        Float mx = parsefloat(jsonstr(jsonget(pl, "max_payout_lamports")));
        pq->min_sol = mn.ok ? mn.val / 1e9 : 0.0;
        pq->max_sol = mx.ok ? mx.val / 1e9 : 0.0;
    }
    if (out->hist_count >= PARNOTE_HIST) {
        for (i32 i = 1; i < PARNOTE_HIST; i++) {
            out->ts[i - 1]        = out->ts[i];
            out->spot_hist[i - 1] = out->spot_hist[i];
            out->ma_hist[i - 1]   = out->ma_hist[i];
            out->rr_hist[i - 1]   = out->rr_hist[i];
            out->bid_hist[i - 1]  = out->bid_hist[i];
            out->ask_hist[i - 1]  = out->ask_hist[i];
        }
        out->hist_count = PARNOTE_HIST - 1;
    }
    Float rr = parsefloat(jsonstr(jsonget(pl, "reserve_ratio_bps")));
    if (rr.ok && rr.val > 0.0) {
        out->rr_pct = rr.val / 100.0;
    }
    i32 idx = out->hist_count++;
    out->ts[idx]        = sec;
    out->spot_hist[idx] = out->spot;
    out->ma_hist[idx]   = out->ma;
    out->rr_hist[idx]   = out->rr_pct;
    out->bid_hist[idx]  = out->bid_bps;
    out->ask_hist[idx]  = out->ask_bps;
    out->ok     = 1;
    out->err[0] = 0;
    return 1;
}

// A maker.market ok answer: walletd fetched the maker's announcement
// and indicative quote over Tor. Its maker_id, the key swap.prepare
// names, is walletd's own and wins over the announcement's.
static b32 parnote_apply_market(Arena scratch, Json *ok, ParnoteMakerState *out, f64 sec)
{
    Json *ann = jsonget(ok, "announcement");
    Json *ind = jsonget(ok, "indicative");
    b32   got = 0;
    if (ann->type == JSON_OBJECT) {
        got |= parnote_parse_announcement(scratch, ann->raw, out);
    }
    if (ind->type == JSON_OBJECT) {
        Json *pl = jsonget(ind, "payload");
        got |= pl->type == JSON_OBJECT ? parnote_parse_indicative(pl, out, sec)
                                       : parnote_parse_quote(scratch, ind->raw, out, sec, 1);
    }
    Str id = jsonstr(jsonget(ok, "maker_id"));
    if (id.len) {
        parnote_copy_cstr(out->maker_id, sizeof(out->maker_id), id);
    }
    if (got) {
        out->ok     = 1;
        out->err[0] = 0;
        return 1;
    }
    Json *e = jsonget(ok, "indicative_error");
    if (e->type != JSON_OBJECT) {
        e = jsonget(ok, "announcement_error");
    }
    out->ok = 0;
    if (e->type == JSON_OBJECT) {
        parnote_errobj(e, out->err, sizeof(out->err));
    } else {
        parnote_copy_cstr(out->err, sizeof(out->err), "the maker sent nothing usable");
    }
    return 0;
}

static ParnoteSwapPreview parnote_compute_swap_preview(ParnoteMakerState const *m,
                                                       i32 pair_idx, b32 sell_sol,
                                                       f64 amount)
{
    ParnoteSwapPreview p = {};
    if (!m || amount <= 0.0 || pair_idx < 0 || pair_idx >= countof(parnote_swap_assets)) {
        return p;
    }
    Str asset = parnote_cstr(parnote_swap_assets[pair_idx]);
    ParnotePairQuote const *matched = 0;
    for (i32 i = 0; i < m->npairs; i++) {
        if (find(parnote_cstr(m->pairs[i].pair), asset) >= 0) {
            matched = &m->pairs[i];
            break;
        }
    }
    f64 bid_bps  = matched ? matched->bid_bps : m->bid_bps;
    f64 ask_bps  = matched ? matched->ask_bps : m->ask_bps;
    f64 bid_rate = matched ? matched->bid_rate : 0.0;
    f64 ask_rate = matched ? matched->ask_rate : 0.0;
    f64 mid_rate = 0.0;
    if (bid_rate > 0.0 && ask_rate > 0.0) {
        mid_rate = 0.5 * (bid_rate + ask_rate);
    } else if (m->spot > 0.0) {
        mid_rate = m->spot;
        if (bid_rate <= 0.0) {
            bid_rate = mid_rate * (1.0 - bid_bps / 10000.0);
        }
        if (ask_rate <= 0.0) {
            ask_rate = mid_rate * (1.0 + ask_bps / 10000.0);
        }
    }
    if (mid_rate <= 0.0 || bid_rate <= 0.0 || ask_rate <= 0.0) {
        return p;
    }
    p.valid    = 1;
    p.amount   = amount;
    p.bid_rate = bid_rate;
    p.ask_rate = ask_rate;
    p.mid_rate = mid_rate;
    if (sell_sol) {
        p.out_amount   = amount * bid_rate;
        p.min_out_1pct = p.out_amount * 0.99;
        p.max_in_1pct  = amount;
    } else {
        p.out_amount   = amount / ask_rate;
        p.min_out_1pct = p.out_amount * 0.99;
        p.max_in_1pct  = amount * 1.01;
    }
    return p;
}
