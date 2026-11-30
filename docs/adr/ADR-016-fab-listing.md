# ADR-016: A free Fab listing beside GitHub

**Date:** 2026-11-30
**Status:** Proposed. The owner set up the Fab seller account on 2026-11-30. Points 2 to 5 are
the owner's to confirm before the first submission; points 6 to 9 are made in the repository
ahead of it, since they change nothing a user has.
**Deciders:** The owner

## Context
ADR-011 made Rosc free and open source on GitHub and left a Fab listing until the owner wanted
one. The owner now wants one, so that the people Rosc is for find it where Unreal users look for
plugins: in Fab and the Epic Games Launcher. GitHub stays the source and the place for issues.

What Fab asks of a code plugin, from its publishing pages and Technical Requirements (read
2026-11-30):
- One zip per engine version, from a download link that needs no sign-in or password. The zip
  holds one plugin folder, with the `.uplugin`, `Source`, `Content` and `Config` in it. Fab
  builds the plugin itself against each engine version the listing names, and sends a failed
  build back to draft with its log.
- The zip holds no build output (`Binaries`, `Intermediate`, `Saved`) and no `.exe` or `.msi`.
  Folders beyond `Config`, `Content`, `Resources` and `Source` are listed in
  `Config/FilterPlugin.ini`.
- File and folder names are English letters, digits and underscores; paths are 170 characters
  or fewer.
- The `.uplugin` names its `EngineVersion`, a `PlatformAllowList` on every module, and a
  `FabURL` holding the product's id, which exists only once the listing has been made.
- Every source file carries a copyright notice. The listing states the engine plugins it depends
  on and which of them are Beta, declares third-party software, says whether generative AI was
  used to make it, and names a support contact that is watched.
- Fab offers its own Standard licence, free or paid, or CC-BY. Apache-2.0 is not one of the
  choices.

## Decision
1. **A free listing of the plugin on Fab, sold by Fiavaion.** The product on Fab is the plugin
   folder that the GitHub release ships, at the same version. RoscCam is not part of it; the
   listing points to the GitHub releases page for the app.
2. **Licence.** The GitHub repository stays Apache-2.0 (ADR-011). The Fab copy is listed free
   under Fab's Standard licence. Every commit is the owner's, so the owner can offer the same code
   under both. The zip still carries `LICENSE`, `THIRD_PARTY_NOTICES.md` and the notice at the head
   of each source file, so a Fab user has the Apache grant as well; Fab support is asked to confirm
   this before the first submission. CC-BY was the other choice; it asks for credit in every
   project that uses Rosc, which Apache-2.0 does not.
3. **AI disclosure.** The listing says generative AI was used: Rosc's code was written with an AI
   assistant. Its description says the AI tab is optional, off until the user turns it on, and
   that no model ships in the plugin.
4. **The name.** Before the first submission the owner searches "Rosc" in the WIPO Global Brand
   Database, EUIPO eSearch and the USPTO's search (the check ADR-010 left for a listing). No Fab
   listing used the name on 2026-11-30.
5. **Platforms.** The first listing is for Windows (Win64) on Unreal Engine 5.8. Mac follows in an
   update once the Mac build is released (ADR-015). The `.uplugin` keeps Mac in its modules'
   `PlatformAllowList`; whether Fab then builds for Mac is asked of Fab support.
6. **The Fab zip** is made by `tools/package.ps1` on Windows, from the same `BuildPlugin` output
   that passed the install check, with the libraries taken out:
   `Rosc-<version>-UE<major.minor>-Fab.zip`, holding one folder `Rosc/`. The script fails if a
   file in it breaks Fab's rules for names, path length or file types. The zip is uploaded as an
   asset of the GitHub release, which gives Fab its sign-in-free link.
7. **Packaging list.** `Config/FilterPlugin.ini` lists `/Shaders/...` beside the docs, licence and
   notices, and the user guide's pictures are named with underscores.
8. **FabURL.** After the first upload gives the product its id, `Rosc.uplugin` gets
   `"FabURL": "com.epicgames.launcher://ue/Fab/product/<id>"` and loses its empty
   `MarketplaceURL`, and the next release goes up with it.
9. **Support** is the GitHub issues page, already the plugin's `SupportURL`.

## Consequences
- Each release goes to two places: the GitHub release (the ready-built download, the app and the
  Fab zip) and a new zip on the Fab listing's project version. A new engine version is a new
  project version on Fab.
- Fab only builds for its three latest engine versions, and a listing must always support one of
  them, so Rosc moves to new engine versions while the listing is up.
- Fab's review, and any build it fails, can hold a release back on Fab while GitHub has it.
- Users who take Rosc from Fab report problems on GitHub, the same as everyone else.

## Alternatives considered
1. Stay on GitHub only. No forms and no review, but Rosc stays out of sight of most Unreal users,
   who look for plugins in Fab.
2. itch.io or Gumroad as well as GitHub. Little paperwork for a free product, but few Unreal users
   look for plugins there.
3. Upload the ready-built plugin to Fab. Rejected: Fab builds code plugins itself and asks for the
   source.
