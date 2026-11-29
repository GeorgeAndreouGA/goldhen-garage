#!/usr/bin/env bash
# Creates a GitHub release for each line of .github/releases.tsv that doesn't have one yet.
# Run by .github/workflows/release.yml; needs GH_TOKEN with contents: write.
set -euo pipefail

manifest=.github/releases.tsv
repo_url="${GITHUB_SERVER_URL:-https://github.com}/${GITHUB_REPOSITORY:-${GH_REPO:-}}"
ref="${GITHUB_SHA:-main}"
made=0
skipped=0
removed=0

# .github/releases-removed.txt lists tags of apps taken out of this repo, one per line.
# Their release (with its files) and their tag are deleted. Already-gone ones are skipped.
if [[ -f .github/releases-removed.txt ]]; then
  while read -r gone _; do
    [[ -z "${gone// }" || "$gone" == \#* ]] && continue
    if gh release view "$gone" >/dev/null 2>&1; then
      gh release delete "$gone" --cleanup-tag -y
      echo "gone  $gone (release and tag deleted)"
      removed=$((removed + 1))
    elif git ls-remote --exit-code --tags origin "refs/tags/$gone" >/dev/null 2>&1; then
      git push origin ":refs/tags/$gone"
      echo "gone  $gone (tag deleted)"
      removed=$((removed + 1))
    fi
  done < .github/releases-removed.txt
fi

while IFS=$'\t' read -r tag name folder files summary extra; do
  [[ -z "${tag// }" || "$tag" == \#* ]] && continue

  if gh release view "$tag" >/dev/null 2>&1; then
    # A file in .github/release-notes/<tag>.md replaces that release's title and notes on every run.
    if [[ -f ".github/release-notes/$tag.md" ]]; then
      gh release edit "$tag" --title "$name" --notes-file ".github/release-notes/$tag.md"
      # .github/release-notes/<tag>.remove lists files to take off that release, one per line.
      if [[ -f ".github/release-notes/$tag.remove" ]]; then
        while read -r gone; do
          [[ -n "$gone" ]] && { gh release delete-asset "$tag" "$gone" -y 2>/dev/null && echo "      removed $gone" || true; }
        done < ".github/release-notes/$tag.remove"
      fi
      echo "notes $tag (updated from .github/release-notes/$tag.md)"
      continue
    fi
    echo "skip  $tag (already released)"
    skipped=$((skipped + 1))
    continue
  fi
  # A tag with no release means its release was deleted on purpose: don't make it again.
  if git ls-remote --exit-code --tags origin "refs/tags/$tag" >/dev/null 2>&1; then
    echo "skip  $tag (release was deleted, tag kept)"
    skipped=$((skipped + 1))
    continue
  fi
  # The files column can list several files, separated by spaces; the first is the PKG.
  # "-" means no files: the PKG is hosted elsewhere (the notes file says where).
  if [[ "$files" == "-" ]]; then names=(); else read -ra names <<< "$files"; fi
  pkg="${names[0]:-}"
  assets=()
  for f in "${names[@]}"; do
    if [[ ! -f "$folder/$f" ]]; then
      echo "error: $folder/$f not found for $tag" >&2
      exit 1
    fi
    assets+=("$folder/$f")
  done

  notes=$(mktemp)
  if [[ -f ".github/release-notes/$tag.md" ]]; then cp ".github/release-notes/$tag.md" "$notes"; else {
    echo "$summary"
    echo
    if [[ -n "${extra:-}" ]]; then echo "$extra"; echo; fi
    echo "**Install:** copy \`$pkg\` to a USB stick (exFAT or FAT32), or send it to \`/data/pkg/\` with GoldHEN's FTP server (port 2121). Then, with GoldHEN running, open **Settings › Debug Settings › Game › Package Installer** and install it."
    echo
    echo "Controls, settings and what's still untested: [$folder/README.md]($repo_url/blob/$ref/$folder/README.md). Source: [$folder/source]($repo_url/tree/$ref/$folder/source)."
    echo
    echo "_Not yet tested on a real console._"
  } > "$notes"; fi

  gh release create "$tag" "${assets[@]}" --title "$name" --notes-file "$notes" --target "$ref" --latest=false
  echo "made  $tag"
  made=$((made + 1))
done < "$manifest"

echo "Done: $made made, $skipped already released, $removed removed."
if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
  echo "Publish releases: $made made, $skipped already released, $removed removed." >> "$GITHUB_STEP_SUMMARY"
fi
