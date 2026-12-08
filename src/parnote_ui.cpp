// Parnote Studio panes (Telemetry, Maker, Swap, Inspector), their
// requests to walletd (Studio's only source for nodes, mirror and maker:
// it makes no network request of its own), the top bar's node and Tor
// pills, and the walletd connection (parnote_ipc.cpp) behind every pane
// and the engine's wallet lock. Zero STL, zero implot.h (calls C-ABI functions from
// parnote_plot.h).

static void parnote_ui_ensure(Gui *g)
{
    if (g->parnote.inited) {
        return;
    }
    g->parnote.inited        = 1;
    g->parnote.start_ticks   = g->sched.now;
    g->parnote.swap_sell_sol = 1;
    g->parnote.inspsel       = -1;
    g->parnote.wd.current    = -1;
    g->parnote.wd.torseq     = -1;
    g->parnote.wd.receiptcap = PIPC_MAXFRAME;
    g->parnote.wd.receipt    = alloc<u8>(&g->perm, PIPC_MAXFRAME);
    parnote_copy_cstr(g->parnote.swap_amount, sizeof(g->parnote.swap_amount), "1.0");
    parnote_copy_cstr(g->parnote.swap_slippage, sizeof(g->parnote.swap_slippage), "100");
}

static i64 parnote_cfg_poll_us(Gui *g)
{
    Str v = g->config ? trim(cfgget(g->config, "parnote", "", "poll_seconds", 0)) : Str{};
    Int n = v.len ? parseint(v) : Int{10, 1};
    i64 sec = n.ok ? n.val : 10;
    sec = sec < 2 ? 2 : sec > 3600 ? 3600 : sec;
    return sec * 1000000;
}

// The escrow tag of the Swap pane's pair (zephyr:ZPH and so on), which
// maker.market asks about.
static Str parnote_market_asset(Gui *g, Arena *a)
{
    i32 pair = g->parnote.swap_pair;
    pair = pair<0 || pair>=countof(parnote_swap_assets) ? 0 : pair;
    return concat(a, "zephyr:", parnote_cstr(parnote_swap_assets[pair]));
}

static void parnote_wd_tick(Gui *g);

// Studio's polls are walletd requests, never HTTP: telemetry.nodes while
// Telemetry shows, maker.market while Maker or Swap shows, and status
// (for its balances) while Swap shows, each one in flight at most, on
// the poll_seconds cadence and only while walletd is READY. walletd
// fetches each over Tor or refuses (E_TOR_DOWN): nothing here can reach
// the clear net. With no Parnote pane shown, or no walletd, no timer is
// set.
static void parnote_poll_tick(Gui *g)
{
    parnote_ui_ensure(g);
    parnote_wd_tick(g);
    ParnoteUi      *p = &g->parnote;
    ParnoteWalletd *w = &p->wd;
    if (!p->vis_telemetry && !p->vis_maker && !p->vis_swap) {
        return;
    }
    if (g->enginekind==ENGINE_FAKE || w->phase!=PWD_READY) {
        return;
    }
    i64 interval = parnote_cfg_poll_us(g);
    if (!p->next_poll || g->sched.now >= p->next_poll) {
        Arena a = g->frame;
        if (p->vis_telemetry) {
            parnote_wd_telemetry(w, g->os, a);
        }
        if (p->vis_maker || p->vis_swap) {
            Str asset = parnote_market_asset(g, &a);
            parnote_wd_market(w, g->os, a, asset);
        }
        if (p->vis_swap) {
            parnote_wd_status(w, g->os, a);
        }
        p->next_poll = g->sched.now + interval;
    }
    schedat(&g->sched, p->next_poll, DUE_APP);
}

static void parnote_torpill(Gui *, Arena);
static void parnote_wdpill(Gui *, Arena);

// The Parnote monogram, P over two bars, as parnote.org draws it on a
// 64-unit square: a paper tile, the P in ink, the bars in the accent,
// the same on either theme, as the window's icon is. Drawn here from
// its outline, never fetched: every edge lands on a whole pixel, so it
// stays crisp at the menu bar's size, and the bowl's arcs follow the
// edges snapped.
static void parnote_mark(ImDrawList *dl, ImVec2 at, f32 size)
{
    // sin of each sixteenth of a quarter turn's half: the arcs' steps
    static f32 const sins[] = {
        0.0f, 0.19509f, 0.38268f, 0.55557f, 0.70711f, 0.83147f, 0.92388f, 0.98079f, 1.0f,
    };
    u32 const paper = IM_COL32(0xf6, 0xf3, 0xec, 255);
    u32 const ink   = IM_COL32(0x1a, 0x1d, 0x1b, 255);
    u32 const green = IM_COL32(0x2f, 0x5d, 0x50, 255);
    f32 ox = (f32)(i32)(at.x + 0.5f);
    f32 oy = (f32)(i32)(at.y + 0.5f);
    auto X = [&](f32 u) { return ox + (f32)(i32)(u*size/64 + 0.5f); };
    auto Y = [&](f32 u) { return oy + (f32)(i32)(u*size/64 + 0.5f); };
    i32 const n = countof(sins) - 1;

    dl->AddRectFilled(v2(ox, oy), v2(X(64), Y(64)), paper, size*6/64);
    // M11 11 H39 A14 14 0 0 1 53 25 H45 A6 6 0 0 0 39 19 H19 V53 H11 Z
    f32 cx = X(39), cy = Y(25);
    f32 rx = X(53) - cx, ry = cy - Y(11);
    dl->PathLineTo(v2(X(11), Y(11)));
    for (i32 i = 0; i <= n; i++) {
        dl->PathLineTo(v2(cx + rx*sins[i], cy - ry*sins[n-i]));
    }
    rx = X(45) - cx;
    ry = cy - Y(19);
    for (i32 i = n; i >= 0; i--) {
        dl->PathLineTo(v2(cx + rx*sins[i], cy - ry*sins[n-i]));
    }
    dl->PathLineTo(v2(X(19), Y(19)));
    dl->PathLineTo(v2(X(19), Y(53)));
    dl->PathLineTo(v2(X(11), Y(53)));
    dl->PathFillConcave(ink);
    dl->AddRectFilled(v2(X(25), Y(31)), v2(X(53), Y(39)), green);
    dl->AddRectFilled(v2(X(25), Y(45)), v2(X(53), Y(53)), green);
}

// The mark at the menu bar's left, before the menus (drawmenubar).
static void parnote_drawbrand(Gui *g)
{
    f32    h    = ImGui::GetWindowHeight();
    f32    size = (f32)(i32)(ImGui::GetFontSize() + 0.5f);
    ImVec2 p    = ImGui::GetCursorScreenPos();
    f32    y    = ImGui::GetWindowPos().y + (f32)(i32)((h - size)/2 + 0.5f);
    ImGui::Dummy(v2(size, size));
    parnote_mark(ImGui::GetWindowDrawList(), v2(p.x, y), size);
    itemtip("Parnote Studio");
    (void)g;
}

