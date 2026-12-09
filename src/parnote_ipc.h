#pragma once

// Parnote Studio's client of parnote-walletd (WP4): the walletd/README.md
// wire contract on Studio's side. Zero STL.
//
// The transport (parnote_ipc.cpp) is a POSIX Unix domain socket with a
// background reader thread that blocks in poll on the socket and a wake
// pipe, so an idle connection costs no wakeups. Each whole frame it reads
// goes to a Mailbox as one record; the connection's end goes as a last
// record. Windows has the same interface over walletd's named pipe,
// \\.\pipe\parnote-walletd-<user SID>, read by a thread that waits on an
// overlapped read and a stop event, opened only when the pipe is owned by
// this user. Everything else here is portable
// and runs on the GUI thread: the request builder, the protocol state, and
// the independent check of each spend summary.

enum : i32 {
    PIPC_MAXFRAME = 65536,  // payload bytes of one frame, at most
    PIPC_HEADER   = 4,      // the big-endian u32 length before each
};

// What parnote_frame_next found at the front of a buffer.
enum : i32 {
    PFRAME_NEED,      // not a whole frame yet
    PFRAME_OK,        // one frame, *used bytes with its header
    PFRAME_EMPTY,     // a zero length: the connection must close
    PFRAME_OVERSIZED, // a length over PIPC_MAXFRAME, known from the header
};

// Why a connection ended, the first byte of its end record.
enum : u8 {
    PIPC_END_EOF = 1,    // walletd hung up
    PIPC_END_IOERR,      // a read failed
    PIPC_END_EMPTY,      // walletd sent a zero-length frame
    PIPC_END_OVERSIZED,  // walletd sent a frame over 64 KiB
    PIPC_END_COUNT,
};

struct ParnoteIpc;  // the transport, the platform's own

// Mailbox record types: frames go as rectype, the end as rectype+1. Both
// carry the connection's generation as their id.
enum : u32 {
    PIPC_REC_FRAME = 0,
    PIPC_REC_END   = 1,
};

// The Tor pill's states, fed only by net.state (and NO WALLETD while
// walletd is not connected).
enum : i32 {
    PTOR_NONE,
    PTOR_BOOTSTRAPPING,
    PTOR_READY,
    PTOR_BLOCKED,
    PTOR_COUNT,
};

// The connection's phases: hello first, then subscribe, then status.
enum : i32 {
    PWD_OFF,
    PWD_HELLO,
    PWD_SUBSCRIBE,
    PWD_READY,
};

// What a pending request was, to route its response.
enum : i32 {
    PREQ_NONE,
    PREQ_HELLO,
    PREQ_SUBSCRIBE,
    PREQ_STATUS,
    PREQ_PREPARE,
    PREQ_CANCEL,
    PREQ_SWAPSTATUS,
    PREQ_INVENTORY,
    PREQ_RECEIPT,
    PREQ_TELEMETRY,  // telemetry.nodes
    PREQ_MARKET,     // maker.market
    PREQ_VERIFY,     // receipt.verify
};

// The Inspector's receipt badge, from receipt.verify.
enum : i32 {
    PVER_NONE,
    PVER_PENDING,
    PVER_VALID,    // valid, and signed by this walletd's device key
    PVER_INVALID,
};

enum : i32 {
    PWD_PENDING = 16,  // requests in flight, at most
    PWD_SWAPS   = 12,  // intents remembered, the newest
    PWD_EVENTS  = 16,  // timeline entries per intent
    PWD_JCS     = 4096,  // bytes of a summary's canonical form, at most
    PWD_ESCROW  = 4096,  // bytes of an escrow object kept, at most
};

struct ParnotePending {
    i64  id;
    i32  kind;
    char intent_id[33];
};

// One entry of an intent's timeline: a swap.state push, or an escrow
// state swap.status reported.
struct ParnoteSwapEvent {
    char state[20];
    char reason[48];
    i64  at_ms;
    i64  seq;
    b32  escrow;  // an escrow transition (Open, Ready, ...), else intent
};

// A prepared intent, as Studio checked it.
struct ParnoteSwap {
    char             intent_id[33];
    char             state[16];      // prepared, confirmed, cancelled, expired
    char             reason[48];
    char             digest[65];
    char             code[7];
    char             jcs[PWD_JCS];   // JCS(summary), what the digest covers
    iz               jcslen;
    i64              created_ms;     // walletd's clock
    i64              expires_ms;
    i64              deadline_us;    // the countdown's end, on Studio's clock
    i64              lastseq;
    char             escrow[PWD_ESCROW];  // swap.status escrow, raw JSON
    iz               escrowlen;
    ParnoteSwapEvent events[PWD_EVENTS];
    i32              nevents;
};

// What Studio asked swap.prepare for, which walletd's summary must echo.
struct ParnotePrepareReq {
    char pair[24];        // escrow asset_chain_tag, such as zephyr:ZPH
    char direction[16];   // sol_to_zph or zph_to_sol
    char amount_in[24];   // base-10 atomic units
    char min_out[24];
    i64  max_slippage_bps;
    char maker_id[48];    // base58 maker key
    char quote_id[33];    // Studio's view id of the quote it showed
};

struct ParnoteWalletd {
    ParnoteIpc    *ipc;
    u64            gen;          // the connection's, in its records' ids
    i32            phase;        // PWD_*
    i64            nextid;
    ParnotePending pend[PWD_PENDING];

    // hello
    char version[32];
    char network[16];
    char confirmer[16];
    char device_pubkey[65];
    i64  intent_ttl_ms;
    b32  locked;      // as hello, then status, last said
    b32  lockknown;

    // net.state, the pill's only feed
    i32  tor;         // PTOR_*
    i64  torseq;
    i64  torsince_ms;
    char torreason[48];
    char tortransport[16];
    char tormode[32];

    // telemetry.nodes and maker.market: Studio's only view of the nodes,
    // the mirror and the maker, every byte fetched by walletd over Tor
    ParnoteTelemetry  telem;
    ParnoteMakerState maker;
    i64               telemid;   // in flight, else 0
    i64               marketid;
    i64               statusid;
    i64               market_t0_us;
    ParnoteBalances   bal;       // status.balances

    // maker.inventory
    b32  invgot;
    b32  invenabled;
    char invreason[64];

    ParnoteSwap swaps[PWD_SWAPS];
    i32         nswaps;
    i32         current;      // the intent PANE_SWAP shows, -1 for none

    // swap.prepare in flight, and its outcome
    i64               prepid;
    ParnotePrepareReq prepreq;
    char              preperr[256];
    char              prepcode[24];  // the E_* code of the last failure

    // receipt.get
    i64  receiptid;
    char receiptfor[33];
    u8  *receipt;      // the signed envelope, raw JSON
    iz   receiptlen;
    iz   receiptcap;
    char receipterr[160];

    // receipt.verify of the fetched receipt, pinned to hello's key
    i64  verifyid;
    i32  verdict;      // PVER_*
    char verifywhy[96];

    char err[160];     // why the connection ended or could not start
    i64  nextretry;    // sched time of the next connect attempt
    i64  backoff_us;
};
