# Rules for AI agents (Antigravity, Claude Code, Codex)

## Layout
- One folder per plugin: `arsonist/ crumb/ gulp/ liven/ mince/ pitch/ rust/ starling/ legacy/snap/`.
- Website repo: `dansari9/plugins-site`, live branch `site-order-3`, static files in `public/`.

## Build and test
- Native: `cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=<plugin>` then `cmake --build build --target <Plugin>_VST3` (or `<Plugin>_AU` on macOS). Tests: `./build/<plugin>/<Plugin>Tests`.
- Site: `npx serve public`, then open the localhost link.

## Workflow
- Run `git pull` before starting.
- Commit and push when done. Never force-push. Never delete branches.
- Every change goes into both the native plugin and the site port.
- Keep AU/VST3 codes, bundle IDs and parameter IDs stable.
- The site deploys automatically on push to `site-order-3`.

## Design
- No sliders. True ASCII visuals only.
- Every plugin title is exactly 18.72px (`--ptitle-size` on the site).
- No level meter or dB readout at the top. No divider under the header.
- Clicking the preset name opens a dropdown grouped by function; the prev/next stepper keeps a fixed width.
- No marketing taglines. Change only what was asked.
