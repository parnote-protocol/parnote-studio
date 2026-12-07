// Parnote Studio read-only panes (Telemetry, Maker, Swap) and async polling.
// Zero STL, zero implot.h (calls C-ABI functions from parnote_plot.h).

static void parnote_ui_ensure(Gui *g)
{
    if (g->parnote.inited) {
        return;
    }
    g->parnote.inited        = 1;
    g->parnote.start_ticks   = g->sched.now;
    g->parnote.swap_sell_sol = 1;
    parnote_copy_cstr(g->parnote.swap_amount, sizeof(g->parnote.swap_amount), "1.0");
}

static Str parnote_cfg_url(Gui *g, char const *key, char const *dflt)
{
    Str v = g->config ? trim(cfgget(g->config, "parnote", "", parnote_cstr(key), 0)) : Str{};
    return v.len ? v : parnote_cstr(dflt);
}

static i64 parnote_cfg_poll_us(Gui *g)
{
    Str v = g->config ? trim(cfgget(g->config, "parnote", "", "poll_seconds", 0)) : Str{};
    Int n = v.len ? parseint(v) : Int{10, 1};
    i64 sec = n.ok ? n.val : 10;
    sec = sec < 2 ? 2 : sec > 3600 ? 3600 : sec;
    return sec * 1000000;
}

static Str parnote_join_url(Arena *a, Str base, Str path)
{
    while (base.len > 0 && base[base.len - 1] == '/') {
        base.len--;
    }
    return concat(a, base, path);
}

static void parnote_start_get(Gui *g, Arena scratch, i32 slot_idx, Str url)
{
    ParnoteHttpSlot *sl = &g->parnote.slots[slot_idx];
    if (sl->http || !url.len) {
        return;
    }
    if (!sl->buf) {
        sl->cap = 1 << 16;
        sl->buf = alloc<u8>(&g->perm, sl->cap);
        if (!sl->buf) {
            sl->cap = 0;
            return;
        }
    }
    sl->len    = 0;
    sl->status = 0;
    HttpReq r  = {};
    r.method    = "GET";
    r.url       = url;
    r.connectms = 5000;
    r.readms    = 10000;
    r.maxbytes  = sl->cap;
    r.mbox      = g->tasks;
    r.id        = sl->id = ++g->nextid;
    sl->http    = os_http(g->os, &r, scratch);
}

static void parnote_start_polls(Gui *g, Arena scratch)
{
    if (g->enginekind == ENGINE_FAKE) {
        return;
    }
    if (g->parnote.vis_telemetry) {
        Str a_base = parnote_cfg_url(g, "node_a_url", "https://zph-dev.parnote.org");
        Str b_base = parnote_cfg_url(g, "node_b_url", "https://zph-dev-b.parnote.org");
        Str m_base = parnote_cfg_url(g, "mirror_url", "https://mirror-dev.parnote.org");
        Str a_url  = parnote_join_url(&scratch, a_base, "/get_info");
        Str b_url  = parnote_join_url(&scratch, b_base, "/get_info");
        Str m_url  = parnote_join_url(&scratch, m_base, "/health");
        parnote_start_get(g, scratch, PARNOTE_HTTP_NODE_A, a_url);
        parnote_start_get(g, scratch, PARNOTE_HTTP_NODE_B, b_url);
        parnote_start_get(g, scratch, PARNOTE_HTTP_MIRROR, m_url);
    }
    if (g->parnote.vis_maker || g->parnote.vis_swap) {
        Str mk_base = parnote_cfg_url(g, "maker_url", "https://maker-dev.parnote.org");
        Str ann_url = parnote_join_url(&scratch, mk_base, "/announcement");
        Str quo_url = parnote_join_url(&scratch, mk_base, "/quote/indicative");
        parnote_start_get(g, scratch, PARNOTE_HTTP_ANNOUNCE, ann_url);
        parnote_start_get(g, scratch, PARNOTE_HTTP_QUOTE, quo_url);
    }
}

static void parnote_poll_tick(Gui *g)
{
    parnote_ui_ensure(g);
    if (!g->parnote.vis_telemetry && !g->parnote.vis_maker && !g->parnote.vis_swap) {
        return;
    }
    if (g->enginekind == ENGINE_FAKE) {
        return;
    }
    i64 interval = parnote_cfg_poll_us(g);
    if (!g->parnote.next_poll || g->sched.now >= g->parnote.next_poll) {
        Arena a = g->frame;
        parnote_start_polls(g, a);
        g->parnote.next_poll = g->sched.now + interval;
    }
    schedat(&g->sched, g->parnote.next_poll, DUE_APP);
}

