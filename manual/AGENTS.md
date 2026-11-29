# Crimson manual agent guide

Follow the [project instructions](../AGENTS.md). This site documents Crimson's world-authoring workflow for designers. It is checked in as a complete static site under [`dist/`](dist/) and opens directly from [`dist/index.html`](dist/index.html).

## Edit and verify

- Edit `dist/index.html` for content, `dist/manual.css` for styles, and `dist/manual.js` for navigation and interaction. Keep screenshots and other static resources in `dist/assets/`. Preserve relative paths so the manual works both from disk and from a local static server.
- Describe controls using their actual editor labels and describe steps from the designer's normal entry points. Verify a workflow against the installed editor or the relevant source in [`crimson-engine/`](../crimson-engine/AGENTS.md) and [`game/`](../game/AGENTS.md). Match the labels to the applicable version when describing behavior that is still under test.
- For additions, preserve section anchors and internal references, and check navigation, search, and the new content at desktop and narrow widths. Capture examples from a disposable project when the workflow writes terrain or scene data.
- To serve the site locally when browser testing needs HTTP, run `python -m http.server 8080 --bind 127.0.0.1 --directory manual/dist` from the repository root. Use the editor's document and source links for deeper implementation context.
