# Parnote Studio

Parnote Studio is a native desktop cockpit for Parnote Takers, Makers and
protocol contributors. It puts the swap flow, live dual-daemon Zephyr
telemetry, a per-swap inspector and an optional local AI assistant in one
window, while the keys stay in a separate process.

- **Process-isolated `parnote-walletd`.** Studio holds no key and signs
  nothing. [`parnote-walletd`][walletd], a standalone daemon, holds the
  keystore, owns all swap network traffic and talks to Studio over a local
  socket checked by peer credentials. Studio can prepare a spend; only
  walletd's own out-of-band confirmer (its dialog or its terminal, where
  you type a 6-digit code) can approve one. The socket has no confirm
  method.
- **Strict fail-closed `arti` Tor transport.** Every byte walletd sends
  leaves through an embedded `arti` Tor client. When Tor is not `READY`,
  walletd refuses with `E_TOR_DOWN` and makes no network call; there is no
  clear-net fallback. Studio itself makes no request to a node, mirror or
  maker: its panes show only walletd's answers.
- **Live dual-daemon telemetry and swap inspector.** Telemetry compares
  Zephyr Node A and Node B block by block (height and top block hash) and
  checks the pool mirror, as walletd observes them over Tor. The
  Inspector shows each intent's timeline, the escrow's progression
  (`Open`, `Ready`, `Claimed`, `Refunded`, `Punished`, `Cancelled`,
  `Settled`) with its Solana signatures, Zephyr transaction ids and
  deadlines, and the signed `OriginReceipt`, verified by walletd before
  and after export.
- **Optional local AI assistant.** A coding agent for protocol work,
  backed by a built-in local model, an API key for a hosted service, or a
  local `llama.cpp` server. The agent never reaches the wallet: walletd's
  files sit under a path the agent cannot read or write, no agent tool
  talks to walletd, and the desktop tool is off while a wallet session is
  open.

## Status

Devnet preview, Linux first. The swap flow targets the Parnote Devnet
deployment. Windows and macOS support (including the Windows named-pipe
transport of walletd) is planned for Milestone 3; the platform code for
them is present but gated.

## Building on Linux

Requirements: CMake 3.25 or later, Ninja, and Clang 19 or later (a C++20
compiler with `#embed`). Dear ImGui, ImPlot, SDL3, FreeType, md4c, Mbed
TLS, cpp-httplib and Wuffs are fetched at configure time, each pinned by
URL and SHA-256. SDL3 loads X11, Wayland and GL at run time.

    $ cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
    $ cmake --build build
    $ ctest --test-dir build --output-on-failure

The program is `build/parnote-studio`. To use the system's SDL3 (3.4 or
later), FreeType (2.14 or later) and Mbed TLS (3.6) instead of fetching
them, add `-DPROSPERO_DEPS=LOCAL`. [Building](docs/building.md) covers
offline builds, the headless engine and cross-compiling.

## Running with `parnote-walletd`

Build walletd from the [`parnote`][parnote] repository (`walletd/`,
`cargo build --release`), create its keystore once, then serve it on
Devnet:

    $ parnote-walletd init
    $ parnote-walletd serve --network devnet --allow-devnet-https-over-tor \
          --confirmer hook --unlock-tty

`--allow-devnet-https-over-tor` lets walletd reach the Devnet services
(the maker API and both Zephyr daemons) over HTTPS through a Tor exit;
Mainnet endpoints are onion services only. `--confirmer hook` runs
walletd's own desktop dialog for every spend confirmation. walletd's
policy, node and maker endpoints live in
`~/.local/share/parnote/walletd/walletd.json`; its socket is
`~/.local/share/parnote/run/walletd.sock`. To execute swaps, walletd
also needs Solana RPC legs from two independent operators (`solana_rpc`)
and the operator's `zephyr-wallet-rpc` processes (`zephyr_wallet_rpc`,
`zephyr_ephemeral_wallet_rpc`); without them Telemetry, quotes and
Prepare still work and a confirmed swap stops with a typed reason. The
[walletd README][walletd] lists every key.