// A status pill of the top bar: a dot in the state's color, then its
// label in the bar's own text color (dimmed while there is nothing to
// report), so that the words read the same whatever the state's color.
// id keeps the button's identity while its label changes. Returns
// whether it was clicked.
static b32 parnote_pill(Gui *g, Arena scratch, Str label, char const *id, u32 col, b32 dim)
{
    Arena a   = scratch;
    f32   sc  = g->scale;
    f32   dot = 4*sc;
    Str   text = concat(&a, concat(&a, "    ", label), parnote_cstr(id));
    ImGui::PushStyleColor(ImGuiCol_Text, dim ? g->pal->paneldim : g->pal->paneltext);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    b32 hit = ImGui::SmallButton(parnote_z(&a, text));
    ImGui::PopStyleColor(2);
    ImVec2 p0 = ImGui::GetItemRectMin();
    ImVec2 p1 = ImGui::GetItemRectMax();
    f32    lead = ImGui::CalcTextSize("    ").x;
    ImVec2 c  = v2(p0.x + ImGui::GetStyle().FramePadding.x + lead/2 - sc,
                   (f32)(i32)((p0.y + p1.y)/2 + 0.5f));
    ImGui::GetWindowDrawList()->AddCircleFilled(c, dot, col);
    return hit;
}

// The top bar's Parnote controls, after the menus (drawmenubar): the
// three workspaces as buttons, the one in use filled as a toggle that
// is on, each with its Ctrl/Cmd+1 to +3 in its tip, then the status
// pills in the order each depends on the one before: walletd, its Tor,
// and the two Zephyr nodes it reads over Tor.
// The node pill only reads walletd's last telemetry.nodes answer: it
// starts no request of its own (parnote_poll_tick asks walletd only
// while Telemetry is shown), and a click on it shows Telemetry, which
// then asks. The Tor pill reads only walletd's net.state
// (parnote_torpill).
static void parnote_drawtopbar(Gui *g, Arena scratch)
{
    parnote_ui_ensure(g);
    static i32 const modes[] = {PRESET_TAKER, PRESET_MAKER, PRESET_CONTRIBUTOR};
    static char const * const tips[] = {
        "the walletd swap flow beside dual-node Telemetry over the Inspector",
        "maker book, spreads and oracle charts beside Telemetry and the Inspector",
        "the coding workspace, with Telemetry and the Inspector in the right column",
    };
    static_assert(countof(tips) == countof(modes));

    ImGui::Separator();
    ImGui::PushID("parnotemodes");
    for (i32 i = 0; i < countof(modes); i++) {
        Arena t      = scratch;
        Str   name   = presetnames[modes[i]];
        b32   active = g->layout.name == name;
        ImGui::PushStyleColor(ImGuiCol_Button, active ? g->pal->btnon : 0);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? g->pal->btnonhover : g->pal->rowhover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, active ? g->pal->btnonhover : g->pal->rowpress);
        b32 pick = ImGui::SmallButton(parnote_z(&t, name));
        ImGui::PopStyleColor(3);
        itemnamed(g, concat(&t, "mode ", name));
        axselected(g, active);
        char const *key = layoutkey(g, &t, modes[i]);
        itemtip("%.*s workspace (%s): %s%s", (int)name.len, (char const *)name.data, key ? key : "", tips[i],
                active ? ". In use." : ".");
        if (pick) {
            picklayoutnum(g, modes[i]);
        }
    }
    ImGui::PopID();

    ImGui::Separator();
    parnote_wdpill(g, scratch);
    parnote_torpill(g, scratch);
    ParnoteWalletd *wd = &g->parnote.wd;
    i32 st  = parnote_pill_state(&wd->telem, g->parnote.vis_telemetry, wd->phase!=PWD_OFF);
    u32 col = st==PARNOTE_PILL_SYNCED   ? g->pal->ok :
              st==PARNOTE_PILL_DIVERGED || st==PARNOTE_PILL_TORDOWN ? g->pal->bad :
              st==PARNOTE_PILL_DEGRADED || st==PARNOTE_PILL_WAITING ||
              st==PARNOTE_PILL_UNCONFIGURED ? g->pal->amber :
              g->pal->paneldim;
    b32 open = parnote_pill(g, scratch, parnote_cstr(parnote_pill_labels[st]), "##zphpill", col,
                            st==PARNOTE_PILL_NOWALLETD || st==PARNOTE_PILL_IDLE);
    itemnamed(g, "parnote node pill");
    itemtip("%s", st==PARNOTE_PILL_NOWALLETD
        ? "Dual-node Zephyr status, fed only by walletd over Tor. No walletd is "
          "connected, so Studio shows no node. Click to open Telemetry."
        : st==PARNOTE_PILL_IDLE
        ? "Dual-node Zephyr status. Idle: walletd is asked only while Telemetry "
          "is open. Click to open Telemetry."
        : st==PARNOTE_PILL_TORDOWN
        ? "walletd's Tor is not READY: it refused telemetry and made no network call. "
          "Click for Telemetry."
        : st==PARNOTE_PILL_UNCONFIGURED
        ? "walletd has no Node A and Node B configured. Click for Telemetry."
        : st==PARNOTE_PILL_SYNCED
        ? "Node A and Node B agree on height and top block hash. Click for Telemetry."
        : st==PARNOTE_PILL_DIVERGED
        ? "Node A and Node B disagree on height or top block hash. Click for Telemetry."
        : st==PARNOTE_PILL_DEGRADED
        ? "A node did not answer walletd over Tor. Click for Telemetry."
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
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
}

