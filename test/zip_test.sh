# Unpacks the zip over a stand-in game folder; the real game is only read.
R="C:/Program Files (x86)/Steam/steamapps/common/BioShock Remastered/ContentBaked/pc/FlashMovies/pausePC.swf"
[ "$(stat -c %s "$R")" -gt "$(stat -c %s "$R.bscoop-original")" ] || { echo "the game has its own menu in place: nothing to compare with"; exit 1; }
T="$TEMP/bscoop-zip-test"; rm -rf "$T"; mkdir -p "$T/ContentBaked/pc/FlashMovies"; bad=0
S="$T/ContentBaked/pc/FlashMovies/pausePC.swf"; B="$T/Build/Final"; X="$PWD/out/zip_test.exe"; Z="$PWD/$(python install/make_zip.py | tr -d '\r')"
ok() { if [ "$1" = "$2" ]; then echo "ok    $3"; else echo "FAIL  $3 ($1, wanted $2)"; bad=$((bad+1)); fi; }
run() { (cd "$B" && ./game.exe | tr -d '\r'); }
python -c "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$Z" "$T"
cp "$X" "$B/game.exe"; cp "$R.bscoop-original" "$S"; echo small > "$T/ContentBaked/pc/FlashMovies/notpausePC.swf"
old=$(stat -c %s "$R.bscoop-original"); new=$(stat -c %s "$R")
cmp -s "$B/dinput8.dll" out/dinput8.dll; ok $? 0 "the mod lands beside the game"
ok "$(run)" "$new $new 6 $new" "the game is given the menu with CO-OP"
cmp -s "$B/bscoop-menu.swf" "$R"; ok $? 0 "which is the one tested in the real game"
cmp -s "$S" "$R.bscoop-original"; ok $? 0 "the game's own file is untouched"
echo x >> "$B/bscoop-menu.swf"; ok "$(run)" "$new $new 6 $new" "a damaged copy"
cmp -s "$B/bscoop-menu.swf" "$R"; ok $? 0 "is made again"
cp "$R" "$S"; rm "$B/bscoop-menu.swf"; ok "$(run)" "$new $new 6 $new" "after the old installer the game's file is used"
ok "$(ls "$B" | grep -c menu.swf)" 0 "with no copy"
cp "$R.bscoop-original" "$S"; echo z >> "$S"; ok "$(run)" "$((old+2)) $((old+2)) 6 $((old+2))" "a menu changed by another mod is left alone"
ok "$(grep -c 'changed by something else' "$B/bscoop.log")" 1 "and the log says so"
rm -rf "$T"; echo "$bad failure(s)"
