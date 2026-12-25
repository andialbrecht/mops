// Builds the documentation: Markdown in, HTML out, plus a PDF of the whole thing when
// Chrome is around. No framework -- the site is a handful of pages and stays readable
// as plain files.

import {
  copyFileSync,
  existsSync,
  mkdirSync,
  readdirSync,
  readFileSync,
  rmSync,
  writeFileSync,
} from "node:fs";
import { execFileSync } from "node:child_process";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

import hljs from "highlight.js";
import { Marked } from "marked";

const here = dirname(fileURLToPath(import.meta.url));
const contentDir = join(here, "content");
const outDir = join(here, "dist");

const site = {
  name: "mops",
  tagline: "A Workbench for MIDI Pipelines",
};

//==============================================================================
// Markdown

const escapeHtml = (text) =>
  text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");

const stripTags = (html) =>
  html
    .replace(/<[^>]+>/g, " ")
    .replace(/&amp;/g, "&")
    .replace(/&lt;/g, "<")
    .replace(/&gt;/g, ">")
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'")
    .replace(/\s+/g, " ")
    .trim();

const slugify = (text) =>
  text
    .toLowerCase()
    .replace(/<[^>]+>/g, "")
    .replace(/[^\w\s-]/g, "")
    .trim()
    .replace(/\s+/g, "-");

/** GitHub-style alerts: > [!NOTE] and friends. */
const calloutLabels = {
  NOTE: "Note",
  TIP: "Tip",
  IMPORTANT: "Important",
  WARNING: "Warning",
  CAUTION: "Caution",
};

function createMarked(headings) {
  const marked = new Marked({ gfm: true });

  marked.use({
    renderer: {
      heading({ tokens, depth }) {
        let text = this.parser.parseInline(tokens);

        // Trailing {.class key="value"} decorates the heading, pandoc style.
        let attributes = "";
        const match = text.match(/\s*\{([^}]+)\}\s*$/);

        if (match) {
          text = text.slice(0, match.index);
          const classes = [...match[1].matchAll(/\.([\w-]+)/g)].map((m) => m[1]);

          // Inline parsing has already turned the quotes into entities.
          const pairs = [...match[1].matchAll(/([\w-]+)=(?:"|&quot;)(.*?)(?:"|&quot;)/g)];

          if (classes.length > 0) attributes += ` class="${classes.join(" ")}"`;
          for (const [, key, value] of pairs) attributes += ` ${key}="${value}"`;
        }

        const id = slugify(text);

        if (depth === 2) headings.push({ id, text });

        return `<h${depth} id="${id}"${attributes}>${text}</h${depth}>\n`;
      },

      code({ text, lang }) {
        const language = lang?.split(/\s/)[0] ?? "";
        const body =
          language && hljs.getLanguage(language)
            ? hljs.highlight(text, { language }).value
            : escapeHtml(text);

        return `<pre class="code"><code class="hljs">${body}</code></pre>\n`;
      },

      blockquote({ tokens }) {
        const body = this.parser.parse(tokens);
        const match = body.match(/^\s*<p>\s*\[!(\w+)\]\s*(?:<br\s*\/?>)?\s*/i);

        if (!match) return `<blockquote>${body}</blockquote>\n`;

        const kind = match[1].toUpperCase();
        const label = calloutLabels[kind] ?? kind;
        const rest = body.slice(0, match.index) + body.slice(match.index + match[0].length);

        return `<aside class="callout callout--${kind.toLowerCase()}">
  <p class="callout__label">${label}</p>
  <p>${rest}
</aside>\n`;
      },

      table(token) {
        // Wrapped so wide tables scroll instead of pushing the page sideways.
        const header = token.header
          .map((cell) => `<th>${this.parser.parseInline(cell.tokens)}</th>`)
          .join("");

        const rows = token.rows
          .map(
            (row) =>
              `<tr>${row
                .map((cell) => `<td>${this.parser.parseInline(cell.tokens)}</td>`)
                .join("")}</tr>`,
          )
          .join("\n");

        return `<div class="tableWrap"><table>
<thead><tr>${header}</tr></thead>
<tbody>${rows}</tbody>
</table></div>\n`;
      },
    },
  });

  return marked;
}

//==============================================================================
// Pages & search index

function parseFrontmatter(source) {
  const match = source.match(/^---\n([\s\S]*?)\n---\n/);

  if (!match) return { meta: {}, body: source };

  const meta = {};

  for (const line of match[1].split("\n")) {
    const separator = line.indexOf(":");
    if (separator < 0) continue;
    meta[line.slice(0, separator).trim()] = line.slice(separator + 1).trim();
  }

  return { meta, body: source.slice(match[0].length) };
}

