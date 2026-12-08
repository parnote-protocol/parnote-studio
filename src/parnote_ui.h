#pragma once

// Parnote Studio GUI state for the Telemetry, Maker, Swap and Inspector
// panes, and the walletd connection behind them and the Tor pill. Studio
// makes no network request of its own: the nodes, the mirror and the
// maker reach it only through walletd, over Tor. Zero STL, zero
// implot.h.

struct ParnoteUi {
    b32               vis_telemetry;
    b32               vis_maker;
    b32               vis_swap;
    b32               vis_inspector;
    i64               next_poll;
    i64               start_ticks;
    i32               swap_pair;
    b32               swap_sell_sol;
    char              swap_amount[32];
    char              swap_slippage[8];   // max_slippage_bps, as typed
    char              swap_minout[32];    // an explicit minimum output, or empty
    b32               inited;

    // parnote-walletd (parnote_ipc.cpp): its frames arrive in ipcbox
    ParnoteWalletd    wd;
    Mailbox          *ipcbox;
    b32               wdtried;      // the first connect was attempted
    b32               locksent;     // what wallet.lock last told the engines
    b32               inspnet;      // Inspector: scroll to Network once
    i32               inspsel;      // Inspector: the intent shown, -1 newest
    b32               invasked;     // maker.inventory asked this connection
    u64               saveask;      // Export Receipt JSON's dialog
    char              savestatus[200];
};
