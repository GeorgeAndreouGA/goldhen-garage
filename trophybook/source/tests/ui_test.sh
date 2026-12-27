#!/bin/bash
# Walks the desktop build through the book on a made-up console and checks what it leaves behind:
#   - every page draws (screenshots exist and are not empty)
#   - a want flag and a note are kept in hunt.tsv, and come back after a restart
#   - "Save this page as a picture" writes a JPEG
#   - the picture page answers on the right address with the right token and refuses everything else
#   - times are the console's local time, the newest pictures are the ones kept, names with quotes stay whole on the phone
#
#   tests/ui_test.sh [path to a fake console, default /tmp/tb-root]   (run from trophybook/source; make host first)
set -u
cd "$(dirname "$0")/.." || exit 1
BIN="$PWD/bin/trophybook-host"
ROOT="${1:-/tmp/tb-root}"
ASSETS="$PWD/assets"
OUT="$(mktemp -d)"
[ -x "$BIN" ] || { echo "build it first: make host"; exit 1; }
if [ ! -d "$ROOT/user/home" ]; then
    echo "making a fake console in $ROOT (a few minutes the first time)"
    python3 -I tools/gen_fake_console.py "$ROOT" || exit 1
fi
rm -f "$ROOT/data/trophybook/settings.ini" "$ROOT/data/trophybook/hunt.tsv"
rm -rf "$ROOT/data/trophybook/share"

fail=0
check() { if [ "$2" = "ok" ]; then echo "  ok    $1"; else echo "  FAIL  $1"; fail=1; fi; }
run() {   # run <script> [extra env...]
    local script="$1"; shift
    (cd "$OUT" && env TROPHYBOOK_ROOT="$ROOT" TROPHYBOOK_NOW=1797606000 TROPHYBOOK_ASSETS="$ASSETS" TROPHYBOOK_FAKE_NET=192.168.1.24/255.255.255.0 "$@" TROPHYBOOK_SCRIPT="$script" "$BIN" 2>&1)
}

echo "pages"
LOG=$(run "W2 @cover X W2 @contents T W2 @sorted X W2 @game 4 W2 @peek 2 2 2 W2 @dlc O 2 W2 @wants 2 W2 @notes 2 W2 @contents2")
echo "$LOG" | grep -q "script finished" && s=ok || s=no; check "script ran to its end" $s
for p in cover contents sorted game peek dlc wants notes contents2; do
    [ -s "$OUT/$p.png" ] && s=ok || s=no; check "page '$p' drawn" $s
done

echo "want flag and note"
# open the first game, put the missing platinum (first stamp) on the want list, write a note on the second stamp
run "W2 X W2 X W2 X W1 R S W2" TROPHYBOOK_FAKE_TEXT="Take the ferry at night" >/dev/null
grep -q "^NPWR20001_00	0	1	" "$ROOT/data/trophybook/hunt.tsv" && s=ok || s=no; check "want flag kept" $s
grep -q "Take the ferry at night" "$ROOT/data/trophybook/hunt.tsv" && s=ok || s=no; check "note kept" $s
# a second start reads the file back: the flagged trophy is on the want list page
run "W2 X W2 2 W3 @wants_after_restart" >/dev/null
[ -s "$OUT/wants_after_restart.png" ] && grep -q "^NPWR20001_00	0	1	" "$ROOT/data/trophybook/hunt.tsv" && s=ok || s=no; check "hunt.tsv still there after a restart" $s

