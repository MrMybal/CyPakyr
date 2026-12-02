# Building the CyPakyr manual

Use Node.js 22 or later. The official CyDoc package is pinned to **0.2.0** in
`vendor/cydoc-0.2.0.tgz`; it was packed from the official project's built checkout.
Its source revision and SHA-256 are recorded in `vendor/provenance.json`.
CyDoc 0.2.0 is not distributed through the npm registry under this workflow.

```sh
cd .CyDocBuild
npm ci
npm run build
npm run check
```

Both commands regenerate `../Documentation/`. Edit `manual/en/` first, increment
the page's `revision`, then translate `manual/fr/` and update `sourceRevision`.
Keep IDs, explicit anchors and parents identical. Full English and French editions
are required by the generator. `assets/` exists even though this manual uses no
optional media modules. No source browser or implementation bodies are exported.

Open `../Documentation/Documentation.html` directly, then check navigation,
search, contextual links, both languages and a narrow window. Distribute the
entire `Documentation/` directory, including notices. Node/npm are only needed
for generation; the C++ library and the exported reader do not invoke them.

Keep local audit output in the ignored `internal/` or root `build/` directory.
Do not put audit reports or documentation maintenance pages in the human manual.
