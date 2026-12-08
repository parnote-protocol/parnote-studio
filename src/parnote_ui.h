#pragma once

// Parnote Studio GUI state for the Telemetry, Maker, Swap and Inspector
// panes, and the walletd connection behind the Tor pill. Zero STL, zero
// implot.h.

enum : i32 {
    PARNOTE_HTTP_NODE_A = 0,
    PARNOTE_HTTP_NODE_B,
    PARNOTE_HTTP_MIRROR,
    PARNOTE_HTTP_ANNOUNCE,
    PARNOTE_HTTP_QUOTE,
    PARNOTE_HTTP_COUNT,
};

struct ParnoteHttpSlot {
    Http *http;
    i64   id;
    i32   status;
    u8   *buf;
    iz    len;
    iz    cap;
};

struct ParnoteUi {
    ParnoteTelemetry  telem;
    ParnoteMakerState maker;
    ParnoteHttpSlot   slots[PARNOTE_HTTP_COUNT];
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
