#!/bin/bash
set -eu
export LC_ALL=C DEBIAN_FRONTEND=noninteractive
STAMP=/var/lib/g3-denial-076.done
LOG=/run/denial-upgrade.log
EVENT=/run/svc/events
ev(){ printf 'P2 denial-sync %s\n' "$*" >>"$EVENT" 2>/dev/null || :; printf '%s\n' "$*" >>"$LOG"; }

[[ -e "$STAMP" ]] && { ev "already_done"; exit 0; }
ev "waiting_for_network"
# Wait up to 5 minutes for packages.denialwm.org to be reachable (once user connects Wi-Fi)
ok=0
for _ in {1..60}; do
  if curl -fsSL --max-time 6 -I https://packages.denialwm.org/apt/dists/trixie/Release >/dev/null 2>&1; then
    ok=1; break
  fi
  sleep 5
done
(( ok )) || { ev "no_network_skipped"; exit 0; }

KEYRING=/etc/apt/keyrings/denial.asc
SOURCES=/etc/apt/sources.list.d/denial.sources
mkdir -p /etc/apt/keyrings /etc/apt/sources.list.d
tmpkey=$(mktemp)
trap 'rm -f "$tmpkey"' EXIT

ev "fetching_key"
curl -fsSL --max-time 15 https://packages.denialwm.org/denial-repo-key.asc -o "$tmpkey"
# Verify exact official signing key fingerprint before trusting
fpr=$(gpg --show-keys --with-colons "$tmpkey" 2>/dev/null | awk -F: '/^fpr:/ {print $10; exit}' || :)
if [[ "$fpr" != "AE4108FA5E91E26BE0EE331E0F5B3AD16E023091" ]]; then
  ev "key_fingerprint_mismatch=$fpr"
  exit 1
fi
install -m 0644 "$tmpkey" "$KEYRING"

cat >"$SOURCES" <<SRC
Types: deb
URIs: https://packages.denialwm.org/apt
Suites: trixie
Components: main
Signed-By: $KEYRING
SRC

ev "apt_update"
apt-get -o Acquire::Retries=2 -o Acquire::http::Timeout=15 update >>"$LOG" 2>&1
ev "apt_install_denial_076"
apt-get install -y --no-remove denial denial-flutter-engine denial-plugin-manager >>"$LOG" 2>&1
date -Is >"$STAMP"
sync
ev "done_denial_076"
