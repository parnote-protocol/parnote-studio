// Parnote Studio pure core: JSON telemetry/quote parsers, ring buffers,
// and read-only swap quote preview math. Zero STL, zero exceptions.

enum : i32 {
    PARNOTE_HIST  = 120,
    PARNOTE_PAIRS = 8,
};

struct ParnoteNodeInfo {
    b32  ok;
    i64  height;
    char top_hash[80];
    char err[128];
    i64  updated_us;
};

struct ParnoteMirrorInfo {
    b32  ok;
    i64  height;
    char status[64];
    char err[128];
    i64  updated_us;
};

struct ParnoteTelemetry {
    ParnoteNodeInfo   node_a;
    ParnoteNodeInfo   node_b;
    ParnoteMirrorInfo mirror;
    f64 ts[PARNOTE_HIST];
    f64 a_height[PARNOTE_HIST];
    f64 b_height[PARNOTE_HIST];
    i32 count;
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

static b32 parnote_parse_getinfo(Arena scratch, Str body, ParnoteNodeInfo *out)
{
    JsonDoc d = jsonparse(&scratch, body);
    if (!d.ok || d.root->type != JSON_OBJECT) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "invalid JSON");
        return 0;
    }
    Json *res = jsonget(d.root, "result");
    Json *obj = res->type == JSON_OBJECT ? res : d.root;
    i64   h   = jsonint(jsonget(obj, "height"), -1);
    if (h < 0) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "missing height");
        return 0;
    }
    Str hash = jsonstr(jsonget(obj, "top_block_hash"));
    if (!hash.len) {
        hash = jsonstr(jsonget(obj, "top_hash"));
    }
    out->ok     = 1;
    out->height = h;
    parnote_copy_cstr(out->top_hash, sizeof(out->top_hash), hash);
    out->err[0] = 0;
    return 1;
}

static b32 parnote_nodes_synced(ParnoteTelemetry const *t)
{
    if (!t || !t->node_a.ok || !t->node_b.ok) {
        return 0;
    }
    if (t->node_a.height != t->node_b.height) {
        return 0;
    }
    Str ha = parnote_cstr(t->node_a.top_hash);
    Str hb = parnote_cstr(t->node_b.top_hash);
    if (ha.len && hb.len && !(ha == hb)) {
        return 0;
    }
    return 1;
}

// The top bar's dual-node pill (parnote_drawtopbar). IDLE while no
// Telemetry pane polls, so the pill alone never starts a request;
// WAITING until both nodes answer; DEGRADED when either failed.
enum : i32 {
    PARNOTE_PILL_IDLE,
    PARNOTE_PILL_WAITING,
    PARNOTE_PILL_SYNCED,
    PARNOTE_PILL_DIVERGED,
    PARNOTE_PILL_DEGRADED,
    PARNOTE_PILL_COUNT,
};

static char const * const parnote_pill_labels[] = {
    "ZPH: IDLE", "ZPH: WAITING", "ZPH: SYNCED", "ZPH: DIVERGED", "ZPH: DEGRADED",
};
static_assert(countof(parnote_pill_labels) == PARNOTE_PILL_COUNT);

static i32 parnote_pill_state(ParnoteTelemetry const *t, b32 polling)
{
    if (!t || !polling) {
        return PARNOTE_PILL_IDLE;
    }
    if (t->node_a.ok && t->node_b.ok) {
        return parnote_nodes_synced(t) ? PARNOTE_PILL_SYNCED : PARNOTE_PILL_DIVERGED;
    }
    if ((!t->node_a.ok && t->node_a.err[0]) || (!t->node_b.ok && t->node_b.err[0])) {
        return PARNOTE_PILL_DEGRADED;
    }
    return PARNOTE_PILL_WAITING;
}

static void parnote_push_heights(ParnoteTelemetry *t, f64 sec)
{
    if (!t || (!t->node_a.ok && !t->node_b.ok)) {
        return;
    }
    if (t->count >= PARNOTE_HIST) {
        for (i32 i = 1; i < PARNOTE_HIST; i++) {
            t->ts[i - 1]       = t->ts[i];
            t->a_height[i - 1] = t->a_height[i];
            t->b_height[i - 1] = t->b_height[i];
        }
        t->count = PARNOTE_HIST - 1;
    }
    i32 idx         = t->count++;
    t->ts[idx]      = sec;
    t->a_height[idx] = t->node_a.ok ? (f64)t->node_a.height : (idx > 0 ? t->a_height[idx - 1] : 0.0);
    t->b_height[idx] = t->node_b.ok ? (f64)t->node_b.height : (idx > 0 ? t->b_height[idx - 1] : 0.0);
}

static b32 parnote_parse_mirror_health(Arena scratch, Str body, ParnoteMirrorInfo *out)
{
    JsonDoc d = jsonparse(&scratch, body);
    if (!d.ok || d.root->type != JSON_OBJECT) {
        out->ok = 0;
        parnote_copy_cstr(out->err, sizeof(out->err), "invalid JSON");
        return 0;
    }
    Str st = jsonstr(jsonget(d.root, "status"));
    Json *okj = jsonget(d.root, "ok");
    b32 ok = 0;
    if (okj->type == JSON_BOOL) {
        ok = okj->boolean != 0;
    } else if (st.len) {
        ok = equalfold(st, "ok") || equalfold(st, "healthy") || equalfold(st, "synced");
    }
    out->ok     = ok;
    out->height = jsonint(jsonget(d.root, "height"), 0);
    parnote_copy_cstr(out->status, sizeof(out->status), st.len ? st : (ok ? Str("ok") : Str("unhealthy")));
    out->err[0] = 0;
    return 1;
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