static void parnote_http_record(Gui *g, Record r)
{
    for (i32 i = 0; i < PARNOTE_HTTP_COUNT; i++) {
        ParnoteHttpSlot *sl = &g->parnote.slots[i];
        if (!sl->http || r.id != (u64)sl->id) {
            continue;
        }
        if (r.type == HTTP_HEAD) {
            sl->status = get32(r.data);
        } else if (r.type == HTTP_BODY && sl->buf) {
            iz room = sl->cap - sl->len;
            iz n    = r.data.len < room ? r.data.len : room;
            if (n > 0) {
                __builtin_memcpy(sl->buf + sl->len, r.data.data, (uz)n);
                sl->len += n;
            }
        } else if (r.type == HTTP_DONE) {
            os_httpfree(g->os, sl->http);
            sl->http = 0;
            i32 err  = r.data.len >= 4 ? get32(r.data) : HTTP_ECONNECT;
            Str msg  = r.data.len > 4 ? cuthead(r.data, 4) : Str("request failed");
            Str body = {sl->buf, sl->len};
            f64 sec  = (f64)(g->sched.now - g->parnote.start_ticks) / 1000000.0;
            b32 ok   = err == HTTP_OK && sl->status >= 200 && sl->status < 300;
            Arena a  = g->frame;
            switch (i) {
            case PARNOTE_HTTP_NODE_A:
                if (ok) {
                    parnote_parse_getinfo(a, body, &g->parnote.telem.node_a);
                    g->parnote.telem.node_a.updated_us = g->sched.now;
                    parnote_push_heights(&g->parnote.telem, sec);
                } else {
                    g->parnote.telem.node_a.ok = 0;
                    parnote_copy_cstr(g->parnote.telem.node_a.err,
                                      sizeof(g->parnote.telem.node_a.err), msg);
                }
                break;
            case PARNOTE_HTTP_NODE_B:
                if (ok) {
                    parnote_parse_getinfo(a, body, &g->parnote.telem.node_b);
                    g->parnote.telem.node_b.updated_us = g->sched.now;
                    parnote_push_heights(&g->parnote.telem, sec);
                } else {
                    g->parnote.telem.node_b.ok = 0;
                    parnote_copy_cstr(g->parnote.telem.node_b.err,
                                      sizeof(g->parnote.telem.node_b.err), msg);
                }
                break;
            case PARNOTE_HTTP_MIRROR:
                if (ok) {
                    parnote_parse_mirror_health(a, body, &g->parnote.telem.mirror);
                    g->parnote.telem.mirror.updated_us = g->sched.now;
                } else {
                    g->parnote.telem.mirror.ok = 0;
                    parnote_copy_cstr(g->parnote.telem.mirror.err,
                                      sizeof(g->parnote.telem.mirror.err), msg);
                }
                break;
            case PARNOTE_HTTP_ANNOUNCE:
                if (ok) {
                    parnote_parse_announcement(a, body, &g->parnote.maker);
                    g->parnote.maker.updated_us = g->sched.now;
                } else {
                    g->parnote.maker.ok = 0;
                    parnote_copy_cstr(g->parnote.maker.err,
                                      sizeof(g->parnote.maker.err), msg);
                }
                break;
            case PARNOTE_HTTP_QUOTE:
                if (ok) {
                    parnote_parse_quote(a, body, &g->parnote.maker, sec, 1);
                    g->parnote.maker.updated_us = g->sched.now;
                } else {
                    g->parnote.maker.ok = 0;
                    parnote_copy_cstr(g->parnote.maker.err,
                                      sizeof(g->parnote.maker.err), msg);
                }
                break;
            }
            scheddirty(&g->sched);
        }
        return;
    }
}

