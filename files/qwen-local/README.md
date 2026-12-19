# Qwen Code with the local Qwen4-35B model

- `qwen-local`: starts the model on the GPU and Qwen Code in the current folder, stops the model on exit. Needs about 13 GB of free memory (text mode).
- `serve-gpu.sh`: the server alone. `text-mode`: choose the text console for the next start only. `qwen-settings.json`: `~/.qwen/settings.json`.
- `qwen-server` + `qwen-server.service`: the model as a system service in text mode. Install the script as `/usr/local/libexec/qwen-server` and the
  unit in `/etc/systemd/system`, and add `systemd.wants=qwen-server.service` to the text-mode boot entry's options; the desktop entry does not
  start it (too little memory next to the desktop). It listens on `127.0.0.1:8080` with a 32768-token context; other settings go into
  `/etc/qwen-server.conf` (`MODEL=`, `CTX=`). `qwen-local` uses the running service and leaves it running. To reach it from your other devices
  over Tailscale or Headscale: `tailscale serve --bg --tcp 8080 tcp://127.0.0.1:8080` (kept across restarts; tailnet only).
- `qwen4-template.jinja`: the model's chat template with one change, used by `qwen-server` when installed as
  `/usr/local/share/qwen-server/qwen4-template.jinja`. The original stops with an error when a request turns thinking off while
  `reasoning_effort` is set, which is what Qwen Code's `/compress` does ("Could not compress chat history, due to an API error").
  In the copy, thinking off wins.
- Thinking limit: `qwen-server` lets the model think for at most 3000 tokens per answer (`THINK_BUDGET=` in `/etc/qwen-server.conf`,
  `-1` = no limit). Without it a hard task used the whole answer length on thinking, and Qwen Code showed "thought for 4m" and no answer.
- Repetition breaker: `qwen-server` starts llama-server with DRY sampling (`DRY=` in `/etc/qwen-server.conf`, `0` = off), which stops
  word loops such as "proportional proportional ..." that appeared deep in a long conversation.
- `qwen-lid-lock.service`: started and stopped with `qwen-server.service`; while the server runs, closing the lid does not put the
  laptop to sleep. Install it in `/etc/systemd/system` too. With the lid closed the laptop cools worse, so the model slows down sooner.
- `qwen-state.py`: keeps the model state after Qwen Code's instructions in `~/.cache/qwen-local` (private folder; the files also hold the first
  question and answer). llama-server stores its context checkpoints with the state, and one lies at the start of the user's message. The state is
  written after the first request that did not fit the saved one, separately for chats and one-shot calls (their instructions differ), and is
  renewed with a new model or llama.cpp build.

Measured 2026-12-19, reading time of the first request, started in another folder than the one the state was saved from:

| | Qwen4-35B before | with the saved state | Qwen2.5-1.5B before | with the saved state |
|---|---|---|---|---|
| chat | 57.6 s (8741 tokens) | 4.5 s (523 tokens) | 16.6 s | 1.4 s |
| one-shot (`-p`) | 32.0 s (5221 tokens) | 3.9 s (523 tokens) | 8.3 s | 0.9 s |

A greedy 350-token answer of Qwen4-35B is identical with and without the loaded state. The files take about 0.9 GB in total, loading takes 0.2 to 0.4 s.