Start `build/parnote-studio`. It connects to walletd when it starts and
again while a Parnote pane is open. The top bar shows two pills: the
Zephyr node state (`ZPH: SYNCED`, `DIVERGED`, `TOR DOWN`, `NO WALLETD`
and so on) and Tor (`Tor (arti): READY`, `BOOTSTRAPPING`, `BLOCKED`).
Prepare stays off, with the reason shown, while walletd is not
connected, its wallet is locked, or Tor is not `READY`.

A swap goes like this:

1. Swap pane: pick a pair, a direction and an amount, then Prepare Swap.
   walletd fetches the maker's firm quote over Tor, checks it against its
   policy and both Zephyr nodes, and returns a summary and a 6-digit
   confirm code.
2. Studio recomputes the summary digest and the code itself and shows
   nothing if either disagrees with walletd's.
3. Approve in walletd's confirmer by typing the code. Intents expire
   after 120 seconds.
4. Follow the escrow in the Swap pane and the Inspector, then export the
   `OriginReceipt`. `parnote-walletd verify-receipt FILE --pubkey HEX`
   verifies it offline against the device key pinned at pairing.

## Keyboard shortcuts

| Keys | Action |
| :--- | :--- |
| `Ctrl+1` | Taker workspace: Swap, with Telemetry over the Inspector |
| `Ctrl+2` | Maker workspace: Maker book and charts, with Telemetry and the Inspector |
| `Ctrl+3` | Contributor workspace: the coding workspace, with Telemetry and the Inspector |
| `F1` | Help, including the Parnote quick start and security model |
| `Ctrl+K` | Go to a session, layout, pane, setting or Help section |

On macOS, `Cmd` takes the place of `Ctrl`.

## Setting up a model

The assistant is optional; the Parnote panes work without it. Three ways
to give it a model:

1. **Built-in local model.** A quantized Gemma 4 E2B (about 3.4 GB) that
   runs on the processor inside the window: no server, no account, no
   GPU. The empty transcript offers the download, which is checked
   against a pinned SHA-256. It needs AVX2 (x86-64) or the arm64 dot
   product instructions and about 6 GB of memory, and it is far slower
   and less capable than a hosted model.
2. **An API key** for a hosted service that speaks the OpenAI Chat
   Completions, OpenAI Responses or Anthropic Messages API. Keys are read
   from an environment variable or a file, never written into the
   configuration.
3. **A local `llama.cpp` server** (`llama-server`), found by its URL.

Help, AI models, has the details. Review what any model writes before
acting on it.

## Documentation

- [Usage](docs/usage.md): running it, sessions, the GUI and the command
  line
- [Configuration](docs/configuration.md): the configuration file,
  endpoints, models, roles, skills and MCP servers
- [Desktop control](docs/desktop.md): the agent's desktop tool
- [Remote and background hosts](docs/remote.md)
- [Building](docs/building.md)
- [Development](docs/development.md): tests and evals

Parnote Studio also carries its own documentation under Help.

## Links

- Protocol repository: <https://github.com/parnote-protocol/parnote>
- Project site: <https://parnote.org>
- Security disclosures: report vulnerabilities privately to
  `security@parnote.org`. Please do not open public issues for them.

## Attribution and license

Parnote Studio is built on [`skeeto/prospero`][prospero], a native ImGui
coding harness released into the public domain under the
[Unlicense](UNLICENSE). The Parnote panes, the walletd client and the
Parnote branding are additions to it, under the same terms.

The program includes third-party code under its own licenses: Dear
ImGui (MIT), ImPlot (MIT), FreeType (FTL), md4c (MIT), SDL3 (zlib),
cpp-httplib (MIT), Mbed TLS (Apache-2.0) and Wuffs (Apache-2.0 or MIT).
The built-in model's network, `src/gemma.cpp`, is derived from gemma4.c
and stays under its MIT license.

[walletd]: https://github.com/parnote-protocol/parnote/tree/main/walletd
[parnote]: https://github.com/parnote-protocol/parnote
[prospero]: https://github.com/skeeto/prospero
