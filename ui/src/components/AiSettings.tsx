import { useEffect, useState } from "react";

import * as ai from "../ai";
import type { AiChatSummary, AiConfig } from "../ai";

/**
 * Where the assistant is configured, and the only trace of it in a mops that has none.
 *
 * It has to be reachable when nothing is set up -- otherwise there is no way to set
 * anything up -- so it lives off the status strip along the bottom, which by design
 * never folds away.
 *
 * The key field is write-only in both directions. The plugin says whether there is one
 * and where it came from; it never answers with the key, and this never asks.
 */

interface Props {
  onClose: () => void;
  /** The catalogue has to be read again afterwards: whether the assistant exists at all
      is a property of the plugin, and it may have just changed. */
  onConfigured: () => void;
}

const endpointSuggestions = [
  { label: "LM Studio", endpoint: "http://localhost:1234/v1" },
  { label: "Ollama", endpoint: "http://localhost:11434/v1" },
  { label: "llama.cpp", endpoint: "http://localhost:8080/v1" },
  { label: "OpenRouter", endpoint: "https://openrouter.ai/api/v1" },
  { label: "OpenAI", endpoint: "https://api.openai.com/v1" },
];

export function AiSettings({ onClose, onConfigured }: Props) {
  const [config, setConfig] = useState<AiConfig | null>(null);
  const [key, setKey] = useState("");
  const [keyTouched, setKeyTouched] = useState(false);
  const [chats, setChats] = useState<AiChatSummary[]>([]);
  const [saved, setSaved] = useState(false);

  useEffect(() => {
    void ai.getConfig().then(setConfig);
    void ai.listChats().then(setChats);
  }, []);

  useEffect(() => {
    const close = (event: KeyboardEvent) => {
      if (event.key === "Escape" && !event.defaultPrevented) onClose();
    };

    window.addEventListener("keydown", close);
    return () => window.removeEventListener("keydown", close);
  }, [onClose]);

  if (config === null) return null;

  const patch = (change: Partial<AiConfig>) => setConfig({ ...config, ...change });

  const save = async () => {
    const updated = await ai.setConfig(config, key, keyTouched);
    setConfig(updated);
    setKey("");
    setKeyTouched(false);
    setSaved(true);
    onConfigured();
  };

  const field = (label: string, hint: string, control: React.ReactNode) => (
    <label className="aiField">
      <span className="aiField__label">{label}</span>
      {control}
      <span className="aiField__hint">{hint}</span>
    </label>
  );

  return (
    <div className="focus" role="dialog" aria-label="Assistant settings">
      <header className="focus__head">
        <h2>Assistant</h2>
        <button type="button" className="linkButton" onClick={onClose}>
          Close <span className="button__key">Esc</span>
        </button>
      </header>

      <div className="aiSettings">
          <p className="hint">
            Anything that speaks the OpenAI chat API: a model on this machine, or a hosted
            one. With nothing configured here, the assistant does not appear in the editor
            at all.
          </p>

          {field(
            "Endpoint",
            "The base a provider documents. mops adds /chat/completions.",
            <>
              <input
                className="textInput"
                value={config.endpoint}
                placeholder="http://localhost:1234/v1"
                onChange={(event) => patch({ endpoint: event.target.value })}
              />
              <span className="aiSuggestions">
                {endpointSuggestions.map((suggestion) => (
                  <button
                    key={suggestion.label}
                    type="button"
                    className="linkButton"
                    onClick={() => patch({ endpoint: suggestion.endpoint })}
                  >
                    {suggestion.label}
                  </button>
                ))}
              </span>
            </>,
          )}

          {field(
            "Model",
            "Exactly as the provider names it.",
            <input
              className="textInput"
              value={config.model}
              placeholder="qwen2.5-coder-14b"
              onChange={(event) => patch({ model: event.target.value })}
            />,
          )}

          {/* The privacy statement, such as it is, stated as a fact about the endpoint
              rather than as a promise. */}
          {(() => {
            const endpoint = config.endpoint.trim();
            const local = ai.isLocalEndpoint(endpoint);
            return (
              <p className={local ? "aiNote aiNote--local" : "aiNote"}>
                {endpoint.length === 0
                  ? "Nothing is configured, so nothing leaves this machine."
                  : local
                    ? "This endpoint is on your own machine or network. Your patches and scripts do not leave it."
                    : "This endpoint is on the internet. Your patches, scripts and questions are sent to it."}
              </p>
            );
          })()}

          <hr className="rule" />

          {field(
            "API key",
            config.hasKey
              ? `There is one, from ${
                  config.keySource === "stored"
                    ? `${config.keyPath}, readable only by you`
                    : config.keySource === "file"
                      ? "the file below"
                      : "the environment variable below"
                }. mops will not show it again.`
              : "A model on this machine needs none. Leave it empty for one.",
            <input
              className="textInput"
              type="password"
              value={key}
              placeholder={config.hasKey ? "•••••••• — type to replace" : ""}
              onChange={(event) => {
                setKey(event.target.value);
                setKeyTouched(true);
              }}
            />,
          )}

          {config.hasKey && !keyTouched && (
            <button
              type="button"
              className="linkButton"
              onClick={() => {
                setKey("");
                setKeyTouched(true);
              }}
            >
              Forget the stored key
            </button>
          )}

          <details className="aiAdvanced">
            <summary>Keeping the key somewhere else</summary>

            {field(
              "Key file",
              "A file mops reads instead of storing one. Wins over the stored key.",
              <input
                className="textInput"
                value={config.keyFile}
                onChange={(event) => patch({ keyFile: event.target.value })}
              />,
            )}

            {field(
              "Environment variable",
              "The name of one, for a key that already lives in your shell.",
              <input
                className="textInput"
                value={config.keyEnv}
                placeholder="OPENAI_API_KEY"
                onChange={(event) => patch({ keyEnv: event.target.value })}
              />,
            )}
          </details>

          <hr className="rule" />

          <div className="aiRow">
            {field(
              "Context",
              "The model's window. Too low and it re-reads the same reference forever; too high and the provider says so.",
              <input
                className="textInput textInput--number"
                type="number"
                min={1000}
                step={1000}
                value={config.contextTokens}
                onChange={(event) => patch({ contextTokens: Number(event.target.value) })}
              />,
            )}

            {field(
              "Answer length",
              "Tokens, at most. A rewritten script has to fit in here whole — too low and it is cut off mid-script.",
              <input
                className="textInput textInput--number"
                type="number"
                min={16}
                step={256}
                value={config.maxTokens}
                onChange={(event) => patch({ maxTokens: Number(event.target.value) })}
              />,
            )}

            {field(
              "Temperature",
              "Lower is steadier. 0.2 is a good place for code.",
              <input
                className="textInput textInput--number"
                type="number"
                min={0}
                max={2}
                step={0.1}
                value={config.temperature}
                onChange={(event) => patch({ temperature: Number(event.target.value) })}
              />,
            )}
          </div>

          <label className="aiToggle">
            <input
              type="checkbox"
              checked={config.tools}
              onChange={(event) => patch({ tools: event.target.checked })}
            />
            <span>
              <strong>Let it use tools</strong>
              <em>
                Reading the patch, checking that a script compiles, looking up an example
                script. Turn this off for a small local model that cannot call tools — it will
                answer with a script in a code block instead, and mops will offer that.
              </em>
            </span>
          </label>

          <label className="aiToggle">
            <input
              type="checkbox"
              checked={config.streaming}
              onChange={(event) => patch({ streaming: event.target.checked })}
            />
            <span>
              <strong>Stream the answer</strong>
              <em>Words as they are written, rather than all at once at the end.</em>
            </span>
          </label>

          <label className="aiToggle">
            <input
              type="checkbox"
              checked={config.patchScope}
              onChange={(event) => patch({ patchScope: event.target.checked })}
            />
            <span>
              <strong>Let it see the whole patch</strong>
              <em>
                Off means the assistant is for scripts only, and the document is never sent.
              </em>
            </span>
          </label>

          <hr className="rule" />

          <h3 className="aiSettings__section">Conversations</h3>
          <p className="hint hint--small">
            Stored in {config.chatsPath}, not in the patch — so a preset you share carries
            what the plugin plays and not what you said to it. Nothing here is deleted for
            you.
          </p>

          {chats.length === 0 ? (
            <p className="hint hint--small">Nothing stored yet.</p>
          ) : (
            <ul className="aiChats">
              {chats.map((entry) => (
                <li key={entry.id}>
                  <span className="aiChats__scope">{ai.scopeLabel(entry.scope)}</span>
                  <span className="aiChats__meta">
                    {entry.messages} message{entry.messages === 1 ? "" : "s"} ·{" "}
                    {Math.max(1, Math.round(entry.bytes / 1024))} kB
                  </span>
                  <button
                    type="button"
                    className="linkButton"
                    onClick={() => void ai.deleteChat(entry.id).then(setChats)}
                  >
                    Delete
                  </button>
                </li>
              ))}
            </ul>
          )}

          <p className="hint hint--small">
            Your own notes for the assistant go in {config.skillsPath} as Markdown files.
            Each one is offered to the model by name, and read only when it asks.
          </p>
        </div>

      <footer className="aiSettings__foot">
        {saved && (
          <span className="hint hint--small">
            {config.configured
              ? "Saved. The assistant is in the inspector column and beside the code."
              : "Saved. An endpoint and a model are still needed before it appears."}
          </span>
        )}

        <span className="assistant__spacer" />

        <button type="button" className="button" onClick={() => void save()}>
          Save
        </button>
      </footer>
    </div>
  );
}
