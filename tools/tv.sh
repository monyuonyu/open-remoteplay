#!/bin/bash
# Fire TV 用にビルドして入れ、開く。例: TV=192.0.2.5:5555 tools/tv.sh build install run
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/vega/bin:$PATH"
tv=${TV:-$(cat tv.local 2>/dev/null || true)}
[ -n "$tv" ] || { echo "Fire TV の番地を TV=192.0.2.5:5555 のように渡すか、tv.local に書いてください" >&2; exit 2; }
app=org.helloidea.remoteplay.main
package=app/build/armv7-release/remoteplay_armv7.vpkg
quiet() {  # 長い記録はファイルへ。失敗したら要点だけ見せる
    if ! "${@:2}" > "build/$1.log" 2>&1; then
        grep -E ' error[: ]|Error:|error TS' -A4 "build/$1.log" | cut -c1-220 | head -40 || true
        echo "失敗: build/$1.log" >&2
        return 1
    fi
}
mkdir -p build
for step in "$@"; do
    case $step in
        build) "$0" native app ;;
        native)
            (cd native && npx tsc -p tsconfig.json)
            quiet native bash -c 'cd native && vega build -b Release -t armv7'
            ;;
        app)
            (cd app && npx tsc --noEmit)
            sed -i "s/^version = .*/version = \"$(cat VERSION)\"/" app/manifest.toml
            quiet app bash -c 'cd app && npx react-native build-vega --build-type Release --target armv7'
            ls -l "$package" ;;
        install) vega exec vda connect "$tv" >/dev/null; vega device install-app -d "$tv" --packagePath "$package" | tail -1 ;;
        run) vega device launch-app -d "$tv" --appName "$app" ;;
        close) vega device terminate-app -d "$tv" --appName "$app" ;;
        log)  # SECONDS_ 秒のあいだ、アプリの記録を流す
            timeout "${SECONDS_:-15}" vega exec vda -s "$tv" shell "loggingctl log -f" |
                grep -a --line-buffered 'RemotePlay:' | sed -uE 's/^(\S+ +\S+ \S+).*RemotePlay:/\1/' || true ;;
        *) echo "知らない手順: $step" >&2; exit 2 ;;
    esac
done
