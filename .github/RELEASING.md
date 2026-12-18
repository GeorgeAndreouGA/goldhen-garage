# Making a release

Releases are made by the **Publish releases** workflow (`.github/workflows/release.yml`): open the **Actions** tab, pick **Publish releases**, then **Run workflow**.

- It makes one release per app version listed in [`releases.tsv`](releases.tsv), with that app's PKG attached, and skips versions that already have one. For a new version, add a line with a new tag to that file, then run the workflow again.
- `release-notes/<tag>.md` replaces an existing release's notes, and `release-notes/<tag>.remove` lists assets to take off it.
- [`releases-removed.txt`](releases-removed.txt) lists tags whose release and tag the workflow deletes.

Only the newest version of each app is kept: when a new one ships, the old release and tag go in `releases-removed.txt`.

## Handset's phone apps

The Handset release also carries `Handset-<version>.apk` (built locally with `./gradlew assembleRelease` in `handset/app/android`, committed next to the PKG, and listed in the files column of `releases.tsv`) and `Handset-<version>.ipa`. The IPA is unsigned and is built on a Mac runner, so it is not in git: after **Publish releases** has made the release, open **Actions > Handset apps > Run workflow** and give the release tag (for example `handset-v1.04`); the workflow builds the IPA and attaches it to that release. Bump the version in `handset/source/Makefile`, `common.h`, `handset/app/android/app/build.gradle` and `handset/app/ios/project.yml` together.
