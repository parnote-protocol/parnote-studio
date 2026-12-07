# Parnote security model

Parnote Studio keeps the agent, the panes and the protocol apart, so that
a model's mistake or a hostile prompt cannot reach keys or move funds.

## The L0 to L3 determinism invariant

The protocol layers (L0 to L3: the Solana programs, circuits, spec, SDK,
maker, oracle, directory, client and `parnote-walletd`) stay fully
deterministic and machine-first: strict state machines, explicit price,
slippage and stipend bounds, typed JSON error codes, and idempotent
endpoints, with no hidden server-side convenience.

Parnote Studio is L4, a thin layer for human supervision. Its friendly
labels, charts and one-click buttons live only here and never relax the
rules below it. The [Telemetry](view:telemetry), [Maker](view:maker) and
[Swap](view:swap) panes only read: they sign nothing and hold no key.

## The default-deny sandbox

Outside Bypass mode, the agent's shell commands run in an OS sandbox
that denies reads by default. It may read the session's working
directories, its scratch and temporary folders, toolchain caches, and
the standard system runtime directories, and nothing else. Writes are
limited the same way. [Permissions](help:permissions) explains the
modes and how to grant more.

## The desktop tool lockout

The desktop tool, which lets an agent see the screen and drive the mouse
and keyboard, is off by default: `[desktop] offer` defaults to `none`.
While a Parnote wallet is active (`PARNOTE_WALLET_ACTIVE=1`), it is
locked off whatever the settings say, and a build may lock it off for
good. A model can never watch a wallet confirmation or click through
one.

## Tier-3 secret denies

Some paths are denied to the agent's file tools and sandboxed commands
even inside a working directory or a granted folder, and no permission
grants them: wallet files
(`*.wal`, `*.head`), the maker's `admin.sock`, Solana keypairs
(`keypair*.json`), and the `~/.config/parnote` and `~/.local/share/parnote`
folders.

## Milestone 2: walletd and Tor

Signing arrives in Milestone 2, and it stays out of this process:

- **`parnote-walletd`:** a separate Rust process holds the keys and signs.
  Parnote Studio talks to it over a local socket checked by peer
  credentials (`SO_PEERCRED` on Linux, `getpeereid` on macOS, a named
  pipe with a strict DACL on Windows), and every spend needs an
  out-of-band confirmation that the agent cannot answer.
- **`arti` Tor:** network traffic for swaps goes over Tor, strictly fail
  closed: if Tor is down, nothing is sent in the clear. A status pill
  shows the state.

Until then, Parnote Studio has no signing path at all.
