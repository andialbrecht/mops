// What a key is called where it is shown: in Commands, beside the action it runs.

import { describe, expect, it } from "vitest";

import { keyLabel } from "./keys";

describe("naming a key", () => {
  it("spells the modifier and the key", () => {
    expect(keyLabel("Mod-k")).toBe("Ctrl+K");
    expect(keyLabel("Mod-Shift-Enter")).toBe("Ctrl+Shift+↵");
  });

  it("keeps the minus key, which is also the separator", () => {
    expect(keyLabel("Mod--")).toBe("Ctrl+−");
  });
});