/** Splits rendered page HTML by h2/h3 headings so sidebar search can jump straight to a section or Lua symbol. */
function indexPage(page) {
  const parts = page.html.split(/(?=<h[23]\s+id=")/);
  const entries = [];

  for (const part of parts) {
    const heading = part.match(/^<h([23])\s+id="([^"]+)"[^>]*>([\s\S]*?)<\/h\1>/);
    const id = heading ? heading[2] : "";
    if (id === "quick-index") continue;

    const title = heading ? stripTags(heading[3]) : page.title;
    const rest = heading ? part.slice(heading[0].length) : part;

    // Inline code tokens (API symbols, shortcuts, node IDs) rank higher than body words.
    const symbols = new Set();
    for (const m of rest.matchAll(/<code>([\s\S]*?)<\/code>/g)) {
      const token = stripTags(m[1]).toLowerCase();
      if (!token || token.length > 40) continue;
      symbols.add(token);
      // Also index bare identifier before "(..." so `TextArea(label)` matches `textarea` directly.
      const bare = token.replace(/\(.*$/, "");
      if (bare && bare !== token) symbols.add(bare);
    }

    const bodyText = stripTags(rest.replace(/<pre[\s\S]*?<\/pre>/g, " "))
      .toLowerCase();

    entries.push({
      p: page.nav,
      t: title,
      u: id ? `${page.file}#${id}` : page.file,
      s: [...symbols],
      b: bodyText,
    });
  }

  return entries;
}

function loadPages() {
  return readdirSync(contentDir)
    .filter((name) => name.endsWith(".md"))
    .map((name) => {
      const slug = name.replace(/\.md$/, "");
      const { meta, body } = parseFrontmatter(readFileSync(join(contentDir, name), "utf8"));
      const headings = [];
      const html = createMarked(headings).parse(body);

      return {
        slug,
        file: `${slug}.html`,
        title: meta.title ?? slug,
        nav: meta.nav ?? meta.title ?? slug,
        group: meta.group ?? "",
        summary: meta.summary ?? "",
        order: Number(meta.order ?? (slug === "index" ? 0 : 50)),
        headings,
        html,
      };
    })
    .sort((a, b) => a.order - b.order || a.slug.localeCompare(b.slug));
}

/** The rail is grouped, in the order the groups first appear once the pages are
    sorted -- so `order` alone decides both which group comes first and what is in it. */
function groupPages(pages) {
  const groups = [];

  for (const page of pages) {
    let group = groups.find((entry) => entry.name === page.group);

    if (group === undefined) groups.push((group = { name: page.group, pages: [] }));

    group.pages.push(page);
  }

  return groups;
}

//==============================================================================
// Templates

const layout = ({ page, pages, body }) => `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${page.title} · ${site.name}</title>
${page.summary ? `<meta name="description" content="${page.summary}">` : ""}
<link rel="stylesheet" href="style.css">
<script src="search.js" defer></script>
</head>
<body>
<a class="skip" href="#content">Skip to content</a>

<div class="shell">
  <nav class="rail" aria-label="Documentation">
    <a class="brand" href="index.html">
      <span class="brand__mark" aria-hidden="true"></span>
      <span class="brand__name">${site.name}</span>
      <span class="brand__tag">${site.tagline}</span>
    </a>

    <search class="rail__search">
      <input
        class="rail__input"
        type="search"
        placeholder="Search docs…  /"
        aria-label="Search documentation"
        autocomplete="off"
        spellcheck="false"
      >
      <ul class="rail__results" role="list" hidden></ul>
    </search>

    <div class="rail__nav">
    ${groupPages(pages)
      .map(
        (group) =>
          `${group.name ? `<p class="rail__label rail__group">${group.name}</p>` : ""}
    <ul class="rail__pages">
      ${group.pages
        .map(
          (entry) =>
            `<li><a href="${entry.file}"${
              entry.slug === page.slug ? ' aria-current="page"' : ""
            }>${entry.nav}</a></li>`,
        )
        .join("\n      ")}
    </ul>`,
      )
      .join("\n    ")}

    ${
      page.headings.length > 0
        ? `<p class="rail__label">On this page</p>
    <ul class="rail__toc">
      ${page.headings
        .map((heading) => `<li><a href="#${heading.id}">${heading.text}</a></li>`)
        .join("\n      ")}
    </ul>`
        : ""
    }
    </div>
  </nav>

  <main class="page" id="content">
    <article class="prose">
${body}
    </article>
  </main>
</div>
</body>
</html>
`;

/** Lightweight client-side search bundled with its index so it works over both https:// and file://. */
const searchScript = (index) => `(() => {
  const INDEX = ${JSON.stringify(index)};
  const input = document.querySelector(".rail__input");
  const list = document.querySelector(".rail__results");
  const nav = document.querySelector(".rail__nav");
  if (!input || !list || !nav) return;

  let active = -1;
  let links = [];

  function score(entry, terms) {
    const title = entry.t.toLowerCase();
    const page = entry.p.toLowerCase();
    const refBoost = entry.p === "Script API" || entry.p === "Nodes" ? 2 : 0;
    let total = 0;

    for (const term of terms) {
      if (title === term) total += 40;
      else if (title.startsWith(term)) total += 24;
      else if (title.includes(term)) total += 16;
      else if (entry.s.includes(term)) total += 14 + refBoost;
      else if (entry.s.some((sym) => sym.includes(term))) total += 10 + refBoost;
      else if (page.includes(term)) total += 6;
      else if (entry.b.includes(term)) total += 3;
      else return 0;
    }

    return total;
  }

  function highlight(index) {
    active = index;
    links.forEach((a, i) => a.setAttribute("aria-selected", i === active ? "true" : "false"));
  }

  function render(query) {
    const q = query.trim().toLowerCase();
    list.textContent = "";
    links = [];
    active = -1;

    if (!q) {
      list.hidden = true;
      nav.hidden = false;
      return;
    }

    const terms = q.split(/\\s+/).filter(Boolean);
    const hits = INDEX
      .map((entry) => ({ entry, score: score(entry, terms) }))
      .filter((x) => x.score > 0)
      .sort((a, b) => b.score - a.score)
      .slice(0, 12);

    nav.hidden = true;
    list.hidden = false;

    if (hits.length === 0) {
      const empty = document.createElement("li");
      empty.className = "rail__empty";
      empty.textContent = "No matches";
      list.appendChild(empty);
      return;
    }

    for (const { entry } of hits) {
      const li = document.createElement("li");
      const a = document.createElement("a");
      a.href = entry.u;

      const title = document.createElement("span");
      title.className = "rail__hitTitle";
      title.textContent = entry.t;

      const meta = document.createElement("span");
      meta.className = "rail__hitPage";
      meta.textContent = entry.p;

      a.append(title, meta);
      li.appendChild(a);
      list.appendChild(li);
      links.push(a);
    }

    highlight(0);
  }

  input.addEventListener("input", () => render(input.value));

  input.addEventListener("keydown", (event) => {
    if (event.key === "Escape") {
      input.value = "";
      render("");
      input.blur();
    } else if (event.key === "ArrowDown" && links.length > 0) {
      event.preventDefault();
      highlight((active + 1) % links.length);
    } else if (event.key === "ArrowUp" && links.length > 0) {
      event.preventDefault();
      highlight((active - 1 + links.length) % links.length);
    } else if (event.key === "Enter" && active >= 0 && links[active]) {
      event.preventDefault();
      window.location.href = links[active].href;
    }
  });

  document.addEventListener("keydown", (event) => {
    if (event.key !== "/" || event.ctrlKey || event.metaKey || event.altKey) return;
    const tag = document.activeElement?.tagName;
    if (tag === "INPUT" || tag === "TEXTAREA") return;
    event.preventDefault();
    input.focus();
    input.select();
  });
})();
`;

/** One long document for printing: every page in order, no navigation. */
const printLayout = (pages) => `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>${site.name} — ${site.tagline}</title>
<link rel="stylesheet" href="style.css">
</head>
<body class="printDoc">
<header class="printCover">
  <p class="printCover__mark"></p>
  <h1>${site.name}</h1>
  <p class="printCover__tag">${site.tagline}</p>
</header>
${pages.map((page) => `<article class="prose printSection">\n${page.html}\n</article>`).join("\n")}
</body>
</html>
`;

//==============================================================================
// Build

function findChrome() {
  const candidates = [
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    "/Applications/Chromium.app/Contents/MacOS/Chromium",
    "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
    "/usr/bin/google-chrome",
    "/usr/bin/chromium",
  ];

  return candidates.find((path) => existsSync(path));
}

function buildPdf(chrome) {
  const source = join(outDir, "print.html");
  const target = join(outDir, "mops-docs.pdf");

  execFileSync(
    chrome,
    [
      "--headless",
      "--disable-gpu",
      "--no-sandbox",
      "--no-pdf-header-footer",
      `--print-to-pdf=${target}`,
      `file://${source}`,
    ],
    { stdio: "ignore", timeout: 90_000 },
  );

  return target;
}

//==============================================================================
rmSync(outDir, { recursive: true, force: true });
mkdirSync(outDir, { recursive: true });

const pages = loadPages();
const searchIndex = pages.flatMap(indexPage);

for (const page of pages) {
  writeFileSync(join(outDir, page.file), layout({ page, pages, body: page.html }));
  console.log(`  ${page.file.padEnd(20)} ${page.title}`);
}

writeFileSync(join(outDir, "print.html"), printLayout(pages));
writeFileSync(join(outDir, "style.css"), readFileSync(join(here, "style.css"), "utf8"));
writeFileSync(join(outDir, "search.js"), searchScript(searchIndex));

const screenshot = join(here, "screenshot.png");
if (existsSync(screenshot)) {
  copyFileSync(screenshot, join(outDir, "screenshot.png"));
  console.log(`  ${"screenshot.png".padEnd(20)} UI screenshot`);
}

console.log(`  ${"search.js".padEnd(20)} ${searchIndex.length} indexed sections`);

const chrome = findChrome();

if (chrome) {
  try {
    const pdf = buildPdf(chrome);
    console.log(`  ${"mops-docs.pdf".padEnd(20)} the whole thing, printable`);
    if (!existsSync(pdf)) throw new Error("no file produced");
  } catch (error) {
    console.warn(`  PDF skipped: ${error.message}`);
  }
} else {
  console.log("  PDF skipped: no Chrome found. The HTML prints cleanly from any browser.");
}

console.log(`\nDocs written to docs/dist/`);
