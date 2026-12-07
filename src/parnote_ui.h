#pragma once

// Parnote Studio GUI state for Telemetry, Maker, and Swap panes.
// Zero STL, zero implot.h.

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
    i64               next_poll;
    i64               start_ticks;
    i32               swap_pair;
    b32               swap_sell_sol;
    char              swap_amount[32];
    b32               inited;
};
