# Parnote Studio quick start

Parnote Studio is a coding workbench for the Parnote Protocol, with
panes for the Zephyr nodes, the maker, swaps through `parnote-walletd`,
and an Inspector for each swap's trail. On
macOS, <kbd>Cmd</kbd> takes the place of <kbd>Ctrl</kbd> in every shortcut on this page.

## The three workspaces

The buttons in the top bar, after the menus, switch between three
workspaces. The one in use is highlighted, and each button's tooltip
shows its shortcut.

- **Taker** (<kbd>Ctrl+1</kbd>): the [Swap](view:swap) pane, with
  dual-node [Telemetry](view:telemetry) over the
  [Inspector](view:inspector) beside it. Pick a pair, a direction and an
  amount, then Prepare Swap (see below).
- **Maker** (<kbd>Ctrl+2</kbd>): the [Maker](view:maker) book, its
  announced pairs, indicative spreads and oracle charts, with Telemetry
  and the Inspector as tabs beside it.
- **Contributor** (<kbd>Ctrl+3</kbd>): the full coding workspace, with
  sessions, transcript, plan and jobs, and Telemetry and the Inspector in
  the right column.

View, Layout lists the same workspaces, plus the upstream Standard,
Compact and Focus layouts.

## The status pills

Three pills follow the workspace buttons, each a colored dot and a label,
in the order each depends on the one before: `walletd` (the local IPC
connection), `Tor (arti)` (walletd's Tor) and `ZPH` (the two Zephyr
nodes). A click on any of them opens the pane that explains it.

## The node pill

The `ZPH` pill reads `ZPH: SYNCED` when Node A and
Node B agree on height and top block hash, `ZPH: DIVERGED` when they
disagree, `ZPH: WAITING` or `ZPH: DEGRADED` while a node has not
answered, `ZPH: TOR DOWN` while walletd's Tor is not READY,
`ZPH: UNCONFIGURED` when walletd has no node pair, `ZPH: NO WALLETD`
without walletd, and `ZPH: IDLE` while no Telemetry pane is open.

Studio never contacts a node itself. walletd reads both nodes and the
mirror strictly over Tor (`telemetry.nodes`), and Telemetry asks walletd
every `poll_seconds` in [the parnote settings](settings:parnote) while
it is open. The pill never asks by itself: click it to open Telemetry.

## Swaps through walletd

Parnote Studio holds no key. `parnote-walletd`, a separate process,
holds the keys and owns all swap traffic, over Tor only. Studio connects
to its socket under `~/.local/share/parnote/run/` when it starts, and
again while a Parnote pane is open.

1. Prepare Swap asks walletd to fetch the maker's firm quote over Tor,
   check it against its policy and both Zephyr nodes, and return a
   summary with a 6-digit confirm code. Prepare stays off, and says why,
   while walletd is not connected, its wallet is locked, or Tor is not
   READY.
2. Studio recomputes the summary digest and the code itself, and shows
   nothing if either disagrees with walletd's.
3. You approve in walletd's own confirmer, its window or its terminal, by
   typing the code. Studio cannot approve a spend. An intent expires
   after 120 seconds; Cancel drops it sooner.

While walletd holds an open wallet session, the agent's desktop tool is
off.

## The Tor pill

The `Tor (arti)` pill reads `Tor (arti): READY` (green) when walletd's Tor is
up, `BOOTSTRAPPING` (amber) while it starts, `BLOCKED` (red) when it is
down, which walletd never works around in the clear, and `NO WALLETD`
(dim) without walletd. Only walletd's `net.state` feeds it. Click it for
the Inspector's Network section.

## The Inspector

The [Inspector](view:inspector) shows walletd's connection, Tor and the
nodes, each intent's timeline (`prepared`, `confirmed`, `cancelled`,
`expired`, then the escrow's `Open`, `Ready`, `Claimed`, `Refunded`,
`Punished`, `Cancelled`, `Settled`) with its signatures, Zephyr
transaction ids and deadlines, and its `OriginReceipt`. A fetched
receipt is verified by walletd at once (`receipt.verify`, pinned to its
own device key), and again with Verify: the badge reads
`SIGNATURE VALID` or `SIGNATURE INVALID`. Export Receipt JSON saves the
signed receipt; `parnote-walletd verify-receipt FILE --pubkey HEX`
verifies it offline against walletd's device key.

## Setting up a model

The agent needs a model. Three ways, from simplest:

1. **The built-in model**: zero setup and no GPU. The empty transcript
   offers a one-click download.
2. **An API key** for OpenAI, Anthropic, DeepSeek or OpenRouter.
3. **A local llama.cpp server**, found by its URL.

[AI models](help:parnote-models) explains each one.

## Keyboard shortcuts

- <kbd>Ctrl+1</kbd>, <kbd>Ctrl+2</kbd>, <kbd>Ctrl+3</kbd>: the Taker, Maker and Contributor
  workspaces.
- <kbd>Ctrl+K</kbd>: Go to, to find a session, layout, pane, setting or Help
  section by name.
- <kbd>Ctrl+N</kbd>: a new session.
- <kbd>F1</kbd>: this Help pane.

[Keyboard and mouse](help:keys) lists the rest, and
[Parnote security model](help:parnote-security) explains what the agent
can and cannot reach.
