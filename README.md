# AI Level Generator (Geode mod for Geometry Dash)

Generates a level layout from a text description using Claude and opens it in the editor.

## How it works
1. Open **Creator → My Levels** — there is an **AI** button on the right.
2. Describe the level ("easy level with staircases and double spikes").
3. The mod sends the prompt to the Anthropic API, converts the returned layout
   into a GD level string and opens the new level in the editor.

## Setup
1. Install the [Geode SDK and CLI](https://docs.geode-sdk.org/getting-started/).
2. Edit `mod.json`: change `id` and `developer`.
3. Build:
   ```
   geode build
   ```
4. Put the `.geode` file into your Geometry Dash `geode/mods` folder.
5. In the mod settings, paste your Anthropic API key (console.anthropic.com).

## Notes
- Each generation costs API tokens (billed to your key).
- The key is stored locally in the mod settings. Never commit it.
- The model only uses a safe set of objects (blocks, spikes, pads, orbs), cube mode.
  To allow more, edit `ALLOWED_IDS` and the prompt in `src/main.cpp`.
- Generated levels are starting points: playtest and fix them in the editor.

## CI
`.github/workflows/build.yml` builds for Windows, macOS and Android and uploads a combined `.geode`.
It uses Node 24-compatible actions (`actions/checkout@v6`, `actions/upload-artifact@v6`).
