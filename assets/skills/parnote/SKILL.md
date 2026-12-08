---
name: parnote
description: "Parnote Protocol architecture, dual-node Zephyr setup, Devnet endpoints, and Parnote Studio telemetry, maker, and swap panes. Use when working on Parnote Protocol or using Parnote Studio views."
---
# Parnote Protocol and Parnote Studio

You are running in **Parnote Studio**, a hardened workbench and coding harness for the Parnote Protocol.

## Architecture Summary (Parnote v3)

- **1-to-1 Native SOL Pool (`parnote-pool` + `parnote-cpi`):** Depth-32 BN254 Groth16 shielded `SOL` pool (`u64` lamports, zero custom tokens, zero protocol fees, zero admin/pause keys, `--final` immutable deployment). Uses a compact `PoolState` PDA and a separate `RootHistory(4096)` account, with `89 B` ciphertexts and `"parnote-ext-v3"` adapter binding.
- **Swap Escrow (`parnote-escrow-ed25519`):** Primitive-named `--final` adapter for trustless cross-chain atomic swaps (`SOL <-> ZPH/ZSD/ZRS/ZYS/XMR`). Enforces prime-order subgroup checks, View-ECDH (`"parnote-view-v3"`), 2-step decoupled `claim(s_b)` / `refund(s_a)`, and disjoint timelock windows.
- **Dual-Node Zephyr Setup:** Telemetry compares two independent Zephyr daemon nodes (Node A and Node B) and a mirror health service to detect chain divergence before swaps proceed.

## Devnet Read-Only Endpoints

Configurable in `[parnote]` of `parnote-studio.ini`:

- `node_a_url`: `https://zph-dev.parnote.org` (`GET /get_info`)
- `node_b_url`: `https://zph-dev-b.parnote.org` (`GET /get_info`)
- `mirror_url`: `https://mirror-dev.parnote.org` (`GET /health`)
- `maker_url`: `https://maker-dev.parnote.org` (`GET /announcement`, `GET /quote/indicative`)

## Parnote Studio Deep-Links and Presets

- `[Telemetry](view:telemetry)` opens the read-only Dual-Node Telemetry pane (`PANE_TELEMETRY`).
- `[Maker](view:maker)` opens the read-only Maker Book and Spreads pane (`PANE_MAKER`).
- `[Swap](view:swap)` opens the Swap pane (`PANE_SWAP`): the user prepares a swap through `parnote-walletd`, and only walletd's own out-of-band confirmer can approve it. The agent never reaches walletd.
- `[Inspector](view:inspector)` opens the Inspector (`PANE_INSPECTOR`): walletd's Tor state, each intent's timeline and escrow, and the `OriginReceipt` export.
- Layout presets: `Ctrl+1` (Taker), `Ctrl+2` (Maker), `Ctrl+3` (Contributor).
