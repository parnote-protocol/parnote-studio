# AGENTS.md: parnote-studio

Rules for AI agents working in `parnote-protocol/parnote-studio`. Studio is a thin, keyless cockpit, and every change must keep it that way.

## Architecture

- Studio is a native C++20 desktop app on Dear ImGui, built with CMake, Ninja and Clang.
- Studio talks **only** to `parnote-walletd`, over framed local IPC. walletd is a separate process built from `walletd/` in the `parnote` repo.
- Studio holds no keys and signs nothing. It never sends a request to a node, mirror or maker. Panes show only what walletd returns.
- walletd owns the keystore, all swap network traffic and the Tor transport. The IPC surface has no confirm method, and only walletd's own confirmer approves spends.
- `Engine` is the core state machine. The GUI and headless mode are both thin front ends over it. Security logic goes in `Engine`, never in a pane alone.
- The optional AI assistant is sandboxed away from the wallet. Its tools can never reach walletd.

## Hard security invariants

1. **`wallet.lock` fails closed, and `Engine` enforces it.** The locked state must survive all of these:
   - walletd disconnecting and reconnecting
   - panes being hidden or closed
   - Contributor mode
   - headless mode
   - a stale `walletd.sock` left on disk

   If the state is unknown or the socket is stale, treat the wallet as locked. Never rely on a pane to enforce the lock.
2. **Locking kills any in-flight `desk.proc`.** The lock does not count as complete until that process has been terminated.
3. **Tier-3 path denylist for the agent's file tools.** The denylist covers every walletd data, run and secret path, including the socket, keystore and state directories. Resolve symlinks and `..` to a canonical path before matching. Never match on the raw string.
4. **No clearnet requests from Studio.**
   - All Devnet and telemetry traffic goes through walletd over Tor.
   - The one allowed exception is a Hugging Face model download that the user explicitly started and acknowledged.
   - Never add telemetry, update checks, analytics, font or asset fetches, or link previews.
   - The `clearnet` test guards this rule. Never weaken or skip it.
5. **Dual-node `ZPH: SYNCED` fails closed.** Show `SYNCED` only when both nodes report a non-empty, non-zero height and top block hash, and both values match. An empty, zero or mismatched value means not synced.
6. **No spend authority and no key access.** Never add an IPC method that confirms, approves or signs a spend. Never read or write walletd key material.

## Working rules

- Keep diffs minimal. Match the surrounding C++ style and naming.
- Every new IPC call, agent tool, file path or outbound connection needs a test that also covers its failure case.
- Never weaken a test to make it pass. Fix the cause.
- Dependencies stay pinned by URL and SHA-256. Never add an unpinned fetch.
- Report a failing gate with its actual output. Never claim that a skipped gate passed.

## Verification gates

Every step must pass, starting from a clean Release build:

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure
```

The full `ctest` run must include and pass these suites: `unit`, `clearnet`, `fonts`, `selftest`, `ariel_unit` and `ariel_fuzz`. A change that passes only some of them is not done.

## When unsure

Pick the more restrictive behavior and fail closed. Ask before you touch the lock path, IPC framing, the path denylist or any network code.
