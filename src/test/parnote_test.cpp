// Parnote Studio unit tests: JSON telemetry/quote parsing, swap preview,
// pane/view table consistency, Tier-3 guard denies, env stripping, and
// default-disabled desktop lock.

static void test_parnote(Test *t)
{
    Arena *a = &t->perm;

    // 1. Telemetry get_info parsing (plain & JSON-RPC) + divergence check
    {
        ParnoteTelemetry tm = {};
        b32 ok_a = parnote_parse_getinfo(
            *a, R"({"height":12345,"top_block_hash":"aaaa1111"})", &tm.node_a);
        b32 ok_b = parnote_parse_getinfo(
            *a, R"({"result":{"height":12345,"top_block_hash":"aaaa1111"}})", &tm.node_b);
        expect(t, "parnote.getinfo.a", istr(a, ok_a && tm.node_a.ok), "1");
        expect(t, "parnote.getinfo.b", istr(a, ok_b && tm.node_b.ok), "1");
        expect(t, "parnote.getinfo.height", istr(a, tm.node_a.height), "12345");
        expect(t, "parnote.synced.yes", istr(a, parnote_nodes_synced(&tm)), "1");

        parnote_parse_getinfo(
            *a, R"({"height":12345,"top_block_hash":"bbbb2222"})", &tm.node_b);
        expect(t, "parnote.synced.hashdiff", istr(a, parnote_nodes_synced(&tm)), "0");

        parnote_parse_getinfo(
            *a, R"({"height":12346,"top_block_hash":"aaaa1111"})", &tm.node_b);
        expect(t, "parnote.synced.heightdiff", istr(a, parnote_nodes_synced(&tm)), "0");

        parnote_push_heights(&tm, 10.0);
        expect(t, "parnote.heights.count", istr(a, tm.count), "1");

        // The top bar's pill: idle unless polling, then by the nodes
        expect(t, "parnote.pill.idle",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 0)]), "ZPH: IDLE");
        expect(t, "parnote.pill.diverged",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1)]), "ZPH: DIVERGED");
        ParnoteTelemetry fresh = {};
        expect(t, "parnote.pill.waiting",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&fresh, 1)]), "ZPH: WAITING");
        parnote_copy_cstr(fresh.node_b.err, sizeof(fresh.node_b.err), "connect failed");
        expect(t, "parnote.pill.degraded",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&fresh, 1)]), "ZPH: DEGRADED");
        parnote_parse_getinfo(
            *a, R"({"height":12346,"top_block_hash":"bbbb2222"})", &tm.node_b);
        parnote_parse_getinfo(
            *a, R"({"height":12346,"top_block_hash":"bbbb2222"})", &tm.node_a);
        expect(t, "parnote.pill.synced",
               parnote_cstr(parnote_pill_labels[parnote_pill_state(&tm, 1)]), "ZPH: SYNCED");

        b32 ok_m = parnote_parse_mirror_health(
            *a, R"({"status":"ok","height":12345})", &tm.mirror);
        expect(t, "parnote.mirror.ok", istr(a, ok_m && tm.mirror.ok), "1");
        expect(t, "parnote.mirror.height", istr(a, tm.mirror.height), "12345");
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
        expect(t, "parnote.desktop.lock.offer", deskoffer(&e), "none");
        expect(t, "parnote.desktop.lock.usable", istr(a, deskusable(&e, *a)), "0");
    }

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
        expect(t, "parnote.preset.taker", presetnames[PRESET_TAKER], "Taker");
        expect(t, "parnote.preset.maker", presetnames[PRESET_MAKER], "Maker");
        expect(t, "parnote.preset.contributor", presetnames[PRESET_CONTRIBUTOR], "Contributor");
    }
    #endif
}
