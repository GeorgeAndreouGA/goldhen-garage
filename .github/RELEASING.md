# Making a release

Releases are made by the **Publish releases** workflow (`.github/workflows/release.yml`): open the **Actions** tab, pick **Publish releases**, then **Run workflow**.

- It makes one release per app version listed in [`releases.tsv`](releases.tsv), with that app's PKG attached, and skips versions that already have one. For a new version, add a line with a new tag to that file, then run the workflow again.
- `release-notes/<tag>.md` replaces an existing release's notes, and `release-notes/<tag>.remove` lists assets to take off it.
- [`releases-removed.txt`](releases-removed.txt) lists tags whose release and tag the workflow deletes.

Only the newest version of each app is kept: when a new one ships, the old release and tag go in `releases-removed.txt`.
