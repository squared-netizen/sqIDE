#!/system/bin/sh
# The sqgame plugin's program as the device's test has it: Run answers what
# sqgame's own answers (sqgame's plugin/tool.cpp), for a game library that is
# built already. The library, the cartridges and the assets are sqgame's own.
request=$(cat)
game=$HOME/device-test/game
case $request in
  *'"command"'*'"run"'*)
    echo '{"sq": 1, "ok": true, "result": {"kind": "play", "action": "start", "title": "sqgame",
      "start": {"version": 1, "start": "campaign", "character": "campaign", "powers": [], "save": "none",
        "library": "'"$game"'/libsqgame-play.so", "assets": "'"$game"'/assets",
        "cartridges": ["'"$game"'/universe.colony.sq", "'"$game"'/campaign.first-landing.sq"]}}}' ;;
  *) echo '{"sq": 1, "ok": true, "result": {}}' ;;
esac
