import { describe, expect, it } from "vitest";

import { Drafts } from "./drafts";

describe("drafts", () => {
  it("hands unsaved text back once", () => {
    const drafts = new Drafts();
    drafts.park("user.a", "typed", "file");

    expect(drafts.take("user.a", "file")).toEqual({ source: "typed", fileChanged: false });
    expect(drafts.take("user.a", "file")).toBeUndefined();
  });

  it("keeps nothing for text that was saved", () => {
    const drafts = new Drafts();
    drafts.park("user.a", "file", "file");

    expect(drafts.take("user.a", "file")).toBeUndefined();
  });

  it("says when the file changed underneath", () => {
    const drafts = new Drafts();
    drafts.park("user.a", "typed", "file");

    expect(drafts.take("user.a", "edited elsewhere")).toEqual({ source: "typed", fileChanged: true });
  });

  it("does not bring back a script that was replaced", () => {
    const drafts = new Drafts();
    drafts.park("user.a", "typed", "file");
    drafts.park("user.b", "other", "file");
    drafts.forget("user.a");

    expect(drafts.take("user.a", "replacement")).toBeUndefined();
    expect(drafts.take("user.b", "file")?.source).toBe("other");
  });
});
