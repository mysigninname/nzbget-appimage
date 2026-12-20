#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT
export APPDIR="$WORK_DIR/app" HOME="$WORK_DIR/home" FAKE_DIR="$WORK_DIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/shared/bin/webui" "$HOME"
printf 'config\n' > "$APPDIR/shared/bin/webui/nzbget.conf.template"

cat > "$APPDIR/shared/bin/nzbget" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_DIR/calls"
case " $* " in
	*" -p "*) printf 'ControlPort = "%s"\n' "${FAKE_PORT:-6789}" ;;
	*" -V "*) test -f "$FAKE_DIR/ready" ;;
	*" -s "*)
		[ "${FAKE_FAIL_START:-no}" = no ] || exit 1
		trap 'rm -f "$FAKE_DIR/ready"; exit 0' TERM
		touch "$FAKE_DIR/ready"
		while :; do sleep 1; done ;;
esac
EOF
cat > "$APPDIR/usr/bin/nzbget-desktop" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$FAKE_DIR/window"
EOF
chmod +x "$APPDIR/shared/bin/nzbget" "$APPDIR/usr/bin/nzbget-desktop"

sh "$SCRIPT_DIR/nzbget-launcher"
grep -Fx 'http://127.0.0.1:6789/' "$WORK_DIR/window" >/dev/null
test ! -f "$WORK_DIR/ready"
test -f "$HOME/.config/nzbget/nzbget.conf"
test "$(stat -c %a "$HOME/.config/nzbget/nzbget.conf")" = 600

touch "$WORK_DIR/ready"
sh "$SCRIPT_DIR/nzbget-launcher"
test -f "$WORK_DIR/ready"

sh "$SCRIPT_DIR/nzbget-launcher" -v
grep -F -- '-v' "$WORK_DIR/calls" >/dev/null

rm "$WORK_DIR/ready"
if FAKE_PORT=70000 sh "$SCRIPT_DIR/nzbget-launcher" 2>/dev/null; then
	echo "Invalid port was accepted" >&2
	exit 1
fi
grep -F -- '--error Invalid ControlPort' "$WORK_DIR/window" >/dev/null

if FAKE_FAIL_START=yes sh "$SCRIPT_DIR/nzbget-launcher" 2>/dev/null; then
	echo "Failed server startup was accepted" >&2
	exit 1
fi
grep -F -- '--error NZBGet could not start.' "$WORK_DIR/window" >/dev/null