// The top bar's Parnote controls, after the menus (drawmenubar): the
// three workspaces as buttons, the one in use highlighted, each with its
// Ctrl/Cmd+1 to +3 in its tip, then the dual-node pill. The pill only
// reads what Telemetry last polled: it starts no request of its own
// (parnote_poll_tick polls only while a Parnote pane is shown), and a
// click on it shows Telemetry, which then polls.
static void parnote_drawtopbar(Gui *g, Arena scratch)
{
    parnote_ui_ensure(g);
    static i32 const modes[] = {PRESET_TAKER, PRESET_MAKER, PRESET_CONTRIBUTOR};
    static char const * const tips[] = {
        "swap quote preview beside dual-node Telemetry",
        "maker book, spreads and oracle charts beside Telemetry",
        "the coding workspace, with Telemetry in the right column",
    };
    static_assert(countof(tips) == countof(modes));

    ImGui::Separator();
    ImGui::PushID("parnotemodes");
    for (i32 i = 0; i < countof(modes); i++) {
        Arena t      = scratch;
        Str   name   = presetnames[modes[i]];
        b32   active = g->layout.name == name;
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        }
        b32 pick = ImGui::SmallButton(name.cdata);
        ImGui::PopStyleColor();
        itemnamed(g, concat(&t, "mode ", name));
        axselected(g, active);
        char const *key = layoutkey(g, &t, modes[i]);
        itemtip("%s workspace (%s): %s%s", name.cdata, key ? key : "", tips[i],
                active ? ". In use." : ".");
        if (pick) {
            picklayoutnum(g, modes[i]);
        }
    }
    ImGui::PopID();

    ImGui::Separator();
    i32 st  = parnote_pill_state(&g->parnote.telem, g->parnote.vis_telemetry);
    u32 col = st==PARNOTE_PILL_SYNCED   ? g->pal->ok :
              st==PARNOTE_PILL_DIVERGED ? g->pal->bad :
              st==PARNOTE_PILL_DEGRADED || st==PARNOTE_PILL_WAITING ? g->pal->amber :
              g->pal->dim;
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    b32 open = ImGui::SmallButton(parnote_pill_labels[st]);
    ImGui::PopStyleColor(2);
    itemnamed(g, "parnote node pill");
    itemtip("%s", st==PARNOTE_PILL_IDLE
        ? "Dual-node Zephyr status. Idle: nothing polls until a Parnote pane "
          "is open. Click to open Telemetry."
        : st==PARNOTE_PILL_SYNCED
        ? "Node A and Node B agree on height and top block hash. Click for Telemetry."
        : st==PARNOTE_PILL_DIVERGED
        ? "Node A and Node B disagree on height or top block hash. Click for Telemetry."
        : st==PARNOTE_PILL_DEGRADED
        ? "A node did not answer its last poll. Click for Telemetry."
        : "Waiting for both nodes to answer. Click for Telemetry.");
    if (open) {
        setpane(g, PANE_TELEMETRY, 1);
        g->parnote.next_poll = 0;
    }
}

// A dimmed line for a pane or table that has nothing to show yet.
static void parnote_empty(char const *text)
{
    ImGui::Spacing();
    ImGui::TextDisabled("%s", text);
    ImGui::Spacing();
}

static void drawparnote_telemetry(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteTelemetry *t = &g->parnote.telem;

    ImGui::TextDisabled("Read-only: two Zephyr nodes and the mirror, compared block by block.");
    ImGui::Spacing();
    if (ImGui::Button("Refresh##Telem")) {
        g->parnote.next_poll = 0;
    }
    itemtip("Poll both nodes and the mirror now");
    ImGui::SameLine();
    i32 st  = parnote_pill_state(t, 1);
    u32 col = st==PARNOTE_PILL_SYNCED   ? g->pal->ok :
              st==PARNOTE_PILL_DIVERGED ? g->pal->bad : g->pal->amber;
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(st==PARNOTE_PILL_SYNCED   ? "SYNCED" :
                           st==PARNOTE_PILL_DIVERGED ? "DIVERGED" :
                           st==PARNOTE_PILL_DEGRADED ? "DEGRADED" : "WAITING");
    ImGui::PopStyleColor();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::BeginTable("##TelemNodes", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Endpoint");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Height");
        ImGui::TableSetupColumn("Top block hash / detail");
        ImGui::TableHeadersRow();

        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted("Node A");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->node_a.ok ? "OK" : (t->node_a.err[0] ? t->node_a.err : "Waiting..."));
        ImGui::TableNextColumn();
        if (t->node_a.ok) ImGui::Text("%lld", (long long)t->node_a.height);
        else ImGui::TextUnformatted("-");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->node_a.top_hash[0] ? t->node_a.top_hash : "-");

        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted("Node B");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->node_b.ok ? "OK" : (t->node_b.err[0] ? t->node_b.err : "Waiting..."));
        ImGui::TableNextColumn();
        if (t->node_b.ok) ImGui::Text("%lld", (long long)t->node_b.height);
        else ImGui::TextUnformatted("-");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->node_b.top_hash[0] ? t->node_b.top_hash : "-");

        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted("Mirror");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->mirror.ok ? "HEALTHY" : (t->mirror.err[0] ? t->mirror.err : "Waiting..."));
        ImGui::TableNextColumn();
        if (t->mirror.height > 0) ImGui::Text("%lld", (long long)t->mirror.height);
        else ImGui::TextUnformatted("-");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(t->mirror.status[0] ? t->mirror.status : "-");

        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (t->count) {
        parnote_plot_heights("Node A vs Node B Heights##TelemPlot",
                             t->ts, t->a_height, t->b_height, t->count);
    } else {
        parnote_empty("No height samples yet: the chart fills in after the first "
                      "successful poll.");
    }
}

