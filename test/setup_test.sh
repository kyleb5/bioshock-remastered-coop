# Runs the installer on a stand-in game folder; the real game is only read.
R="C:/Program Files (x86)/Steam/steamapps/common/BioShock Remastered/ContentBaked/pc/FlashMovies/pausePC.swf"
T="$TEMP/bscoop-setup-test"; rm -rf "$T"; mkdir -p "$T/Build/Final" "$T/ContentBaked/pc/FlashMovies"; bad=0
S="$T/ContentBaked/pc/FlashMovies/pausePC.swf"; B="$T/Build/Final"; X="$PWD/out/BioShock Co-op.exe"; W=$(cygpath -w "$T")
ok() { if [ "$1" = "$2" ]; then echo "ok    $3"; else echo "FAIL  $3 ($1, wanted $2)"; bad=$((bad+1)); fi; }
run() { "$X" --quiet --game "$W" $1; echo $?; }
echo x > "$B/BioshockHD.exe"; cp "$R.bscoop-original" "$S"
ok "$(run)" 0 "installs"
cmp -s "$S" "$R"; ok $? 0 "menu matches the one tested in the real game"
cmp -s "$S.bscoop-original" "$R.bscoop-original"; ok $? 0 "their original menu is kept"
cmp -s "$B/dinput8.dll" out/dinput8.dll; ok $? 0 "the mod is in place"
ok "$(grep -c body "$B/bscoop.ini")" 0 "no test settings"
echo "password=x" >> "$B/bscoop.ini"; echo y >> "$B/dinput8.dll"
ok "$(run)" 0 "updates"; cmp -s "$B/dinput8.dll" out/dinput8.dll; ok $? 0 "the mod is replaced"
ok "$(grep -c password "$B/bscoop.ini")" 1 "their settings are kept"
ok "$(run --remove)" 0 "removes"; cmp -s "$S" "$R.bscoop-original"; ok $? 0 "the menu is exactly as before"
ok "$(find "$T" -type f | wc -l)" 2 "nothing left behind"
echo other > "$B/dinput8.dll"; ok "$(run)" 0 "installs beside another mod"
ok "$(cat "$B/dinput8.dll.before-bscoop")" other "the other mod's file is kept"
ok "$(run --remove)" 0 "removes again"; ok "$(cat "$B/dinput8.dll")" other "the other mod is put back"
echo z >> "$S"; ok "$(run)" 7 "a different game version is refused"; ok "$(cat "$B/dinput8.dll")" other "and nothing changed"
rm "$B/BioshockHD.exe"; ok "$(run)" 3 "says when the game is not there"
rm -rf "$T"; echo "$bad failure(s)"
