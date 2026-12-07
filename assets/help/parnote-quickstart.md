# Parnote Studio quick start

Parnote Studio is a coding workbench for the Parnote Protocol, with
read-only panes for the Zephyr nodes, the maker, and swap quotes. On
macOS, <kbd>Cmd</kbd> takes the place of <kbd>Ctrl</kbd> in every shortcut on this page.

## The three workspaces

The buttons in the top bar, after the menus, switch between three
workspaces. The one in use is highlighted, and each button's tooltip
shows its shortcut.

- **Taker** (<kbd>Ctrl+1</kbd>): the [Swap](view:swap) quote preview, with
  dual-node [Telemetry](view:telemetry) beside it. Pick a pair, a
  direction and an amount to see the indicative output and a 1% price
  bound. Nothing is signed and no key is held.
- **Maker** (<kbd>Ctrl+2</kbd>): the [Maker](view:maker) book, its
  announced pairs, indicative spreads and oracle charts, with Telemetry
  beside it.
- **Contributor** (<kbd>Ctrl+3</kbd>): the full coding workspace, with
  sessions, transcript, plan and jobs, and Telemetry in the right
  column.

View, Layout lists the same workspaces, plus the upstream Standard,
Compact and Focus layouts.

## The node pill

The pill after the workspace buttons reads `ZPH: SYNCED` when Node A and
Node B agree on height and top block hash, `ZPH: DIVERGED` when they
disagree, `ZPH: WAITING` or `ZPH: DEGRADED` while a node has not
answered, and `ZPH: IDLE` while no Telemetry pane is open. The pill never
polls by itself: click it to open Telemetry, which polls every
`poll_seconds` in [the parnote settings](settings:parnote).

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
