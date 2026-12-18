# Qwen Code with the local Qwen4-35B model

- `qwen-local`: starts the model on the GPU and Qwen Code in the current folder, stops the model on exit. Needs about 13 GB of free memory (text mode).
- `serve-gpu.sh`: the server alone. `text-mode`: choose the text console for the next start only. `qwen-settings.json`: `~/.qwen/settings.json`.
- `qwen-state.py`: keeps the model state after Qwen Code's instructions in `~/.cache/qwen-local` (private folder; the files also hold the first
  question and answer). llama-server stores its context checkpoints with the state, and one lies at the start of the user's message. The state is
  written after the first request that did not fit the saved one, separately for chats and one-shot calls (their instructions differ), and is
  renewed with a new model or llama.cpp build.

Measured with Qwen2.5-1.5B (2026-12-19), first request in another folder than the saved one:

| | prompt | read before | read with the saved state |
|---|---|---|---|
| chat | ~8590 tokens | 16.6 s | 1.4 s (499 tokens) |
| one-shot (`-p`) | ~5090 tokens | 8.3 s | 0.9 s (416 tokens) |

Not yet measured with Qwen4-35B (recurrent state, needs text mode).
