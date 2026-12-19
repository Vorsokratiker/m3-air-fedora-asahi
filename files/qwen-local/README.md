# Qwen Code with the local Qwen4-35B model

- `qwen-local`: starts the model on the GPU and Qwen Code in the current folder, stops the model on exit. Needs about 13 GB of free memory (text mode).
- `serve-gpu.sh`: the server alone. `text-mode`: choose the text console for the next start only. `qwen-settings.json`: `~/.qwen/settings.json`.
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
