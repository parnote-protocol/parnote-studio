# AI models in Parnote Studio

The agent works through an endpoint, a server of models. Parnote Studio
offers three ways to get one. Each endpoint is a section of
`parnote-studio.ini` (`~/.config/parnote-studio/parnote-studio.ini` on
Linux and macOS), which the [Endpoints settings](settings:endpoint)
edit for you.

## The built-in model

The built-in local model (Gemma 4 E2B, 3.4 GB) needs no server, no
account and no GPU: a `Q4_0` quantization of Gemma 4 E2B, Apache 2.0. It
runs inside the Parnote Studio window on the processor, so nothing
leaves this computer.

- **Setup:** the empty transcript's Download button fetches the file
  (3.4 GB) from Hugging Face into the state directory's `models` folder,
  checks its SHA-256, and adds an endpoint of kind `builtin` for it.
  Cancel keeps what came, to resume later. This download is a clear-net
  request, not routed through walletd or Tor (Hugging Face sees this
  computer's IP address): Studio says so first, and the button works only
  once you tick the box; nothing is ever fetched in the background.
- **Needs:** a processor with AVX2 (x86-64) or the dot product
  instructions (arm64, every Apple processor), and 6 GB of memory.
- **Review:** read what it writes before acting on it, as with any
  model.
- **Limits:** it is slow and far less capable than a service's models,
  answers one request at a time, and reads no images.

To use another copy of the file, set the environment variable
`PROSPERO_BUILTIN_MODEL` to its path. [The built-in
model](help:config#the-built-in-model) has the details.

## An API key

Use Add endpoint... in Settings, pick the API the service speaks, and
set its key. A key is never written into the file itself: set `key` to
`env:NAME` to read it from the environment variable NAME, or to
`file:PATH` to read it from a file that holds only the key.

    [endpoint anthropic]
    kind = anthropic
    url = https://api.anthropic.com
    key = env:ANTHROPIC_API_KEY

    [endpoint openai]
    kind = responses
    url = https://api.openai.com/v1
    key = env:OPENAI_API_KEY

    [endpoint deepseek]
    url = https://api.deepseek.com
    key = env:DEEPSEEK_API_KEY

    [endpoint openrouter]
    url = https://openrouter.ai/api
    key = file:~/.config/openrouter.key

DeepSeek and OpenRouter speak the OpenAI Chat Completions API, the
default kind (`openai`), so they need only a URL and a key.

## A local llama.cpp server

Point an endpoint of the default kind at a running `llama-server`, on
this computer or on your network:

    [endpoint local]
    url = http://127.0.0.1:8080

A URL ending in `/v1` works too. Parnote Studio reads the server's model
list from `/v1/models`, including each model's context size (`n_ctx`),
asks how many requests it serves at once (its `--parallel` slots, or a
router's `max_instances`), and shows llama.cpp's prompt progress and
cache reuse figures when the server reports them. A router serving several models
(`llama-server --models-dir DIR`) is found the same way. A server on
another machine, such as `http://gpu.local:8080` over a LAN or Tailscale,
is set up the same way.

Ollama serves the same API under `/v1`:

    [endpoint ollama]
    url = http://127.0.0.1:11434/v1

Parnote Studio does not start or manage the server: run it yourself,
then add the endpoint.

## Picking the model

A new session gets the Defaults page's `model`, as `ENDPOINT/MODEL` such
as `local/qwen3-coder`, else the first model an endpoint lists. The New
session dialog lists every endpoint's models, to pick another for one
session.
