# XreeAI

A lightweight Windows desktop app that routes chat across **79 free AI providers** with automatic chain fallback, plus a local **OpenAI- and Anthropic-compatible** API server.

Point it at any model, and if that model or provider fails it silently moves down your fallback chain until one answers. No cloud account, no backend — the app is a single native executable that hosts its own UI and API.

> Download: see [Releases](https://github.com/rfhwef/XreeAI/releases).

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

winget (after the manifests in [`packaging/winget`](packaging/winget) are accepted into `microsoft/winget-pkgs`):

```bat
winget install rfhwef.XreeAI
```

Scoop (live now, from [`rfhwef/scoop-bucket`](https://github.com/rfhwef/scoop-bucket)):

```powershell
scoop bucket add rfhwef https://github.com/rfhwef/scoop-bucket
scoop install xreeai
```

---

## Features

- **79 providers** — free tiers, trials and relays. 67 chat/LLM, 7 web-search, TTS, vector and special providers.
- **Chain fallback** — a bare model name is tried across every enabled provider; `provider:model` pins one. Failover happens until the first token is committed, and mid-stream failures splice the next candidate into the same response.
- **Health-aware routing** — providers are ordered by recent success rate, latency and consecutive failures, so a flaky provider drops back automatically without you touching the chain.
- **Tool calling + vision passthrough** — OpenAI `tools`/`tool_choice` and multimodal (image) content are forwarded intact to the provider, in both streaming and non-streaming mode. Image-bearing requests are fronted with vision-capable models; toggle **Vision fallback** in Settings to turn that routing off.
- **Anthropic ⇄ OpenAI translation** — `/v1/messages` accepts Anthropic tools, `tool_use`/`tool_result` blocks and image blocks, translating them to the OpenAI shape on the way out and back on the way in (including a streaming event adapter).
- **Capability-aware endpoints** — `/v1/embeddings` fronts known embedding models when the model is `auto`.
- **Usage dashboard** — per-request log with provider, model, status, latency and tokens, plus today's counts (`GET /api/usage`).
- **Five-tab UI** — Chat, Manage (API keys), Server, Usage, Settings.
- **Manage filters** — search, *No credit card*, *Already added*, *Enabled*, multi-select.
- **Local API server** — drop-in OpenAI (`/v1/chat/completions`) and Anthropic (`/v1/messages`) endpoints with streaming and optional bearer auth, so any OpenAI/Anthropic SDK or tool can use your free providers.
- **Web grounding** — optional Brave / Tavily / Exa / Firecrawl / Linkup / Parallel / SerpAPI search injected into prompts with citations.
- **Text-to-speech** — speak replies via Speechify, keyless Google TTS fallback.
- **Keys encrypted at rest** — saved keys are sealed with Windows DPAPI for the current user, stored as `enc:` blobs in the config.
- **Tray + start with Windows** — a system-tray icon opens the UI or quits; optional run-at-login and a single-instance guard (a second launch raises the first window instead of starting another server).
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

- `packaging/gen-winget.ps1 -Exe build\XreeAI.exe [-Version x.y.z] [-Validate]` reads the project version, computes the SHA256 and writes the winget manifests in [`packaging/winget`](packaging/winget).
- `packaging/sign.ps1 -Thumbprint <thumbprint>` (or `-Pfx <file>`) Authenticode-signs the exe with `signtool`. A code-signing certificate is required — there is none bundled.

---

## Run

Double-click `XreeAI.exe`. It starts a local web server, picks the first free port in **8788–8887**, and opens the UI in an app window (Edge/Chrome) or your default browser.

- UI: `http://127.0.0.1:8788` (or the next free port — see the console banner).
- Set `XREE_NO_BROWSER=1` to suppress the browser launch.
- Runtime data (config, keys) is written to `data/config.json` **next to the exe**.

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
| `POST /v1/messages` | Anthropic messages (stream + non-stream) |
| `POST /v1/messages/count_tokens` | token estimate |
| `POST /v1/embeddings` | embeddings — forwarded to chain providers, `provider:model` pins one |
| `POST /v1/images/generations` | image generation — keyless via Pollinations, or pin a provider with `model` |
| `POST /v1/audio/speech` | text-to-speech — Speechify when a key is saved, else keyless Google TTS |
| `GET /v1/models` | chain entries + cached provider models |
| `GET /health` | liveness |

Set `model` to `auto` / `chain` to use your Settings chain, or `provider:model` to pin a provider.

Requests that carry `tools`, `tool_choice` or image content are passed through to the provider unmodified (aggregation extras like web search are skipped), so OpenAI-style function calling and vision work end to end. The `/v1/messages` endpoint accepts Anthropic tools and image blocks and translates both directions.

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

---

## Providers

Grouped by role. Free tiers and trials only; providers with no free access were excluded.

<details>
<summary><b>Chat / LLM (67)</b></summary>

OpenRouter (`openrouter`), Groq (`groq`), Google AI Studio (`google`), Mistral (`mistral`), Cohere (`cohere`), NVIDIA NIM (`nvidia`), Cloudflare Workers AI (`cloudflare`), OVH AI Endpoints (`ovh`), Requesty (`requesty`), Zhipu AI (`zhipu`), Pollinations (`pollinations`), AI Horde (`aihorde`), Agnes AI (`agnes`), Aion Labs (`aion`), BazaarLink (`bazaarlink`), Kilo Gateway (`kilo`), ModelScope (`modelscope`), AMD Radeon Cloud (`radeon`), Routeway (`routeway`), SEA-LION (`sealion`), UnoRouter (`unorouter`), xKiro (`xkiro`), ElectronHub (`electronhub`), Router9 (`router9`), Septor Labs (`septor`), CLOD (`clod`), BlazeAPI (`blaze`), Api.Airforce (`airforce`), DreamPrompting (`dreamprompting`), ACLIDE (`aclide`), Moondream (`moondream`), LLMTR (`llmtr`), BlockRun (`blockrun`), Typhoon (`typhoon`), Inferbase (`inferbase`), Kenari (`kenari`), KiosAPI (`kiosapi`), Cerebras (`cerebras`), SambaNova (`sambanova`), Together AI (`together`), DeepInfra (`deepinfra`), GitHub Models (`github`), Fireworks (`fireworks`), Novita AI (`novita`), glhf.chat (`glhf`), Chutes (`chutes`), Moonshot (`moonshot`), Scaleway (`scaleway`), SiliconFlow (`siliconflow`), Z.ai (`zai`), Alibaba Model Studio (`dashscope`), LLM7 (`llm7`), OpenCode Zen (`opencodezen`), Arli AI (`arliai`), Nebius AI Studio (`nebius`), Inference.net (`inferencenet`), Hugging Face (`huggingface`), Ollama Cloud (`ollama`), MegaNova AI (`meganova`), Gitee AI (`gitee`), Vercel AI Gateway (`vercel`), Free.ai (`freeai`), Gizmo (`gizmo`), SimpleLLM (`simplellm`), Waterfall (`waterfall`), Logfare (`logfare`), Keenable (`keenable`)

</details>

<details>
<summary><b>Web search / grounding (7)</b></summary>

Brave Search (`brave`), Tavily (`tavily`), Exa (`exa`), Firecrawl (`firecrawl`), Linkup (`linkup`), Parallel (`parallel`), SerpSearch (`serpsearch`)

</details>

<details>
<summary><b>Other (5)</b></summary>

Speechify — text-to-speech (`speechify`), Pinecone — vector DB key storage (`pinecone`), HAL-X (`halx`), AI SENSE (`aisense`), JamAI Base (`jamai`)

</details>

---

## Project layout

```
CMakeLists.txt
src/
  main.cpp        entry, port scan, tray + single instance, browser launch
  util.{hpp,cpp}  paths, UTF-8, base64, DPAPI, run-at-login, file IO
  net.{hpp,cpp}   WinHTTP client (incl. streaming with status hook)
  httpd.{hpp,cpp} Winsock HTTP server
  providers.*     provider registry
  app.*           chat engine, chain fallback, passthrough, usage, UI + API routes, config
  web_ui.hpp      embedded single-page UI (HTML/CSS/JS)
  json.hpp        nlohmann/json (vendored)
packaging/
  winget/         winget manifests (portable installer)
  gen-winget.ps1  fills version + SHA256 into the manifests
  sign.ps1        Authenticode signing via signtool
install.ps1       PowerShell installer (latest release, SHA256-verified)
```

## Notes

- Windows-only (WinHTTP + Winsock + DPAPI).
- Keys at rest are DPAPI-encrypted in `data/config.json`; that directory is gitignored.
- Free tiers change without notice — if a provider starts erroring, check its dashboard.