static void drawparnote_telemetry(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteWalletd   *w = &g->parnote.wd;
    ParnoteTelemetry *t = &w->telem;
    Arena             a = g->frame;

    ImGui::PushTextWrapPos(0);  // every line of the pane wraps at its edge
    ImGui::TextDisabled("Read-only: walletd compares Node A and Node B block by block and "
                        "checks the mirror, strictly over arti Tor. Studio sends no request "
                        "of its own.");
    ImGui::Spacing();
    if (w->phase != PWD_READY) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Refresh##Telem")) {
        g->parnote.next_poll = 0;
        scheddirty(&g->sched);
    }
    if (w->phase != PWD_READY) {
        ImGui::EndDisabled();
    }
    itemtip("Ask walletd for telemetry.nodes now");
    ImGui::SameLine();
    i32 st  = parnote_pill_state(t, 1, w->phase!=PWD_OFF);
    u32 col = st==PARNOTE_PILL_SYNCED   ? g->pal->ok :
              st==PARNOTE_PILL_DIVERGED || st==PARNOTE_PILL_TORDOWN ? g->pal->bad :
              st==PARNOTE_PILL_NOWALLETD ? g->pal->paneldim : g->pal->amber;
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(parnote_pill_labels[st] + 5);  // without "ZPH: "
    ImGui::PopStyleColor();

    ImGui::Spacing();
    if (w->phase == PWD_OFF) {
        parnote_empty("walletd is not connected. Telemetry travels only through walletd over "
                      "Tor, so Studio shows no node until walletd runs.");
    } else if (t->src == PARNOTE_TSRC_TORDOWN) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
        ImGui::TextWrapped("Tor (arti) is not READY: walletd refused telemetry and made no "
                           "network call. There is no clear-net fallback.");
        ImGui::PopStyleColor();
    } else if (t->src == PARNOTE_TSRC_UNCONFIGURED) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->amber);
        ImGui::TextWrapped("walletd has no Node A and Node B configured (zephyr_node_a and "
                           "zephyr_node_b in walletd.json, or --allow-devnet-https-over-tor "
                           "for the Devnet defaults).");
        ImGui::PopStyleColor();
    } else if (t->src == PARNOTE_TSRC_ERROR) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
        ImGui::TextWrapped("walletd refused telemetry: %s", t->why);
        ImGui::PopStyleColor();
    } else if (t->src == PARNOTE_TSRC_OK && t->agreement[0]) {
        ImGui::TextDisabled("walletd's verdict: %s%s%s (max height skew %lld)", t->agreement,
                            t->agreement_reason[0] ? ", " : "", t->agreement_reason,
                            (long long)t->max_skew);
    }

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
        // Nothing is waited for while walletd is away or was never asked
        b32 idle = w->phase!=PWD_READY || t->src==PARNOTE_TSRC_TORDOWN ||
                   t->src==PARNOTE_TSRC_UNCONFIGURED || t->src==PARNOTE_TSRC_ERROR;

        for (i32 k = 0; k < 2; k++) {
            ParnoteNodeInfo *n = k ? &t->node_b : &t->node_a;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            Str name = k ? Str("Node B") : Str("Node A");
            if (n->url[0]) {
                name = concat(&a, concat(&a, name, " "), parnote_cstr(n->url));
            }
            ImGui::TextUnformatted((char const *)name.data, (char const *)name.data + name.len);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(n->ok ? "OK" : n->err[0] ? n->err : idle ? "-" : "Waiting...");
            ImGui::TableNextColumn();
            if (n->ok) ImGui::Text("%lld", (long long)n->height);
            else ImGui::TextUnformatted("-");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(n->top_hash[0] ? n->top_hash : "-");
        }

        ParnoteMirrorInfo *m = &t->mirror;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        Str mname = m->url[0] ? concat(&a, "Mirror ", parnote_cstr(m->url)) : Str("Mirror");
        ImGui::TextUnformatted((char const *)mname.data, (char const *)mname.data + mname.len);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(!m->configured && t->src==PARNOTE_TSRC_OK ? "not configured" :
                               m->ok ? "HEALTHY" : m->err[0] ? m->err : idle ? "-" : "Waiting...");
        ImGui::TableNextColumn();
        if (m->ok && m->slot > 0) ImGui::Text("slot %lld", (long long)m->slot);
        else ImGui::TextUnformatted("-");
        ImGui::TableNextColumn();
        if (m->ok) ImGui::Text("next leaf %lld", (long long)m->next_leaf);
        else ImGui::TextUnformatted("-");

        ImGui::EndTable();
    }

    ImGui::Spacing();
    f64 lo = 0.0, hi = 0.0;
    if (t->count && parnote_height_bounds(t->a_height, t->b_height, t->count, &lo, &hi)) {
        parnote_plot_heights("Node A vs Node B Heights##TelemPlot",
                             t->ts, t->a_height, t->b_height, t->count, lo, hi);
    } else {
        parnote_empty("No height samples yet: the chart fills in once walletd sees both nodes "
                      "answer with a height.");
    }
    ImGui::PopTextWrapPos();
}

