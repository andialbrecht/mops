import { describe, expect, it } from "vitest";

import { isLocalEndpoint } from "./aiEndpoint";

// Keep this table in sync with `testLocalEndpointDetection` in `tests/AiTests.cpp`.
const cases: Array<[string, boolean]> = [
  ["", false],
  ["http://localhost:1234/v1", true],
  ["localhost:1234/v1", true],
  ["http://127.0.0.1:11434/v1", true],
  ["http://[::1]:1234/v1", true],
  ["http://studio.local:8080/v1", true],
  ["http://10.0.0.5:8080/v1", true],
  ["http://192.168.1.42:1234/v1", true],
  ["http://172.16.0.1:1234/v1", true],
  ["http://172.31.255.1:1234/v1", true],
  ["http://172.32.0.1:1234/v1", false],
  ["https://api.openai.com/v1", false],
  ["https://openrouter.ai/api/v1", false],
];

describe("isLocalEndpoint", () => {
  it.each(cases)("classifies %j as local=%s", (endpoint, expected) => {
    expect(isLocalEndpoint(endpoint)).toBe(expected);
  });
});
