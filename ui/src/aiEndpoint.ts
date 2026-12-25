/**
 * Mirrors `AiConfig::isLocal()` on the C++ side so the settings panel's privacy notice
 * updates live as the user types, rather than waiting for Save. Kept in step via shared
 * test vectors in `ai.test.ts` and `tests/AiTests.cpp`.
 */
export function isLocalEndpoint(endpoint: string): boolean {
  const trimmed = endpoint.trim();
  if (!trimmed) return false;

  // Match juce::URL::getDomain(), which accepts scheme-less host[:port]/path strings.
  const candidate = trimmed.includes("://") ? trimmed : `http://${trimmed}`;

  try {
    const rawHost = new URL(candidate).hostname.toLowerCase();
    const host = rawHost.startsWith("[") && rawHost.endsWith("]") ? rawHost.slice(1, -1) : rawHost;

    if (!host) return false;
    if (host === "localhost" || host === "127.0.0.1" || host === "::1" || host.endsWith(".local")) {
      return true;
    }

    if (host.startsWith("10.") || host.startsWith("192.168.")) return true;

    if (host.startsWith("172.")) {
      const second = Number(host.split(".")[1]);
      return Number.isInteger(second) && second >= 16 && second <= 31;
    }

    return false;
  } catch {
    return false;
  }
}
