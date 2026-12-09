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
rules below it. The [Telemetry](view:telemetry), [Maker](view:maker),
[Swap](view:swap) and [Inspector](view:inspector) panes sign nothing and
hold no key: Swap can ask `parnote-walletd` to prepare a spend, never
approve one.

## The default-deny sandbox

Outside Bypass mode, the agent's shell commands run in an OS sandbox
that denies reads by default. It may read the session's working
directories, its scratch and temporary folders, toolchain caches, and
the standard system runtime directories, and nothing else. Writes are
limited the same way. [Permissions](help:permissions) explains the
modes and how to grant more.

Bypass mode asks about nothing, so only this sandbox keeps a program the
agent starts out of walletd's files. Where there is no OS sandbox,
Bypass is refused and the session stays in Build mode, asking: always on
Windows, which has no sandbox for the agent's shell, and wherever
`[sandbox] mode = off` is set or the system offers neither bwrap nor
Landlock.

## The desktop tool lockout

The desktop tool, which lets an agent see the screen and drive the mouse
and keyboard, is off by default: `[desktop] offer` defaults to `none`.
While `parnote-walletd` is there, it is locked off whatever the settings
say, failing closed: each engine checks itself whether walletd's socket
(`~/.local/share/parnote/run/walletd.sock`, or `run/walletd.sock` under a
`PARNOTE_WALLETD_DATA_DIR`, live or stale) is on disk, so
the lock holds in a headless engine, in Contributor mode and with every
Parnote pane hidden; Studio also tells each engine with `wallet.lock`
while it is connected to walletd at all, locked or not, and a disconnect,
`E_CAPACITY` or the reconnect backoff never lifts it while the socket
exists. It holds for good when the engine starts with
`PARNOTE_WALLET_ACTIVE=1`. A desktop helper already running when the
lock engages is killed at once. A build may lock it off entirely. A model
can never watch a wallet confirmation or click through one.

## Tier-3 secret denies

Some paths are denied to the agent's file tools and sandboxed commands
even inside a working directory or a granted folder, and no permission
grants them: wallet files
(`*.wal`, `*.head`), the maker's `admin.sock`, Solana keypairs
(`keypair*.json`), walletd's secret and state files wherever they are
(`keystore.json`, `walletd.json`, `walletd.sock`, `*.job.json`,
`burned_keys.bin`, `key_allocator.json`), the `~/.config/parnote` and
`~/.local/share/parnote` folders (walletd's data directory `walletd/` and
socket directory `run/` are inside the latter), and a walletd
`--data-dir` named by `PARNOTE_WALLETD_DATA_DIR` (`~` expanded, a
relative value taken from the home folder). Paths are compared in
canonical form, symlinks resolved, against the home folder as given and
as its real path, and against the real paths of `~/.config/parnote` and
`~/.local/share/parnote` themselves, so neither a symlinked `$HOME`, a
symlinked Parnote folder, a link into a denied folder nor a relative path
reaches them; a path beneath an existing ancestor that cannot be resolved
(a symlink loop, say) is denied, however deep. macOS's
`~/Library/Application Support/parnote` and, on Windows,
`%LOCALAPPDATA%\parnote` and `%APPDATA%\parnote` are denied the same way.

No mode, grant or answer opens a Tier-3 path: the call is refused at
once and never put to you as a question, Bypass included. Names and
folders match in any case on every platform, as macOS's file systems
ignore case, and the macOS sandbox matches them in any case too. A
command given a folder that holds a Tier-3 folder, such as the home
folder or `%USERPROFILE%`, is refused as well.

On Windows the file tools also refuse, the same way, any device
path (`\\.\`, `\\?\` other than a drive's), alternate data stream
(`keystore.json::$DATA`) and network path, whether given so or reached
through a link: a UNC loopback such as `\\localhost\C$\` or
`\\127.0.0.1\C$\` names local files by another name, and a working
directory on a mapped network drive is a network path too. A WSL path
onto a drive (`\\wsl$\<distro>\mnt\c\...`) is judged as that drive's
path.

## walletd and Tor

Signing stays out of this process:

- **`parnote-walletd`:** a separate Rust process holds the keys and signs.
  Parnote Studio talks to it over a local socket both sides check by peer
  credentials (`SO_PEERCRED` on Linux, `getpeereid` on macOS). On
  Windows, walletd's named pipe admits this user alone (its DACL), and
  Studio opens it only when the pipe's owner and the user of the process
  serving it (`GetNamedPipeServerProcessId`) are both this user.
  The socket has no confirm method: every spend needs the out-of-band
  confirmation in walletd's own confirmer, which the agent cannot answer,
  and Studio checks each summary's digest and code before showing it.
- **`arti` Tor:** network traffic for swaps goes over Tor, strictly fail
  closed: if Tor is down, nothing is sent in the clear. The Tor pill
  shows the state, from walletd's `net.state` alone.
- **No clear-net requests from Studio:** Telemetry (Node A, Node B and
  the mirror), the Maker pane's market data and the wallet balances come
  only from walletd (`telemetry.nodes`, `maker.market`, `status`), which
  fetches them over Tor or refuses with `E_TOR_DOWN`. Studio's own code
  polls no node, mirror or maker.

Parnote Studio itself has no signing path at all.
