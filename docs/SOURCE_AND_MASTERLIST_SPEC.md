# Blacksmith Masterlist & Valid Source Specification

Blacksmith uses two lightweight JSON manifests so the **Blacksmith** desktop app (`frumplethrall/Blacksmith`) can discover, verify, and update the app, **Blacksmith Forge** Metal 4 runtime (`frumplethrall/Blacksmith.forge`), **Blacksmith SDK** (`frumplethrall/Blacksmith.sdk`), Patrons, Shelves, and Scene Casts directly from GitHub Releases into **`~/Library/Application Support/Blacksmith/`**—without hitting GitHub's unauthenticated REST API rate limits and without pre-bundling plugins inside `Blacksmith.app`.

---

## 1. How Discovery & Updates Work

```mermaid
flowchart LR
    ML["masterlist.json\n(frumplethrall/Blacksmith)"]
    SRC["Release blacksmith-source.json\n(Version · ABI Gen · SHA-256 · Bytes)"]
    CHK{"Compare Local\nvs. Release"}
    UI["Yellow '!' Tab Badge\n+ 1-Click Update"]
    INST["Verify SHA-256 + Codesign\n-> ~/Library/Application Support/Blacksmith/"]

    ML -->|"First Launch or Refresh"| SRC
    SRC --> CHK
    CHK -->|"Newer & ABI Compatible"| UI
    UI -->|"User Clicks Install / Update"| INST
```

1. **Masterlist (`masterlist.json`):** Hosted in the primary `frumplethrall/Blacksmith` repository (`https://raw.githubusercontent.com/frumplethrall/Blacksmith/main/masterlist.json`). It lists every known-good official repository for the Blacksmith app, Blacksmith Forge runtime, standalone Blacksmith SDK, all 11 official Patrons, declarative Shelves, Scene Casts, and on-demand external prerequisites (Wine 11.23 and NotProton).
2. **Valid Source Marker (`blacksmith-source.json`):** Placed at the root of **every** valid Blacksmith repository (official or third-party) *and* uploaded alongside the compiled release artifacts on every GitHub Release with live SHA-256 checksums and exact byte lengths.
3. **Update Checks & Alerts:** On first launch or when clicking **Refresh**, Blacksmith fetches `masterlist.json` and each source's `releases/latest/download/blacksmith-source.json`, compares 4-part `M.A.F.P` versions against what is installed inside `~/Library/Application Support/Blacksmith/`, lights up a yellow `!` badge on any tab that has an update waiting, and verifies SHA-256, ABI compatibility (`abi_gen` / `min_sdk_version`), and Apple code signatures before installing with one click.

---

## 2. Official `frumplethrall` Repositories (15 Repos)

| Component | GitHub Repository | Source `kind` | Release Artifacts |
| :--- | :--- | :--- | :--- |
| **Blacksmith Desktop App & Masterlist** | `frumplethrall/Blacksmith` | `app` | `Blacksmith-thin-macOS-arm64.dmg` |
| **Blacksmith Forge (Runtime & Core Payload)** | `frumplethrall/Blacksmith.forge` | `core` | `Blacksmith-Runtime-<ver>.zip`, `Blacksmith-Forge-SDK-Payload-<ver>.tar.gz`, `vol.bsmith` |
| **Blacksmith SDK (Headers, Tools, Docs, Examples)** | `frumplethrall/Blacksmith.sdk` | `sdk` | `Blacksmith-SDK-<ver>.tar.gz` |
| **Declarative Shelves** | `frumplethrall/Blacksmith.shelves` | `shelf_catalog` | `shelf_mono.zip`, `shelf_steam.zip` |
| **Patrons (11 repos)** | `frumplethrall/Blacksmith.<name>.patron` | `patron` | `<name>.patron.zip` |

---

## 3. Making Any Repo a Valid Blacksmith Source (`blacksmith-source.json`)

Any third-party Patron or Shelf author can make their GitHub repository automatically recognizable and installable by Blacksmith by placing a `blacksmith-source.json` file at their repository root and attaching a SHA-256-stamped copy to every GitHub Release:

```json
{
  "schema": "blacksmith.source.v1",
  "kind": "patron",
  "id": "my_patron",
  "name": "My Custom Patron",
  "description": "Plain-English description shown inside Blacksmith.",
  "owner": "your-github-handle",
  "repo": "your-github-handle/Blacksmith.my_patron.patron",
  "version": "0.1.0.0",
  "abi_gen": 4,
  "min_sdk_version": "0.4.0.0",
  "provides": ["feature.my_patron"],
  "requires": [],
  "assets": [
    {
      "role": "patron",
      "filename": "my_patron.patron.zip",
      "url": "https://github.com/your-github-handle/Blacksmith.my_patron.patron/releases/latest/download/my_patron.patron.zip",
      "sha256": "",
      "bytes": 0
    }
  ]
}
```

### Supported `kind` Values
- `app`: Blacksmith desktop app (`frumplethrall/Blacksmith`).
- `core`: Blacksmith Forge Metal 4 runtime, Core SDK payload, and Scene Casts (`frumplethrall/Blacksmith.forge`).
- `sdk`: Standalone C23/C++20 Blacksmith SDK (`frumplethrall/Blacksmith.sdk`).
- `patron`: Single `.patron` (`MH_BUNDLE`) plugin repository.
- `shelf`: Single declarative Shelf repository containing `shelf.conf`.
- `shelf_catalog`: Multi-Shelf repository (such as `frumplethrall/Blacksmith.shelves`) with an `items[]` array where each entry declares its `id`, `shelf_kind`, `version`, and `assets[]`.

---

## 4. Validating & Stamping Releases Locally or in CI (`bs-source-audit`)

`Blacksmith.sdk` ships **`bin/bs-source-audit`** (`BS_SDK_SOURCE_AUDIT` in `blacksmith-sdk.mk`, sourced from `Blacksmith.forge/scripts/audit_masterlist.py`) so every repository validates and stamps releases with one shared tool:

```sh
# Validate Blacksmith Forge's core source manifest against abi/bs_abi_version.h
bs-source-audit --check-source blacksmith-source.json --version-header abi/bs_abi_version.h

# Validate Blacksmith SDK's manifest against the staged SDK header
bs-source-audit --check-source blacksmith-source.json --version-header build/sdk/include/bs_abi_version.h

# Validate Blacksmith's Masterlist and app manifest
bs-source-audit --masterlist masterlist.json --source blacksmith-source.json \
  --version-header "$HOME/Library/Application Support/Blacksmith/SDK/include/bs_abi_version.h" \
  --expected-app-ver 0.1.6.0

# Validate a Patron repo's blacksmith-source.json against its built manifest.conf
bs-source-audit --check-source blacksmith-source.json \
  --patron-manifest build/vk.patron/Contents/Resources/manifest.conf

# Stamp live SHA-256, byte count, and exact tag URLs for a GitHub Release
bs-source-audit --stamp-release \
  --source blacksmith-source.json \
  --out build/release/blacksmith-source.json \
  --tag v0.2.0.0 \
  --asset patron=build/release/vk.patron.zip
```