static void drawparnote_maker(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteMakerState *m = &g->parnote.wd.maker;

    ImGui::PushTextWrapPos(0);  // every line of the pane wraps at its edge
    ImGui::TextDisabled("Read-only: the maker's announced pairs, indicative "
                        "spreads and oracle, fetched by walletd over Tor (maker.market).");
    ImGui::Spacing();
    if (g->parnote.wd.phase != PWD_READY) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Refresh##Maker")) {
        g->parnote.next_poll = 0;
        scheddirty(&g->sched);
    }
    if (g->parnote.wd.phase != PWD_READY) {
        ImGui::EndDisabled();
    }
    itemtip("Ask walletd for the maker announcement and indicative quote now");
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    if (m->ok) {
        ImGui::Text("Maker %s   Spot %.4f   MA %.4f   Reserve ratio %.1f%%",
                    m->maker_id[0] ? m->maker_id : "(devnet)",
                    m->spot, m->ma, m->rr_pct);
    } else if (m->err[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
        ImGui::Text("Error: %s", m->err);
        ImGui::PopStyleColor();
    } else if (g->parnote.wd.phase != PWD_READY) {
        ImGui::TextDisabled("walletd is not connected: the maker is reached only through "
                            "walletd over Tor.");
    } else {
        ImGui::TextDisabled("Waiting for walletd's maker.market answer...");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (!m->npairs) {
        parnote_empty(m->err[0] ? "No pairs: the maker did not answer. Refresh to try again."
                      : g->parnote.wd.phase!=PWD_READY
                      ? "No pairs: they show once walletd is connected."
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

    // walletd's read-only maker inventory (maker.inventory), asked once
    // a connection: Milestone 2 keeps maker admin actions out of the GUI
    ParnoteWalletd *w = &g->parnote.wd;
    if (w->phase==PWD_READY && !g->parnote.invasked) {
        g->parnote.invasked = parnote_wd_inventory(w, g->os, g->frame);
    }
    ImGui::Spacing();
    if (w->phase != PWD_READY) {
        ImGui::TextDisabled("walletd maker inventory: walletd is not connected.");
    } else if (!w->invgot) {
        ImGui::TextDisabled("walletd maker inventory: asking...");
    } else if (!w->invenabled) {
        ImGui::TextDisabled("walletd maker inventory: off (%s).",
                            w->invreason[0] ? w->invreason : "no reason given");
    } else {
        ImGui::TextDisabled("walletd maker inventory: on.");
    }

    ImGui::Spacing();
    if (!m->hist_count) {
        parnote_empty("No quote history yet: the spread and oracle charts fill in "
                      "after the first indicative quote.");
        ImGui::PopTextWrapPos();
        return;
    }
    parnote_plot_spreads("Indicative Spreads (bps)##MakerSpreads",
                         m->ts, m->bid_hist, m->ask_hist, m->hist_count);
    ImGui::Spacing();
    parnote_plot_oracle("Oracle Spot, MA & Reserve Ratio##MakerOracle",
                        m->ts, m->spot_hist, m->ma_hist, m->rr_hist, m->hist_count);
    ImGui::PopTextWrapPos();
}


// parnote-walletd: connection, wallet lock, records

// Whether a Parnote pane is in front somewhere: while none is, nothing
// retries a walletd that is not there, so an idle window never wakes.
static b32 parnote_anyvisible(Gui *g)
{
    ParnoteUi *p = &g->parnote;
    return p->vis_telemetry || p->vis_maker || p->vis_swap || p->vis_inspector;
}

// Tell each engine that can hear it whether walletd is there (wallet.lock,
// WP5, see parnote_lock_want): the desktop tool is off while it is.
// Only hosts up and offering the cap: an older engine never had the tool
// lock to begin with, and is left as it is.
static void parnote_lockengines(Gui *g, b32 active, GuiHost *only)
{
    if (g->enginekind == ENGINE_FAKE) {
        return;
    }
    for (GuiHost *h = g->hosts; h; h = h->next) {
        if ((only && h!=only) || h->closing || !hostcap(h, "wallet.lock")) {
            continue;
        }
        if (!only && !h->up) {
            continue;
        }
        Arena a = newarena(g->cmdr);
        Buf   b(&a, 64);
        EvOut w = cmdopen(g, &b, CMD_WALLETLOCK, 0, h);
        putkey(&w.json, "active");
        putbool(&w.json, active);
        cmdsend(g, &w, a);
    }
}

// A host said hello: it hears of an open session at once, as one that
// was there all along heard of it as it opened.
static void parnote_lockhello(Gui *g, GuiHost *h)
{
    if (g->parnote.locksent) {
        parnote_lockengines(g, 1, h);
    }
}

// Whether a walletd socket is on disk: the default one, or one under a
// PARNOTE_WALLETD_DATA_DIR (parnote_sockpresent_at).
static b32 parnote_sockpresent(Gui *g)
{
    Arena a = g->frame;
    return parnote_sockpresent_at(g->os, a, userhome(g->os, &a));
}

// The engines' lock follows walletd's presence (parnote_lock_want),
// changes only. Each engine also watches the socket itself
// (parnote_lock_eval), so this is the second of two locks, not the only.
static void parnote_locksync(Gui *g)
{
    b32 want = parnote_lock_want(&g->parnote.wd, parnote_sockpresent(g));
    if (want != g->parnote.locksent) {
        g->parnote.locksent = want;
        parnote_lockengines(g, want, 0);
    }
}

// Connect to walletd when not connected: once at start, then, while a
// Parnote pane shows, again after 2 s doubling to 30 s.
static void parnote_wd_tick(Gui *g)
{
    ParnoteUi      *p = &g->parnote;
    ParnoteWalletd *w = &p->wd;
    if (g->enginekind==ENGINE_FAKE || !p->ipcbox) {
        return;
    }
    if (!w->ipc) {
        b32 due = !p->wdtried || (parnote_anyvisible(g) && g->sched.now >= w->nextretry);
        if (due) {
            p->wdtried = 1;
            Arena a    = g->frame;
            Str   path = parnote_ipc_path(&a, userhome(g->os, &a));
            char  why[160];
            why[0] = 0;
            w->ipc = parnote_ipc_open(path, p->ipcbox, PIPC_REC_FRAME, ++w->gen, 1, 0,
                                      why, sizeof(why));
            if (w->ipc) {
                p->invasked = 0;
                parnote_wd_connected(w, g->os, a);
            } else {
                parnote_copy_cstr(w->err, sizeof(w->err), parnote_cstr(why));
                i64 b = w->backoff_us*2;
                w->backoff_us = b<2000000 ? 2000000 : b>30000000 ? 30000000 : b;
                w->nextretry  = g->sched.now + w->backoff_us;
            }
            scheddirty(&g->sched);
        }
        if (!w->ipc && parnote_anyvisible(g)) {
            schedat(&g->sched, w->nextretry, DUE_APP);
        }
    }
    parnote_locksync(g);
}

static void parnote_ipc_record(Gui *g, Record r)
{
    ParnoteUi      *p = &g->parnote;
    ParnoteWalletd *w = &p->wd;
    parnote_ui_ensure(g);
    if (r.id!=w->gen || !w->ipc) {
        return;  // a connection let go already
    }
    Arena a     = g->frame;
    b32   ready = w->phase == PWD_READY;
    if (r.type == PIPC_REC_FRAME) {
        parnote_wd_frame(w, g->os, a, r.data, g->sched.now);
        if (!ready && w->phase==PWD_READY) {
            p->next_poll = 0;  // just connected: ask for what the panes show now
        }
    } else if (r.type == PIPC_REC_END) {
        parnote_wd_end(w, r.data);
        w->backoff_us = 0;
        w->nextretry  = g->sched.now + 2000000;
    }
    parnote_locksync(g);
    scheddirty(&g->sched);
}

// Export Receipt JSON's answer: write what receipt.get returned.
static void parnote_saved(Gui *g, Record r)
{
    ParnoteUi      *p = &g->parnote;
    ParnoteWalletd *w = &p->wd;
    if (r.id != p->saveask || !r.data.len) {
        return;  // another ask's, or cancelled
    }
    Arena a    = g->frame;
    Str   body = concat(&a, Str(w->receipt, w->receiptlen), "\n");
    if (!w->receiptlen) {
        parnote_copy_cstr(p->savestatus, sizeof(p->savestatus), "No receipt to export");
    } else if (!os_write(g->os, a, r.data, body)) {
        parnote_copy_cstr(p->savestatus, sizeof(p->savestatus),
                          concat(&a, "Cannot write ", r.data));
    } else {
        parnote_copy_cstr(p->savestatus, sizeof(p->savestatus),
                          concat(&a, "Exported to ", r.data));
    }
    scheddirty(&g->sched);
}

// Formatting

static i32 parnote_decimals(Str asset)
{
    return asset=="SOL" ? 9 : 12;  // every Zephyr asset has 12 (MAKER_API.md)
}

// Atomic units as a decimal: "1500000000" with 9 decimals is "1.5".
// Anything not a plain amount comes back as it is.
static Str parnote_fmtatomic(Arena *a, Str dec, i32 decimals)
{
    if (!parnote_isdec(dec)) {
        return dec;
    }
    Buf b(a, dec.len + decimals + 4);
    iz  whole = dec.len - decimals;
    if (whole <= 0) {
        putbyte(&b, '0');
    } else {
        print(&b, takehead(dec, whole));
    }
    iz last = -1;  // the last nonzero fraction digit
    for (iz i = 0; i < decimals; i++) {
        iz k = whole + i;
        if (k>=0 && dec.data[k]!='0') {
            last = i;
        }
    }
    if (last >= 0) {
        putbyte(&b, '.');
        for (iz i = 0; i <= last; i++) {
            iz k = whole + i;
            putbyte(&b, k<0 ? (u8)'0' : dec.data[k]);
        }
    }
    return finish(&b);
}

// The side of a pair that is not SOL, from its escrow tag (zephyr:ZPH).
static Str parnote_assetof(Str pair)
{
    iz colon = find(pair, ":");
    return colon>=0 ? cuthead(pair, colon+1) : pair;
}

// What an E_* code means for the person at the Swap pane (L4 only: the
// wire keeps the code, which shows beneath).
static char const *parnote_errtext(Str code)
{
    struct { char const *code, *text; } const t[] = {
        {"E_LOCKED",            "walletd's wallet is locked: unlock it where walletd runs."},
        {"E_BOUNDS",            "Outside walletd's policy bounds (walletd.json)."},
        {"E_QUOTE_STALE",       "The maker's firm quote changed or is expiring: prepare again."},
        {"E_NODES_DIVERGED",    "Node A and Node B disagree, or none is configured: walletd refuses."},
        {"E_NODE_UNREACHABLE",  "A Zephyr node did not answer walletd over Tor."},
        {"E_TOR_DOWN",          "Tor (arti) is not READY: walletd made no network call."},
        {"E_DEADLINE",          "The quote's timelock windows are unsafe."},
        {"E_MAKER_UNREACHABLE", "The maker did not answer walletd over Tor."},
        {"E_CAPACITY",          "Too many intents wait for confirmation."},
        {"E_IDEMPOTENT_REPLAY", "walletd saw this request already."},
        {"E_PARAMS",            "walletd refused a field Studio sent."},
        {"STUDIO_REFUSED",      "Studio's own check of walletd's answer failed, so nothing is shown."},
    };
    for (iz i = 0; i < countof(t); i++) {
        if (code == parnote_cstr(t[i].code)) {
            return t[i].text;
        }
    }
    return "walletd refused the prepare.";
}

static u32 parnote_torcolor(Gui *g, i32 tor)
{
    return tor==PTOR_READY   ? g->pal->ok :
           tor==PTOR_BLOCKED ? g->pal->bad :
           tor==PTOR_BOOTSTRAPPING ? g->pal->amber : g->pal->paneldim;
}

// The first pill: the walletd connection itself, which every other pill
// and pane depends on. It reads only the connection's phase. A click
// shows the Inspector at its Network section and tries walletd again.
static void parnote_wdpill(Gui *g, Arena scratch)
{
    ParnoteWalletd *w = &g->parnote.wd;
    b32 ready = w->phase == PWD_READY;
    b32 off   = w->phase == PWD_OFF;
    Str label = ready ? Str("walletd: READY") : off ? Str("walletd: OFF")
                                                    : Str("walletd: CONNECTING");
    u32 col   = ready ? g->pal->ok : off ? g->pal->paneldim : g->pal->amber;
    b32 open  = parnote_pill(g, scratch, label, "##wdpill", col, off);
    itemnamed(g, "parnote walletd pill");
    itemtip("%s", ready
        ? "parnote-walletd is connected over local IPC. It holds the keys and does all "
          "network traffic; Studio holds none. Click for the Inspector."
        : off
        ? "parnote-walletd is not connected: the wallet counts as locked and every Parnote "
          "pane is read-only and empty. Click for the Inspector, and to try again."
        : "Connecting to parnote-walletd over local IPC. Click for the Inspector.");
    if (open) {
        setpane(g, PANE_INSPECTOR, 1);
        g->parnote.inspnet      = 1;
        g->parnote.wd.nextretry = 0;  // and try walletd again now
        scheddirty(&g->sched);
    }
}

// The second pill, after walletd's: Tor as walletd's net.state last
// said, or NO WALLETD. A click shows the Inspector at its Network section.
static void parnote_torpill(Gui *g, Arena scratch)
{
    ParnoteWalletd *w   = &g->parnote.wd;
    i32             tor = w->phase==PWD_OFF || w->tor<0 || w->tor>=PTOR_COUNT ? PTOR_NONE : w->tor;
    Arena           a   = scratch;
    Str label = concat(&a, "Tor (arti): ", parnote_tornames[tor]);
    b32 open  = parnote_pill(g, a, label, "##torpill", parnote_torcolor(g, tor), tor==PTOR_NONE);
    itemnamed(g, "parnote tor pill");
    itemtip("%s", tor==PTOR_READY
        ? "walletd's Tor is READY, strict fail-closed: every swap byte goes over arti. "
          "Click for the Inspector."
        : tor==PTOR_BOOTSTRAPPING
        ? "walletd's Tor is bootstrapping: Prepare waits for READY. Click for the Inspector."
        : tor==PTOR_BLOCKED
        ? "walletd's Tor is BLOCKED: walletd sends nothing, with no clear-net fallback. "
          "Click for the Inspector."
        : "No walletd connected: the Swap pane cannot prepare. Click for the Inspector.");
    if (open) {
        setpane(g, PANE_INSPECTOR, 1);
        g->parnote.inspnet       = 1;
        g->parnote.wd.nextretry  = 0;  // and try walletd again now
        scheddirty(&g->sched);
    }
}

// One label and value row of a two-column table.
static void parnote_row(char const *label, Str value)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    if (value.len) {
        ImGui::TextUnformatted((char const *)value.data, (char const *)value.data + value.len);
    } else {
        ImGui::TextUnformatted("-");
    }
}

static Str parnote_jsonshow(Json *v)
{
    return v->type==JSON_STRING ? v->str : v->type==JSON_MISSING ? Str{} : v->raw;
}

// A checked summary's rows, read again from its canonical form.
static void parnote_summary(Gui *g, Arena scratch, ParnoteSwap *s)
{
    Arena   a = scratch;
    JsonDoc d = jsonparse(&a, Str((u8 *)s->jcs, s->jcslen));
    if (!d.ok) {
        return;
    }
    Json *j      = d.root;
    Str   pair   = jsonstr(jsonget(j, "pair"));
    Str   asset  = parnote_assetof(pair);
    b32   sellsol = jsonstr(jsonget(j, "direction")) == "sol_to_zph";
    Str   insym  = sellsol ? Str("SOL") : asset;
    Str   outsym = sellsol ? asset : Str("SOL");
    i32   indec  = parnote_decimals(insym);
    i32   outdec = parnote_decimals(outsym);
    auto  amt = [&](char const *key, Str sym, i32 dec) {
        Str v = jsonstr(jsonget(j, parnote_cstr(key)));
        return v.len ? concat(&a, concat(&a, parnote_fmtatomic(&a, v, dec), " "), sym) : Str{};
    };
    if (!ImGui::BeginTable("##SwapSummary", 2, ImGuiTableFlags_RowBg |
                           ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 200*g->scale);
    ImGui::TableSetupColumn("Value");
    parnote_row("Network",            jsonstr(jsonget(j, "network")));
    parnote_row("Pair",               pair);
    parnote_row("Direction",          jsonstr(jsonget(j, "direction")));
    parnote_row("Amount in",          amt("amount_in", insym, indec));
    parnote_row("Quoted out",         amt("quoted_out", outsym, outdec));
    parnote_row("Minimum out",        amt("min_out", outsym, outdec));
    parnote_row("Max slippage (bps)", parnote_jsonshow(jsonget(j, "max_slippage_bps")));
    if (jsonget(j, "taker_role")->type == JSON_STRING) {
        // The fee lines walletd checked against the maker's own math
        parnote_row("Your role",         jsonstr(jsonget(j, "taker_role")));
        parnote_row("You lock (SOL)",    amt("taker_sol_debit_lamports", "SOL", 9));
        parnote_row("You receive (SOL)", amt("taker_sol_credit_lamports", "SOL", 9));
        parnote_row("Escrow vault",      amt("vault_required_lamports", "SOL", 9));
        parnote_row("Deployer fee (bps)", parnote_jsonshow(jsonget(j, "deployer_fee_bps")));
    }
    parnote_row("Deployer fee",       amt("deployer_fee_lamports", "SOL", 9));
    parnote_row("Claim stipend",      amt("claim_stipend_lamports", "SOL", 9));
    parnote_row("Maker",              jsonstr(jsonget(j, "maker_id")));
    parnote_row("Firm quote",         jsonstr(jsonget(j, "firm_quote_id")));
    parnote_row("Ready window (s)",   parnote_jsonshow(jsonget(j, "t0_offset_s")));
    parnote_row("Claim window (s)",   parnote_jsonshow(jsonget(j, "claim_window_s")));
    parnote_row("T_2 offset (s)",     parnote_jsonshow(jsonget(j, "t2_offset_s")));
    parnote_row("Zephyr confirmations", parnote_jsonshow(jsonget(j, "target_min_conf")));
    parnote_row("Node A height", parnote_jsonshow(jsonget(jsonget(j, "node_a"), "height")));
    parnote_row("Node B height", parnote_jsonshow(jsonget(jsonget(j, "node_b"), "height")));
    parnote_row("Summary digest", parnote_cstr(s->digest));
    ImGui::EndTable();
}

// The prepare Studio would send now, from the pane's fields and the
// maker's announcement and indicative quote. Its why, if it cannot go.
static Str parnote_buildprep(Gui *g, Arena *a, ParnotePrepareReq *r)
{
    ParnoteUi         *p    = &g->parnote;
    ParnoteMakerState *m    = &p->wd.maker;
    i32                pair = p->swap_pair;
    *r = {};
    if (pair<0 || pair>=countof(parnote_swap_assets)) {
        return "pick a pair";
    }
    Str asset  = parnote_cstr(parnote_swap_assets[pair]);
    Str insym  = p->swap_sell_sol ? Str("SOL") : asset;
    Str outsym = p->swap_sell_sol ? asset : Str("SOL");
    parnote_copy_cstr(r->pair, sizeof(r->pair), concat(a, "zephyr:", asset));
    parnote_copy_cstr(r->direction, sizeof(r->direction),
                      p->swap_sell_sol ? Str("sol_to_zph") : Str("zph_to_sol"));
    parnote_copy_cstr(r->maker_id, sizeof(r->maker_id), parnote_cstr(m->maker_id));
    Int bps = parseint(trim(parnote_cstr(p->swap_slippage)));
    r->max_slippage_bps = bps.ok ? bps.val : -1;
    if (!parnote_amount_atomic(parnote_cstr(p->swap_amount), parnote_decimals(insym),
                               r->amount_in, sizeof(r->amount_in))) {
        return "enter a positive amount, with at most the asset's decimals";
    }
    Float amt = parsefloat(parnote_cstr(p->swap_amount));
    ParnoteSwapPreview pv = parnote_compute_swap_preview(m, pair, p->swap_sell_sol,
                                                         amt.ok ? amt.val : 0.0);
    Str minout = trim(parnote_cstr(p->swap_minout));
    if (minout.len) {
        if (!parnote_amount_atomic(minout, parnote_decimals(outsym),
                                   r->min_out, sizeof(r->min_out))) {
            return "the minimum output is not a positive amount";
        }
    } else if (pv.valid) {
        f64 scale = outsym=="SOL" ? 1e9 : 1e12;
        i64 least = parnote_min_out(pv.out_amount*scale, r->max_slippage_bps);
        if (least > 0) {
            Buf b(a, 24);
            print(&b, least);
            parnote_copy_cstr(r->min_out, sizeof(r->min_out), finish(&b));
        }
    }
    Buf rates(a, 64);
    printfloat(&rates, pv.bid_rate, 8);
    putbyte(&rates, '/');
    printfloat(&rates, pv.ask_rate, 8);
    parnote_copy_cstr(r->quote_id, sizeof(r->quote_id),
                      pv.valid ? parnote_viewid(a, r, finish(&rates)) : Str{});
    return parnote_wd_prepwhy(&p->wd, r);
}

// walletd's balances (status.balances): SOL in lamports and the Zephyr
// assets in atomic units, shown with 9 and 12 decimals. Null is unknown,
// never zero.
static void parnote_balances(Gui *g, Arena scratch, ParnoteWalletd *w)
{
    Arena            a = scratch;
    ParnoteBalances *b = &w->bal;
    if (w->phase != PWD_READY) {
        ImGui::TextDisabled("Balances: walletd is not connected.");
        return;
    } else if (!b->known) {
        ImGui::TextDisabled("Balances: unknown (walletd's wallet backends have not reported).");
        return;
    }
    if (!ImGui::BeginTable("##SwapBalances", 2, ImGuiTableFlags_RowBg |
                           ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Asset", ImGuiTableColumnFlags_WidthFixed, 120*g->scale);
    ImGui::TableSetupColumn("Balance");
    Str sol = b->solknown
        ? concat(&a, parnote_fmtatomic(&a, parnote_cstr(b->sol_lamports), 9), " SOL")
        : concat(&a, "unknown", b->solerr[0] ? concat(&a, ": ", parnote_cstr(b->solerr)) : Str{});
    parnote_row("SOL", sol);
    for (i32 i = 0; i < countof(parnote_swap_assets); i++) {
        Str v = parnote_cstr(b->zephyr[i]);
        Str z = b->zknown && v.len
            ? concat(&a, parnote_fmtatomic(&a, v, 12), concat(&a, " ", parnote_cstr(parnote_swap_assets[i])))
            : concat(&a, "unknown", b->zerr[0] ? concat(&a, ": ", parnote_cstr(b->zerr)) : Str{});
        parnote_row(parnote_swap_assets[i], z);
    }
    ImGui::EndTable();
    ImGui::TextDisabled("%s%s%s", b->zbackend[0] ? "Zephyr backend " : "", b->zbackend,
                        b->stale ? " (stale snapshot)" : "");
}

static void parnote_showerr(Gui *g, ParnoteWalletd *w)
{
    if (!w->preperr[0]) {
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
    ImGui::TextWrapped("%s", parnote_errtext(parnote_cstr(w->prepcode)));
    ImGui::PopStyleColor();
    ImGui::TextDisabled("%s", w->preperr);
}

static void drawparnote_swap(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteUi         *p = &g->parnote;
    ParnoteMakerState *m = &p->wd.maker;
    ParnoteWalletd    *w = &p->wd;
    Arena              a = g->frame;

    ImGui::PushTextWrapPos(0);  // every line of the pane wraps at its edge
    ImGui::TextDisabled("Studio prepares; only walletd's own confirmer can approve. "
                        "No key is held here.");
    ImGui::Spacing();
    parnote_balances(g, a, w);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    f32 field = 220 * g->scale;
    ImGui::SetNextItemWidth(field);
    ImGui::Combo("Pair", &p->swap_pair, parnote_swap_labels, countof(parnote_swap_labels));
    i32 dir = p->swap_sell_sol ? 0 : 1;
    if (ImGui::RadioButton("Sell SOL", dir == 0)) {
        p->swap_sell_sol = 1;
    }
    itemtip("sol_to_zph: you lock SOL in the escrow and receive the paired asset");
    ImGui::SameLine();
    if (ImGui::RadioButton("Buy SOL", dir == 1)) {
        p->swap_sell_sol = 0;
    }
    itemtip("zph_to_sol: you send the paired asset and receive SOL from the escrow");
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("Amount", p->swap_amount, sizeof(p->swap_amount),
                     ImGuiInputTextFlags_CharsDecimal);
    itemtip("What you give: SOL when selling SOL, the paired asset when buying SOL");
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("Max slippage (bps)", p->swap_slippage, sizeof(p->swap_slippage),
                     ImGuiInputTextFlags_CharsDecimal);
    itemtip("The minimum output is the indicative estimate less this many basis points. "
            "walletd caps it by its own policy.");
    ImGui::SetNextItemWidth(field);
    ImGui::InputText("Minimum out (optional)", p->swap_minout, sizeof(p->swap_minout),
                     ImGuiInputTextFlags_CharsDecimal);
    itemtip("An explicit minimum output, in whole units: overrides the slippage estimate");

    Float amt = parsefloat(parnote_cstr(p->swap_amount));
    ParnoteSwapPreview pv = parnote_compute_swap_preview(
        m, p->swap_pair, p->swap_sell_sol, amt.ok ? amt.val : 0.0);
    ImGui::Spacing();
    if (pv.valid) {
        char const *out_sym = p->swap_sell_sol ? parnote_swap_assets[p->swap_pair] : "SOL";
        ImGui::Text("Indicative bid / ask: %.6f / %.6f", pv.bid_rate, pv.ask_rate);
        ImGui::Text("Estimated output:     %.6f %s", pv.out_amount, out_sym);
    } else if (!amt.ok || amt.val <= 0.0) {
        ImGui::TextDisabled("Enter a positive amount to preview an indicative quote.");
    } else if (w->phase != PWD_READY) {
        ImGui::TextDisabled("No indicative quote: walletd is not connected.");
    } else {
        ImGui::TextDisabled(m->err[0] ? "No indicative quote: walletd could not get one. Open "
                                        "Maker to see why, or wait for the next poll."
                                      : "Waiting for an indicative maker quote from walletd...");
    }

    ImGui::Spacing();
    ParnotePrepareReq req = {};
    Str               why = parnote_buildprep(g, &a, &req);
    if (why.len) {
        ImGui::BeginDisabled();
    }
    b32 prep = ImGui::Button("Prepare Swap");
    if (why.len) {
        ImGui::EndDisabled();
    }
    itemtip("walletd re-fetches the firm quote over Tor, checks its bounds and both "
            "Zephyr nodes, and returns a summary with a 6-digit confirm code");
    if (why.len) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->amber);
        ImGui::TextWrapped("Prepare is off: %.*s", (int)why.len, (char const *)why.data);
        ImGui::PopStyleColor();
    } else if (w->prepid) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Preparing: walletd is fetching the firm quote over Tor...");
    }
    if (prep && !why.len) {
        parnote_wd_prepare(w, g->os, a, &req);
    }
    parnote_showerr(g, w);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (w->current<0 || w->current>=w->nswaps) {
        parnote_empty("No prepared swap. A prepared swap's summary and confirm code show here.");
        ImGui::PopTextWrapPos();
        return;
    }
    ParnoteSwap *s        = &w->swaps[w->current];
    b32          prepared = parnote_cstr(s->state) == "prepared";
    ImGui::Text("Confirm code");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, prepared ? g->pal->ok : g->pal->dim);
    ImGui::Text("%.3s %.3s", s->code, s->code+3);
    ImGui::PopStyleColor();
    itemtip("Studio computed this code from walletd's summary itself and it agrees. Type it in "
            "walletd's own confirmer (its window or terminal), never here.");
    ImGui::SameLine();
    if (prepared && s->deadline_us > g->sched.now) {
        i64 left = (s->deadline_us - g->sched.now + 999999) / 1000000;
        ImGui::Text("   expires in %lld s", (long long)left);
        if (p->vis_swap) {
            i64 next = s->deadline_us - (left-1)*1000000;  // the next whole second
            schedat(&g->sched, next, DUE_APP);
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, parnote_cstr(s->state)=="confirmed" ? g->pal->ok
                                                                                 : g->pal->amber);
        ImGui::Text("   %s%s%s", s->state, s->reason[0] ? ": " : "", s->reason);
        ImGui::PopStyleColor();
    }
    if (prepared) {
        ImGui::TextWrapped("Approve in walletd's confirmer (%s) by typing the code. Studio "
                           "cannot approve a spend.", w->confirmer[0] ? w->confirmer : "?");
        if (ImGui::Button("Cancel##SwapCancel")) {
            parnote_wd_cancel(w, g->os, a, parnote_cstr(s->intent_id));
        }
        itemtip("swap.cancel: drop this prepared, unconfirmed intent");
    }
    ImGui::Spacing();
    parnote_summary(g, a, s);
    ImGui::Spacing();
    ImGui::TextDisabled("Progress");
    for (i32 i = 0; i < s->nevents; i++) {
        ParnoteSwapEvent *e = &s->events[i];
        ImGui::BulletText("%s%s%s%s", e->escrow ? "escrow " : "", e->state,
                          e->reason[0] ? ": " : "", e->reason);
    }
    ImGui::PopTextWrapPos();
}

// The receipt's badge, from walletd's receipt.verify: shown before and
// after an export, since both act on the same fetched envelope.
static void parnote_verdictbadge(Gui *g, ParnoteWalletd *w)
{
    char const *label = w->verdict==PVER_VALID   ? "SIGNATURE VALID" :
                        w->verdict==PVER_INVALID ? "SIGNATURE INVALID" :
                        w->verdict==PVER_PENDING ? "Verifying..." : "Not verified";
    u32 col = w->verdict==PVER_VALID   ? g->pal->ok :
              w->verdict==PVER_INVALID ? g->pal->bad : g->pal->dim;
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::Text("%s", label);
    ImGui::PopStyleColor();
    if (w->verifywhy[0] && (w->verdict==PVER_VALID || w->verdict==PVER_INVALID)) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", w->verifywhy);
    }
}

// The Inspector: walletd's network, each intent's timeline and escrow,
// and its OriginReceipt.
static void drawparnote_inspector(Gui *g)
{
    parnote_ui_ensure(g);
    ParnoteUi        *p = &g->parnote;
    ParnoteWalletd   *w = &p->wd;
    ParnoteTelemetry *t = &w->telem;
    Arena             a = g->frame;

    if (p->inspnet) {
        ImGui::SetScrollHereY(0);
        p->inspnet = 0;
    }
    ImGui::PushTextWrapPos(0);  // every line of the pane wraps at its edge
    ImGui::SeparatorText("Network");
    if (ImGui::BeginTable("##InspNet", 2, ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 160*g->scale);
        ImGui::TableSetupColumn("Value");
        Str conn = w->phase==PWD_READY ? Str("connected") :
                   w->phase==PWD_OFF   ? Str("not connected") : Str("connecting");
        parnote_row("walletd", w->phase==PWD_OFF && w->err[0]
                    ? concat(&a, concat(&a, conn, ": "), parnote_cstr(w->err)) : conn);
        if (w->phase != PWD_OFF) {
            parnote_row("Version",   parnote_cstr(w->version));
            parnote_row("Network",   parnote_cstr(w->network));
            parnote_row("Wallet",    !w->lockknown ? Str("unknown") :
                                     w->locked ? Str("locked (desktop tool off while walletd runs)")
                                               : Str("unlocked (desktop tool off)"));
            parnote_row("Confirmer", parnote_cstr(w->confirmer));
        }
        i32 tor = w->phase==PWD_OFF || w->tor<0 || w->tor>=PTOR_COUNT ? PTOR_NONE : w->tor;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Tor (arti)");
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_Text, parnote_torcolor(g, tor));
        Str tn = parnote_tornames[tor];
        ImGui::TextUnformatted((char const *)tn.data, (char const *)tn.data + tn.len);
        ImGui::PopStyleColor();
        if (tor != PTOR_NONE) {
            Buf b(&a, 128);
            print(&b, parnote_cstr(w->torreason));
            print(&b, ", seq ");
            print(&b, w->torseq);
            print(&b, ", ");
            print(&b, parnote_cstr(w->tortransport));
            print(&b, ", ");
            print(&b, parnote_cstr(w->tormode));
            parnote_row("Tor detail", finish(&b));
        }
        for (i32 k = 0; k < 2; k++) {
            ParnoteNodeInfo *n = k ? &t->node_b : &t->node_a;
            Buf b(&a, 160);
            if (n->ok) {
                print(&b, n->height);
                print(&b, "  ");
                print(&b, parnote_cstr(n->top_hash));
            } else {
                print(&b, n->err[0] ? parnote_cstr(n->err) : Str("not asked"));
            }
            parnote_row(k ? "Node B (walletd, Tor)" : "Node A (walletd, Tor)", finish(&b));
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("walletd reads Node A and Node B over Tor for Telemetry and again at "
                        "each prepare; their heights then are in each summary.");

    ImGui::Spacing();
    ImGui::SeparatorText("Swaps");
    if (!w->nswaps) {
        parnote_empty("No intents yet: each prepared swap's timeline shows here.");
        ImGui::PopTextWrapPos();
        return;
    }
    i32 sel = p->inspsel>=0 && p->inspsel<w->nswaps ? p->inspsel : w->nswaps-1;
    for (i32 i = w->nswaps-1; i >= 0; i--) {
        ParnoteSwap *s = &w->swaps[i];
        Str label = concat(&a, concat(&a, concat(&a, takehead(parnote_cstr(s->intent_id), 12),
                           "  "), parnote_cstr(s->state)),
                           concat(&a, "##insp", parnote_cstr(s->intent_id)));
        if (ImGui::Selectable(parnote_z(&a, label), i == sel)) {
            p->inspsel = i;
            sel        = i;
        }
    }
    ParnoteSwap *s = &w->swaps[sel];
    ImGui::Spacing();
    ImGui::Text("Intent %s", s->intent_id);
    if (ImGui::BeginTable("##InspTimeline", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("State");
        ImGui::TableSetupColumn("Reason");
        ImGui::TableSetupColumn("At (walletd ms)");
        ImGui::TableHeadersRow();
        for (i32 i = 0; i < s->nevents; i++) {
            ParnoteSwapEvent *e = &s->events[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e->escrow ? "escrow" : "intent");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e->state);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e->reason[0] ? e->reason : "-");
            ImGui::TableNextColumn();
            if (e->at_ms > 0) {
                ImGui::Text("%lld", (long long)e->at_ms);
            } else {
                ImGui::TextUnformatted("-");
            }
        }
        ImGui::EndTable();
    }

    // The escrow as swap.status last reported it: transitions (Open,
    // Ready, Claimed, Refunded, Punished, Cancelled, Settled), Solana
    // signatures, Zephyr transaction ids and the deadlines
    ImGui::TextDisabled("Escrow");
    JsonDoc ed = s->escrowlen ? jsonparse(&a, Str((u8 *)s->escrow, s->escrowlen)) : JsonDoc{};
    if (!s->escrowlen || !ed.ok || ed.root->type!=JSON_OBJECT) {
        JsonDoc sd = jsonparse(&a, Str((u8 *)s->jcs, s->jcslen));
        Json   *j  = sd.root;
        ImGui::TextWrapped("Not opened yet. Once walletd opens it, the escrow PDA, signatures, "
                           "Zephyr transaction ids and t_ready_deadline, t_claim_deadline and "
                           "T_2 show here. Quoted offsets: ready %.*s s, claim window %.*s s, "
                           "T_2 %.*s s.",
                           (int)parnote_jsonshow(jsonget(j, "t0_offset_s")).len,
                           (char const *)parnote_jsonshow(jsonget(j, "t0_offset_s")).data,
                           (int)parnote_jsonshow(jsonget(j, "claim_window_s")).len,
                           (char const *)parnote_jsonshow(jsonget(j, "claim_window_s")).data,
                           (int)parnote_jsonshow(jsonget(j, "t2_offset_s")).len,
                           (char const *)parnote_jsonshow(jsonget(j, "t2_offset_s")).data);
    } else if (ImGui::BeginTable("##InspEscrow", 2, ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 160*g->scale);
        ImGui::TableSetupColumn("Value");
        for (Json *e = ed.root->child; e; e = e->next) {
            parnote_row(parnote_z(&a, e->key), parnote_jsonshow(e));
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::SeparatorText("OriginReceipt");
    b32 asked = w->receiptid != 0;
    if (asked || w->phase!=PWD_READY) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Fetch receipt")) {
        parnote_wd_receipt(w, g->os, a, parnote_cstr(s->intent_id));
    }
    if (asked || w->phase!=PWD_READY) {
        ImGui::EndDisabled();
    }
    itemtip("receipt.get: the OriginReceipt walletd signed with its device key for this swap");
    b32 have = w->receiptlen && parnote_cstr(w->receiptfor) == parnote_cstr(s->intent_id);
    ImGui::SameLine();
    if (!have) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Export Receipt JSON")) {
        p->saveask++;
        Str name  = concat(&a, concat(&a, "parnote-receipt-",
                           takehead(parnote_cstr(s->intent_id), 12)), ".json");
        Str title = "Export Receipt JSON";
        if (!pathkeep(g, ASK_SAVE, title, concat(&a, "~/", name), TASK_PARNOTE_SAVED,
                      p->saveask) &&
                !os_guisave(g->os, a, title, name, g->tasks, TASK_PARNOTE_SAVED, p->saveask)) {
            pathfallback(g);
        }
    }
    if (!have) {
        ImGui::EndDisabled();
    }
    itemtip("Save the signed envelope; verify it offline with parnote-walletd verify-receipt FILE");
    ImGui::SameLine();
    b32 canverify = have && w->phase==PWD_READY && !w->verifyid;
    if (!canverify) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Verify##InspVerify")) {
        parnote_wd_verify(w, g->os, a);
    }
    if (!canverify) {
        ImGui::EndDisabled();
    }
    itemtip("receipt.verify: walletd checks the signature, pinned to its own device key");
    if (have) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        parnote_verdictbadge(g, w);
    }
    if (w->receipterr[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, g->pal->bad);
        ImGui::TextWrapped("%s", w->receipterr);
        ImGui::PopStyleColor();
    }
    if (p->savestatus[0]) {
        ImGui::TextDisabled("%s", p->savestatus);
    }
    if (have) {
        ImGui::BeginChild("##InspReceipt", ImVec2(0, 160*g->scale), ImGuiChildFlags_Borders);
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted((char const *)w->receipt, (char const *)w->receipt + w->receiptlen);
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::TextDisabled("Device key %s", w->device_pubkey[0] ? w->device_pubkey : "unknown");
    } else if (!w->receipterr[0]) {
        ImGui::TextDisabled("No receipt fetched: walletd signs one once the swap's escrow runs.");
    }
    ImGui::PopTextWrapPos();
}
