# XreeAI

A lightweight Windows desktop app that routes chat across **111 free AI providers** with automatic chain fallback, plus a local **OpenAI- and Anthropic-compatible** API server.

Point it at any model, and if that model or provider fails it silently moves down your fallback chain until one answers. No cloud account, no backend — the app is a single native executable that hosts its own UI and API.

> Download: see [Releases](https://github.com/rfhwef/XreeAI/releases). Benchmark: [rfhwef.github.io/XreeAI/bench](https://rfhwef.github.io/XreeAI/bench/). Honest comparison: [XreeAI vs FreeLLMAPI](https://rfhwef.github.io/XreeAI/comparison/).

---

## Install

Windows 10/11 x64. No runtime, no dependencies — the installer pulls the latest release and drops a single exe.

PowerShell:

```powershell
irm https://raw.githubusercontent.com/rfhwef/XreeAI/main/install.ps1 | iex
```

cmd:

```bat
powershell -NoProfile -ExecutionPolicy Bypass -Command "irm https://raw.githubusercontent.com/rfhwef/XreeAI/main/install.ps1 | iex"
```

Installs to `%LOCALAPPDATA%\XreeAI`, adds Desktop and Start Menu shortcuts, and launches the app. Run the script directly for options: `-Version 1.1.0`, `-InstallDir <path>`, `-NoLaunch`, `-NoShortcuts`. The download is verified against the release's published SHA256 before it is moved into place.

Scoop (live now, from [`rfhwef/scoop-bucket`](https://github.com/rfhwef/scoop-bucket)):

```powershell
scoop bucket add rfhwef https://github.com/rfhwef/scoop-bucket
scoop install xreeai
```

---

## Features

- **111 providers** — free tiers, trials and relays. 89 chat/LLM, 10 web-search, 4 speech, 3 vector, 2 embeddings-only and 3 special providers.
- **Live catalog feed** — at startup the app pulls [`catalog.json`](catalog.json) from this repo and merges it over the compiled registry, so new providers and model fixes land without a rebuild. Entries are validated at the boundary (id shape, kind, API dialect, HTTPS base) and a bad feed changes nothing. Cached to `data/catalog.json`; toggle in Settings, refresh from **Settings → Live catalog feed**. Override the URL with `XREE_CATALOG_URL`.
- **Per-provider quota caps** — set daily/monthly request and token caps per provider in **Settings → Provider quotas**. At the cap the provider pauses itself, the chain skips it, and it resumes when the UTC period rolls over. Counters persist in `data/quota.json`. The quotas table shows today's requests/tokens against each cap so you can see headroom at a glance.
- **Multiple keys per provider** — paste extra keys for the same provider (one per line) in **Manage**. Each request round-robins across the keys, and a key that answers `401`/`403`/`429` is skipped for a fresh one before the provider is dropped, so a per-key free-tier limit doesn't take the provider out of rotation.
- **429 / Retry-After auto-cooldown** — a provider that answers `429` (or `503` with a `Retry-After`) is put on cooldown for the advertised window, clamped to 5–900 s (`429` with no header defaults to 60 s). Cooling providers sort to the back of the chain and are skipped unless every candidate is cooling. Cooldown is only applied when *all* of a provider's key attempts fail. The remaining time shows next to the provider in **Manage**.
- **Chain fallback** — a bare model name is tried across every enabled provider; `provider:model` pins one. Failover happens until the first token is committed, and mid-stream failures splice the next candidate into the same response.
- **Opt-in response cache** — toggle **Response cache** in Settings to reuse identical non-stream chat completions for 10 minutes. Hits are tagged `X-Xree-Cache: hit`; the cache is bounded (100 entries, expired entries evicted first) and cleared the moment you switch the toggle off.
- **Health-aware routing** — providers are ordered by recent success rate, latency and consecutive failures, so a flaky provider drops back automatically without you touching the chain.
- **Tool calling + vision passthrough** — OpenAI `tools`/`tool_choice` and multimodal (image) content are forwarded intact to the provider, in both streaming and non-streaming mode. Image-bearing requests are fronted with vision-capable models; toggle **Vision fallback** in Settings to turn that routing off.
- **Anthropic ⇄ OpenAI translation** — `/v1/messages` accepts Anthropic tools, `tool_use`/`tool_result` blocks and image blocks, translating them to the OpenAI shape on the way out and back on the way in (including a streaming event adapter).
- **Capability-aware endpoints** — `/v1/embeddings` fronts known embedding models when the model is `auto`.
- **Usage dashboard** — per-request log with provider, model, status, latency, **time-to-first-token** and tokens. Six summary cards (requests, failures, p50 latency, p95 latency, average TTFT, today), a per-provider analytics table (requests / failures / p50 / p95 / avg TTFT), and today's counts (`GET /api/usage`).
- **Five-tab UI** — Chat, Manage (API keys), Server, Usage, Settings.
- **Manage filters** — search, *No credit card*, *Already added*, *Enabled*, multi-select.
- **Local API server** — drop-in OpenAI (`/v1/chat/completions`, `/v1/completions`, `/v1/responses`) and Anthropic (`/v1/messages`) endpoints with streaming and optional bearer auth, so any OpenAI/Anthropic SDK or tool can use your free providers. Also serves `/v1/audio/transcriptions` (Groq Whisper, else Deepgram Nova) and a machine-readable `GET /v1/openapi.json` with a browsable `GET /v1/docs`.
- **Web grounding** — optional Brave / Tavily / Exa / Firecrawl / Linkup / Parallel / SerpAPI / Serper / Google Programmable Search / Jina search injected into prompts with citations.
- **Text-to-speech** — speak replies via Speechify, ElevenLabs, Deepgram or Cartesia, keyless Google TTS fallback.
- **Keys encrypted at rest** — saved keys are sealed with Windows DPAPI for the current user, stored as `enc:` blobs in the config.
- **Tray + start with Windows** — a system-tray icon opens the UI or quits; right-click gives quick routing (pin a provider from the tray, or back to Auto) and an API server toggle. `Ctrl+Alt+X` opens the UI from anywhere. Optional run-at-login and a single-instance guard per data directory (a second launch raises the first window instead of starting another server).
- **Headless + portable + service** — `--headless` runs the API server with no tray and no browser (ideal for a service); `--data <dir>`, `--portable` or `XREE_DATA` keep config, keys and logs wherever you point them; `--port <n>` sets the UI port. `--install-service` / `--uninstall-service` register or remove a Windows service named **XreeAI** that runs `--service --headless --no-browser` at boot (admin required to install).
- **Self-backing-up config** — before every write to `data/config.json`, the previous file is copied to `data/config.json.bak`, so a bad edit or a crash mid-write never costs you the last good config.
- **Drag-reorder chain** — in **Settings**, the fallback chain renders as draggable rows with ↑ / ↓ / × controls; drag or nudge to reorder, click × to drop an entry. The text box and the list stay in sync.
- **One-click client setup** — **Server → One-click client setup** generates ready-to-paste config for **Claude Code, Qoder, OpenCode, Kilo Code, Cline, Roo Code, Pi, Codex CLI, Cursor, Aider, Continue, Zed and JetBrains**, pointed at your local server with your token. Copy or download each file.
- **Silent self-update** — on startup the app hashes its own exe, pulls the latest release's SHA256 from GitHub, and if a newer build is out it downloads, verifies and swaps the exe in place. `data/` (keys, usage) is never touched. Toggle it in Settings; when it can't write the exe (e.g. read-only install dir) a banner links to the release instead.
- **Hardened HTTP edge** — 32 KB header cap with `431`, 64 MB body cap, and a concurrency gate that sheds load above 128 in-flight connections.
- **Self-contained** — statically linked, no runtime to install. Config is a single JSON file next to the exe.

---

## Requirements

- **Windows 10/11 (x64)** to run.
- To build: **MinGW-w64 g++** with C++20 (e.g. the winlibs / MSYS2 toolchain) **or** MSVC 2022. **CMake 3.20+** optional.

Only the Windows SDK libraries `winhttp`, `ws2_32`, `shell32`, `crypt32` and `advapi32` are used — no third-party dependencies. The JSON parser is vendored (`src/json.hpp`).

---

## Build

### CMake (MinGW)

```sh
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

### CMake (MSVC)

```sh
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

### Direct g++ (no CMake)

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter \
    -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 \
    -o build/XreeAI.exe \
    src/main.cpp src/util.cpp src/net.cpp src/httpd.cpp src/providers.cpp src/app.cpp \
    -lwinhttp -lws2_32 -lshell32 -lcrypt32 -ladvapi32 -static-libgcc -static-libstdc++
```

The binary lands in `build/XreeAI.exe`.

### Packaging

- `packaging/sign.ps1 -Thumbprint <thumbprint>` (or `-Pfx <file>`) Authenticode-signs the exe with `signtool`. A code-signing certificate is required — there is none bundled.

---

## Run

Double-click `XreeAI.exe`. It starts a local web server, picks the first free port from **8788**, and opens the UI in an app window (Edge/Chrome) or your default browser.

- UI: `http://127.0.0.1:8788` (or the next free port — see the console banner).
- `Ctrl+Alt+X` opens the UI; the tray icon opens it too. Right-click the tray for quick routing and the API server toggle.
- Set `XREE_NO_BROWSER=1` to suppress the browser launch.
- Runtime data (config, keys, usage, quota counters, catalog cache) is written to `data/` **next to the exe**.

Flags:

| Flag | Effect |
| --- | --- |
| `--headless` | Start the API server only — no tray, no browser |
| `--no-browser` | Start normally without launching a browser |
| `--port <n>` | First UI port to try (default `8788`, scans 100 up) |
| `--data <dir>` / `-d` | Data directory (default `data/` next to the exe) |
| `--portable` | Force `data/` next to the exe even if `XREE_DATA` is set |
| `--dump-catalog` | Print the compiled provider registry as feed JSON (schema 1) and exit |
| `--service` | Run as a Windows service (used by the SCM; implies `--headless --no-browser`) |
| `--install-service` | Register the **XreeAI** Windows service (auto-start) for this exe, then exit (admin) |
| `--uninstall-service` | Stop and remove the **XreeAI** Windows service, then exit (admin) |
| `--version` / `-v` | Print the version and exit |

Environment: `XREE_DATA` (data dir), `XREE_NO_BROWSER`, `XREE_CATALOG_URL` (override the feed URL).

---

## Configure

1. **Manage** — paste an API key for any provider you want to use, toggle it on ("Enabled"), and hit **Test**. Use the filters to find free / no-card / already-added providers quickly. Keyless providers (Pollinations, AI Horde) work without a key.
2. **Settings** — set the fallback chain, one entry per line, e.g.:

   ```
   deepseek-4.1-flash
   glm-5.3-flash
   openrouter:meta-llama/llama-3.3-70b-instruct:free
   ```

   - A **bare** name (`deepseek-4.1-flash`) is tried across up to 10 enabled providers.
   - `provider:model` pins the exact provider.
   - Also set temperature, max tokens, system prompt, request timeout and the default web-search provider here.
3. **Chat** — pick a provider and model (or use Chain mode), then talk. Failed attempts are shown as trace lines with the reason.

Keys are sealed with **Windows DPAPI** (current user) and stored as `enc:` blobs in `data/config.json`; they are masked in every UI/API response. A key sealed by another Windows user or machine cannot be decrypted and is treated as unset.

---

## Local API server

In the **Server** tab, set host/port (default `127.0.0.1:8789`), optionally a bearer token, and start it. It speaks both APIs:

| Endpoint | Purpose |
| --- | --- |
| `POST /v1/chat/completions` | OpenAI chat (stream + non-stream) |
| `POST /v1/completions` | OpenAI legacy text completions (`prompt` in/out) |
| `POST /v1/responses` | OpenAI Responses API (stream + non-stream — full SSE event sequence) |
| `POST /v1/messages` | Anthropic messages (stream + non-stream) |
| `POST /v1/messages/count_tokens` | token estimate |
| `POST /v1/embeddings` | embeddings — forwarded to chain providers, `provider:model` pins one |
| `POST /v1/images/generations` | image generation — keyless via Pollinations, or pin a provider with `model` |
| `POST /v1/audio/speech` | text-to-speech — Speechify when a key is saved, else keyless Google TTS |
| `POST /v1/audio/transcriptions` | speech-to-text — Groq Whisper (`whisper-large-v3-turbo`) when a Groq key is saved, else Deepgram Nova |
| `GET /v1/models` | chain entries + cached provider models |
| `GET /v1/openapi.json` | OpenAPI 3.0.3 spec for this API (unauthenticated) |
| `GET /v1/docs` | browsable endpoint reference (unauthenticated) |
| `GET /health` | liveness |

Set `model` to `auto` / `chain` to use your Settings chain, or `provider:model` to pin a provider.

Requests that carry `tools`, `tool_choice` or image content are passed through to the provider unmodified (aggregation extras like web search are skipped), so OpenAI-style function calling and vision work end to end. The `/v1/messages` endpoint accepts Anthropic tools and image blocks and translates both directions. `/v1/completions` and `/v1/responses` resolve the same chain/pin routing as `/v1/chat/completions`.

```sh
# OpenAI-compatible
curl http://127.0.0.1:8789/v1/chat/completions \
  -H "Content-Type: application/json" \
  -H "Authorization: Bearer YOUR_LOCAL_TOKEN" \
  -d '{"model":"auto","messages":[{"role":"user","content":"hello"}]}'
```

```sh
# Anthropic-compatible
curl http://127.0.0.1:8789/v1/messages \
  -H "Content-Type: application/json" \
  -H "x-api-key: YOUR_LOCAL_TOKEN" \
  -H "anthropic-version: 2023-06-01" \
  -d '{"model":"auto","max_tokens":256,"messages":[{"role":"user","content":"hello"}]}'
```

Auth accepts `Authorization: Bearer …`, `x-api-key: …`, or `api-key: …`. Leave the token blank to disable auth (localhost only is recommended).

### Point your tools at it

**Server → One-click client setup** writes the config for each of these, with your host, port and token filled in:

| Tool | What it sets |
| --- | --- |
| Claude Code | `~/.claude/settings.json` → `ANTHROPIC_BASE_URL`, `ANTHROPIC_AUTH_TOKEN`, `ANTHROPIC_MODEL=auto` |
| Qoder | OpenAI-compatible base URL + key + model `auto` |
| OpenCode | `opencode.json` with `@ai-sdk/openai-compatible` provider `xreeai` |
| Kilo Code | VS Code settings `kilo-code.apiProvider` / `openAiBaseUrl` / `openAiApiKey` / `openAiModelId` |
| Cline | VS Code settings `cline.*` (OpenAI compatible) |
| Roo Code | VS Code settings `roo-cline.*` (OpenAI compatible) |
| Pi | `OPENAI_BASE_URL` / `OPENAI_API_KEY` env |
| Codex CLI | `~/.codex/config.toml` → `[model_providers.xreeai]` (base_url, `env_key=XREEAI_API_KEY`, `wire_api="chat"`), model `auto` |
| Cursor | text fields for OpenAI API key, override base URL, model `auto` |
| Aider | `~/.aider.conf.yml` → `openai-api-base`, `openai-api-key`, model `openai/auto` |
| Continue | `~/.continue/config.yaml` → provider `openai` with `apiBase` / `apiKey` |
| Zed | `settings.json` → `language_models.openai` (`api_url`, `available_models`) |
| JetBrains | text fields for provider, base URL, API key, model `auto` |

---

## Benchmark

Reproducible, script-driven, machine-specific. Every number on the [benchmark page](https://rfhwef.github.io/XreeAI/bench/) is produced by [`bench/bench.py`](bench/bench.py); the page reads its `results.json` and publishes the raw runs.

On the build machine (Windows 11 10.0.26200 x64, Intel64 Family 6):

| Metric | Value |
| --- | --- |
| Binary size | 3.79 MB |
| Cold start (median of 5) | 226 ms |
| Idle working set | 15.4 MB |
| Local HTTP `GET /api/state` | p50 3.71 ms · p95 24.93 ms · p99 27.99 ms |
| Embedded UI | 75,750 bytes |

```sh
python bench/bench.py --exe build/XreeAI.exe --runs 5 --json bench/results.json
```

It runs the exe with `--no-browser --data <tmp>` and a dead catalog URL so every run is offline and deterministic, then measures cold start to the first `200` on `/api/state`, idle private working set via `tasklist`, and 200 serial loopback requests. A minimal 3-line Node JSON server is included only as an interpreter-floor reference, clearly labeled. Nothing leaves the machine.

To refresh the Pages copy: run the script, then copy `bench/results.json` to `docs/bench/results.json` and commit.

---

## Providers

Grouped by role. Free tiers and trials only; providers with no free access were excluded. The live catalog feed can add more at runtime.

<details>
<summary><b>Chat / LLM (89)</b></summary>

OpenRouter (`openrouter`), Groq (`groq`), Google AI Studio (`google`), Mistral (`mistral`), Cohere (`cohere`), NVIDIA NIM (`nvidia`), Cloudflare Workers AI (`cloudflare`), OVH AI Endpoints (`ovh`), Requesty (`requesty`), Zhipu AI (`zhipu`), Pollinations (`pollinations`), AI Horde (`aihorde`), Agnes AI (`agnes`), Aion Labs (`aion`), BazaarLink (`bazaarlink`), Kilo Gateway (`kilo`), ModelScope (`modelscope`), AMD Radeon Cloud (`radeon`), Routeway (`routeway`), SEA-LION (`sealion`), UnoRouter (`unorouter`), xKiro (`xkiro`), ElectronHub (`electronhub`), Router9 (`router9`), Septor Labs (`septor`), CLOD (`clod`), BlazeAPI (`blaze`), Api.Airforce (`airforce`), DreamPrompting (`dreamprompting`), ACLIDE (`aclide`), Moondream (`moondream`), LLMTR (`llmtr`), BlockRun (`blockrun`), Typhoon (`typhoon`), Inferbase (`inferbase`), Kenari (`kenari`), KiosAPI (`kiosapi`), Cerebras (`cerebras`), SambaNova (`sambanova`), Together AI (`together`), DeepInfra (`deepinfra`), GitHub Models (`github`), Fireworks (`fireworks`), Novita AI (`novita`), glhf.chat (`glhf`), Chutes (`chutes`), Moonshot (`moonshot`), Scaleway (`scaleway`), SiliconFlow (`siliconflow`), Z.ai (`zai`), Alibaba Model Studio (`dashscope`), LLM7 (`llm7`), OpenCode Zen (`opencodezen`), Arli AI (`arliai`), Nebius AI Studio (`nebius`), Inference.net (`inferencenet`), Hugging Face (`huggingface`), Ollama Cloud (`ollama`), MegaNova AI (`meganova`), Gitee AI (`gitee`), Vercel AI Gateway (`vercel`), TokenReply (`tokenreply`), LiteRouter (`literouter`), Composite (`composite`), Cline (`cline`), OrcaRouter (`orcarouter`), InferX (`inferx`), SandBase (`sandbase`), Nous Portal (`nousportal`), CrowLLM (`crowllm`), Dahl Inference (`dahl`), Zro (`zro`), Infron (`infron`), HiLinkup (`hilinkup`), APInex (`apinex`), Yeta (`yeta`), Free.ai (`freeai`), Gizmo (`gizmo`), SimpleLLM (`simplellm`), Waterfall (`waterfall`), Logfare (`logfare`), Keenable (`keenable`), MiniMax (`minimax`), Tencent Hunyuan (`hunyuan`), Volcengine Ark (`ark`), Baidu Qianfan (`qianfan`), iFlytek Spark (`spark`), Hyperbolic (`hyperbolic`), Upstage Solar (`upstage`)

</details>

<details>
<summary><b>Web search / grounding (10)</b></summary>

Brave Search (`brave`), Tavily (`tavily`), Exa (`exa`), Firecrawl (`firecrawl`), Linkup (`linkup`), Parallel (`parallel`), SerpSearch (`serpsearch`), Serper.dev (`serper`), Google Programmable Search (`googlecse`), Jina Search (`jina`)

</details>

<details>
<summary><b>Speech (4)</b></summary>

Speechify (`speechify`), ElevenLabs (`elevenlabs`), Deepgram — Aura TTS + Nova STT (`deepgram`), Cartesia — Sonic TTS (`cartesia`)

</details>

<details>
<summary><b>Embeddings (2)</b></summary>

Voyage AI (`voyage`), Jina Embeddings (`jinaemb`)

</details>

<details>
<summary><b>Vector (3)</b></summary>

Pinecone (`pinecone`), Qdrant Cloud (`qdrant`), Weaviate Cloud (`weaviate`) — key storage only

</details>

<details>
<summary><b>Special (3)</b></summary>

HAL-X (`halx`), AI SENSE (`aisense`), JamAI Base (`jamai`)

</details>

---

## Project layout

```
CMakeLists.txt
catalog.json      live provider feed (schema 1), generated by --dump-catalog
src/
  main.cpp        entry, flags, port scan, tray + hotkey + single instance, browser launch
  util.{hpp,cpp}  paths, UTF-8, base64, DPAPI, run-at-login, file IO
  net.{hpp,cpp}   WinHTTP client (incl. streaming with status hook)
  httpd.{hpp,cpp} Winsock HTTP server
  providers.*     provider registry
  app.*           chat engine, chain fallback, passthrough, usage, quotas, catalog, UI + API routes, config
  web_ui.hpp      embedded single-page UI (HTML/CSS/JS)
  json.hpp        nlohmann/json (vendored)
bench/
  bench.py        reproducible benchmark harness (stdlib only)
  results.json    last run on the build machine
docs/
  index.html      Pages landing page
  bench/          Pages benchmark (reads results.json)
  comparison/     honest XreeAI vs FreeLLMAPI page
packaging/
  scoop/          Scoop manifest
  sign.ps1        Authenticode signing via signtool
install.ps1       PowerShell installer (latest release, SHA256-verified)
```

## Notes

- Windows-only (WinHTTP + Winsock + DPAPI).
- Keys at rest are DPAPI-encrypted in `data/config.json`; that directory is gitignored.
- Free tiers change without notice — if a provider starts erroring, check its dashboard.
