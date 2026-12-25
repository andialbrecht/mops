---
title: Assistant
nav: Assistant
group: Guide
summary: Optional OpenAI-compatible assistant for drafting and reviewing scripts and patches.
order: 50
---

# Assistant

mops includes an optional chat assistant that connects to any **OpenAI-compatible chat completions API** — local servers (LM Studio, Ollama, llama.cpp) or hosted providers (OpenRouter, OpenAI).

Unconfigured, only **Assistant…** appears on the status bar. Once configured, that entry toggles the assistant panel (`Ctrl+L`), and settings are accessible from the panel or via **Commands**.

## Privacy and connectivity

- Nothing is sent unless you submit a prompt (no background indexing or telemetry).
- A badge next to the input shows whether the active endpoint is *on this machine* or *over the internet*.
- Local endpoints require no API key. If configured, the key is stored in `ai.key` inside the mops app-data folder and is never exposed to the web view.
- For local models with weak tool-calling support, disable tool calling in settings to fall back to fenced Lua code blocks.

## Scope and conversations

The assistant shares the right dock with the Inspector (`Ctrl+L`). Its header shows the active scope:

- **Script view:** scoped to the open script (highlight lines to target a selection).
- **Canvas view:** scoped to the selected script node or the patch (if patch scope is enabled in settings).

Each library script keeps its own conversation across sessions, separate from patch conversations.

## Proposals and review

The assistant has read-only access to the patch, built-in node sources, and `check_script` (to compile-check Lua code before proposing it). **It never modifies your patch or scripts directly.**

| Proposal type | How you review it |
|---|---|
| **Script** | Inline diff in the script editor (additions highlighted, removals struck through) with a review bar: change count, `‹ ›` navigation, **Accept** (`Ctrl+Enter`), **Discard**, and **Later** (`Esc`) |
| **Patch** | Diff summary listing the proposed node, cable, and parameter changes |

Clicking **Later** restores your editor code while keeping the proposal open in chat (**Review in the editor** reopens it). If you edited the script after the proposal was generated, the review bar warns that accepting will replace your edits. Accepted proposals can be undone once.

## Storage and skills

Files are stored in the mops application data folder (next to your [script folder](editor.html#script-folder)):

| Path | Contents |
|---|---|
| `ai.key` | API key for hosted endpoints (user-readable only) |
| `chats/` | Saved conversations (not embedded in presets/DAW projects; delete manually in settings) |
| `skills/` | Optional Markdown notes offered to the model by name and loaded only on request |

Use `skills/` for reusable conventions (e.g. preferred voicing style, drum map format, or coding patterns). The full mops scripting API is already included in the system prompt and does not need to be added as a skill.
