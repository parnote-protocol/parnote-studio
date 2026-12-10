# Parnote Studio

**Native cross-chain atomic swaps. No bridge, no wrapped tokens, no custodian, no shared vault. Execute or refund. Open source.**

Parnote Studio is a thin, keyless C++20 / Dear ImGui desktop cockpit for Takers, Makers and protocol contributors.
It talks over local IPC to the process-isolated [`parnote-walletd`][walletd], which holds the keys and reaches the network only over Tor. An optional sandboxed local AI assistant is built in.

## Security model

- **Keyless UI.** Studio holds no keys and signs nothing. walletd owns the keystore and all swap traffic. It serves Studio over a local socket that checks peer credentials.
- **Out-of-band approval.** Studio can prepare a spend, but only walletd's own confirmer can approve it: its dialog, or its terminal where you type a 6-digit code. The socket has no confirm method.
- **Fail-closed Tor.** walletd sends all traffic through an embedded `arti` client. When Tor is not `READY` it returns `E_TOR_DOWN`, and there is no clear-net fallback. Studio itself never contacts a node, mirror or maker.
- **Sandboxed assistant.** The agent cannot read or write walletd's files and has no tool that talks to walletd. Its desktop tool is off while a wallet session is open.

## Features

- **Swap flow.** Studio recomputes walletd's summary digest and confirm code itself, and shows nothing if they disagree.
- **Dual-daemon telemetry.** Compares Zephyr Node A and Node B block by block (height and top block hash) and checks the pool mirror, as walletd sees them over Tor.
- **Inspector.** Shows each intent's timeline and its escrow state (`Open`, `Ready`, `Claimed`, `Refunded`, `Punished`, `Cancelled`, `Settled`). It also lists Solana signatures, Zephyr tx ids and deadlines, plus the signed `OriginReceipt`, which walletd verifies before and after export.

## Status

Devnet preview, Linux first. The Windows and macOS code is present but gated. Windows has no OS sandbox for the agent's shell, so Bypass mode is refused there (as anywhere without one), and the agent keeps asking.

## Build (Linux)

Requires CMake, Ninja and a Clang with C++20 and `#embed`. All dependencies are fetched at configure time and pinned by URL and SHA-256.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure
```

The binary is `build/parnote-studio`. To use the system's SDL3, FreeType and Mbed TLS, add `-DPROSPERO_DEPS=LOCAL`. For offline, headless and cross builds, see [Building](docs/building.md).

## Run with `parnote-walletd`

Build walletd from [`parnote`][parnote] (`walletd/`, `cargo build --release`), then:

```sh
parnote-walletd init
parnote-walletd serve --network devnet --allow-devnet-https-over-tor \
      --confirmer hook --unlock-tty
./build/parnote-studio
```

- **Config:** `~/.local/share/parnote/walletd/walletd.json`. **Socket:** `~/.local/share/parnote/run/walletd.sock`.
- **Swap execution** also needs `solana_rpc` from two independent operators. The Zephyr side needs no external wallet process: walletd uses its embedded pure-Rust Zephyr wallet (`zephyr-rs`, backend `embedded-zephyr-rs`) whenever Zephyr Node A and Node B are configured. `zephyr_wallet_rpc` and `zephyr_ephemeral_wallet_rpc` are optional and select an operator-run `zephyr-wallet-rpc` backend instead; they must be set together. Without two `solana_rpc` operators, telemetry, quotes and Prepare still work. The [walletd README][walletd] lists every key.
- **Prepare** stays off, with the reason shown, until walletd is connected and unlocked and Tor is `READY`. Intents expire after 120 seconds.
- **Receipts** can be verified offline with `parnote-walletd verify-receipt FILE --pubkey HEX`.

**Shortcuts:** `Ctrl+1`, `Ctrl+2` and `Ctrl+3` open the Taker, Maker and Contributor workspaces. `F1` opens Help and `Ctrl+K` opens the command palette. On macOS, use `Cmd` instead of `Ctrl`.

## Optional local model

The Parnote panes work without a model. To use one, pick an option:

1. **Built-in:** a small quantized Gemma model that runs on the CPU. The download is pinned by SHA-256. It needs AVX2 or arm64 dotprod and about 6 GB of RAM.
2. **API key:** any service that speaks OpenAI Chat Completions, OpenAI Responses or Anthropic Messages. Keys are read from an env var or a file and are never written to the config.
3. **Local `llama-server`:** found by its URL.

Review what any model writes before acting on it.

## Docs

- [Usage](docs/usage.md) · [Configuration](docs/configuration.md) · [Desktop control](docs/desktop.md) · [Remote hosts](docs/remote.md) · [Building](docs/building.md) · [Development](docs/development.md)
- In-app: press `F1` for Help, which includes the security model.

## Links

- Protocol: <https://github.com/parnote-protocol/parnote>
- Site: <https://parnote.org>
- Security: report vulnerabilities privately to `security@parnote.org`. Do not open public issues for them.

## Attribution and license

Parnote Studio is built on [`skeeto/prospero`][prospero], a native ImGui coding harness released into the public domain under the [Unlicense](UNLICENSE). The Parnote panes, the walletd client and the Parnote branding are additions under the same terms.

Third-party code keeps its own license: Dear ImGui (MIT), ImPlot (MIT), FreeType (FTL), md4c (MIT), SDL3 (zlib), cpp-httplib (MIT), Mbed TLS (Apache-2.0) and Wuffs (Apache-2.0 or MIT). The built-in model's network, `src/gemma.cpp`, is derived from gemma4.c and stays under its MIT license.

[walletd]: https://github.com/parnote-protocol/parnote/tree/main/walletd
[parnote]: https://github.com/parnote-protocol/parnote
[prospero]: https://github.com/skeeto/prospero