static void drawparnote_maker(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteMakerState *m = &g->parnote.maker;

    ImGui::TextDisabled("Read-only: the maker's announced pairs, indicative "
                        "spreads and oracle.");
    ImGui::Spacing();
    if (ImGui::Button("Refresh##Maker")) {
        g->parnote.next_poll = 0;
    }
    itemtip("Fetch the maker announcement and indicative quotes now");
    ImGui::SameLine();
    if (m->ok) {
        ImGui::Text("Maker %s   Spot %.4f   MA %.4f   Reserve ratio %.1f%%",
                    m->maker_id[0] ? m->maker_id : "(devnet)",
                    m->spot, m->ma, m->rr_pct);
    } else if (m->err[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
        ImGui::Text("Error: %s", m->err);
        ImGui::PopStyleColor();
    } else {
        ImGui::TextDisabled("Waiting for the maker announcement and indicative quotes...");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (!m->npairs) {
        parnote_empty(m->err[0] ? "No pairs: the maker did not answer. Refresh to try again."
                                : "No pairs announced yet.");
    } else if (ImGui::BeginTable("##MakerPairs", 7,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Pair");
        ImGui::TableSetupColumn("Bid bps");
        ImGui::TableSetupColumn("Ask bps");
        ImGui::TableSetupColumn("Bid Rate");
        ImGui::TableSetupColumn("Ask Rate");
        ImGui::TableSetupColumn("Min SOL");
        ImGui::TableSetupColumn("Max SOL");
        ImGui::TableHeadersRow();

        for (i32 i = 0; i < m->npairs; i++) {
            ParnotePairQuote *pq = &m->pairs[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(pq->pair);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", pq->bid_bps);
            ImGui::TableNextColumn(); ImGui::Text("%.1f", pq->ask_bps);
            ImGui::TableNextColumn(); ImGui::Text("%.6f", pq->bid_rate);
            ImGui::TableNextColumn(); ImGui::Text("%.6f", pq->ask_rate);
            ImGui::TableNextColumn(); ImGui::Text("%.3f", pq->min_sol);
            ImGui::TableNextColumn(); ImGui::Text("%.3f", pq->max_sol);
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (!m->hist_count) {
        parnote_empty("No quote history yet: the spread and oracle charts fill in "
                      "after the first indicative quote.");
        return;
    }
    parnote_plot_spreads("Indicative Spreads (bps)##MakerSpreads",
                         m->ts, m->bid_hist, m->ask_hist, m->hist_count);
    ImGui::Spacing();
    parnote_plot_oracle("Oracle Spot, MA & Reserve Ratio##MakerOracle",
                        m->ts, m->spot_hist, m->ma_hist, m->rr_hist, m->hist_count);
}

static void drawparnote_swap(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteMakerState *m = &g->parnote.maker;

    ImGui::TextDisabled("Read-only quote preview: nothing is signed and no key is held.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    f32 field = 220 * g->scale;
    ImGui::SetNextItemWidth(field);
    ImGui::Combo("Pair", &g->parnote.swap_pair, parnote_swap_labels,
                 countof(parnote_swap_labels));
    i32 dir = g->parnote.swap_sell_sol ? 0 : 1;
    if (ImGui::RadioButton("Sell SOL", dir == 0)) {
        g->parnote.swap_sell_sol = 1;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Buy SOL", dir == 1)) {
        g->parnote.swap_sell_sol = 0;
    }
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("Amount", g->parnote.swap_amount, sizeof(g->parnote.swap_amount),
                     ImGuiInputTextFlags_CharsDecimal);
    itemtip("What you give: SOL when selling SOL, the paired asset when buying SOL");

    Float amt = parsefloat(parnote_cstr(g->parnote.swap_amount));
    ParnoteSwapPreview pv = parnote_compute_swap_preview(
        m, g->parnote.swap_pair, g->parnote.swap_sell_sol, amt.ok ? amt.val : 0.0);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (pv.valid) {
        char const *in_sym  = g->parnote.swap_sell_sol ? "SOL" : parnote_swap_assets[g->parnote.swap_pair];
        char const *out_sym = g->parnote.swap_sell_sol ? parnote_swap_assets[g->parnote.swap_pair] : "SOL";
        ImGui::Text("Indicative Bid / Ask: %.6f / %.6f", pv.bid_rate, pv.ask_rate);
        ImGui::Text("Estimated Output:     %.6f %s", pv.out_amount, out_sym);
        ImGui::Text("1%% Price Bound:       min %.6f %s / max %.6f %s",
                    pv.min_out_1pct, out_sym, pv.max_in_1pct, in_sym);
    } else if (!amt.ok || amt.val <= 0.0) {
        ImGui::TextDisabled("Enter a positive amount to preview an indicative quote.");
    } else {
        ImGui::TextDisabled(m->err[0] ? "No quote: the maker did not answer. Open Maker "
                                        "to see why, or wait for the next poll."
                                      : "Waiting for an indicative maker quote...");
    }
}