echo "picture"
run "W2 X W2 P W2 X W5" >/dev/null     # menu: first entry = save this page as a picture
ls "$ROOT"/data/trophybook/share/*.jpg >/dev/null 2>&1 && s=ok || s=no; check "picture saved" $s
JPG=$(ls "$ROOT"/data/trophybook/share/*.jpg 2>/dev/null | head -1)
[ -n "$JPG" ] && [ "$(head -c 2 "$JPG" | od -An -tx1 | tr -d " \n")" = "ffd8" ] && s=ok || s=no; check "it is a JPEG" $s

echo "local time"
run "W2" TROPHYBOOK_TZ=180 >/dev/null
L=$(grep "Time zone UTC+3:00" "$ROOT/data/trophybook/log.txt" | tail -1)
[ -n "$L" ] && s=ok || s=no; check "the console's time zone is used" $s
NOWH=$(date -u -d "+3 hours" +%Y-%m-%d_%H); HOURAGO=$(date -u -d "+2 hours" +%Y-%m-%d_%H)
case "$L" in "$NOWH"*|"$HOURAGO"*) s=ok;; *) s=no;; esac; check "log lines carry local time" $s

echo "old pictures"
SH="$ROOT/data/trophybook/share"
mkdir -p "$SH"
for i in $(seq -w 1 40); do echo x > "$SH/trophybook-want-list-2000-01-01_0000$i.jpg"; done
run "W2 X W2 P W2 X W5" >/dev/null     # save the contents page: its name sorts before "want-list"
NEW=$(ls -t "$SH"/trophybook-contents-*.jpg 2>/dev/null | head -1)
[ -n "$NEW" ] && s=ok || s=no; check "the picture just saved is still there" $s
[ "$(ls "$SH" | wc -l)" = 40 ] && [ ! -e "$SH/trophybook-want-list-2000-01-01_000001.jpg" ] && [ -e "$SH/trophybook-want-list-2000-01-01_000040.jpg" ] && s=ok || s=no
check "forty are kept and the oldest went" $s
QUOTED="trophybook-Assassin's-Creed-2099-01-01_000000.jpg"
[ -n "$NEW" ] && cp "$NEW" "$SH/$QUOTED"

echo "picture page"
( run "W2 X W2 P W3 D X W200 O W3" > "$OUT/serve.log" ) &
sleep 3
URL=$(grep -o "picture page: http[^ ]*" "$ROOT/data/trophybook/log.txt" | tail -1 | sed 's/picture page: //')
PORT=$(echo "$URL" | sed -E 's#.*:([0-9]+)/.*#\1#'); TOK=$(echo "$URL" | sed -E 's#.*/([0-9]+)/$#\1#')
code() { curl -s -m 5 -o "$OUT/body" -w "%{http_code}" "$@"; }
[ "$(code "http://127.0.0.1:$PORT/$TOK/")" = 200 ] && s=ok || s=no; check "page with the right token: 200" $s
python3 -I - "$OUT/body" "$QUOTED" <<'PY' && s=ok || s=no
import sys
from html.parser import HTMLParser
names = []
class P(HTMLParser):
    def handle_starttag(self, tag, attrs):
        d = dict(attrs)
        if "download" in d: names.append(d["download"])
P().feed(open(sys.argv[1], encoding="utf-8").read())
sys.exit(0 if sys.argv[2] in names else 1)
PY
check "a name with a quote in it stays whole on the phone" $s
[ "$(code "http://127.0.0.1:$PORT/$TOK/p/0.jpg")" = 200 ] && [ "$(head -c 2 "$OUT/body" | od -An -tx1 | tr -d " \n")" = "ffd8" ] && s=ok || s=no; check "first picture comes back as a JPEG" $s
[ "$(code "http://127.0.0.1:$PORT/000000/")" = 404 ] && s=ok || s=no; check "wrong token: 404" $s
[ "$(code "http://127.0.0.1:$PORT/$TOK/p/99.jpg")" = 404 ] && s=ok || s=no; check "no such picture: 404" $s
[ "$(code --path-as-is "http://127.0.0.1:$PORT/$TOK/p/../../x.jpg")" = 404 ] && s=ok || s=no; check "path tricks: 404" $s
[ "$(code -X POST "http://127.0.0.1:$PORT/$TOK/")" = 405 ] && s=ok || s=no; check "POST: 405" $s
wait
grep -q "picture page closed" "$ROOT/data/trophybook/log.txt" && s=ok || s=no; check "page shut when the card closed" $s
[ "$(curl -s -m 2 -o /dev/null -w "%{http_code}" "http://127.0.0.1:$PORT/$TOK/")" = 000 ] && s=ok || s=no; check "nothing listens afterwards" $s

echo
[ $fail = 0 ] && echo "all good (screenshots in $OUT)" || echo "SOMETHING FAILED (screenshots in $OUT)"
exit $fail
