#!/bin/sh
# (C) 2026, Radical Electronic Systems
#
# Checks the built-in RadSys root bundle against its pinned fingerprints.
#
#   src/trust/radsys-root-ca.pem     every root the browser trusts for its server
#   src/trust/radsys-root-ca.sha256  one SHA-256 fingerprint per certificate
#
# The two must agree exactly, in both directions: a certificate with no pin, or
# a pin with no certificate, fails. The browser makes the same check at run
# time and refuses the bundle; this makes it fail here first, before a package
# that cannot sign anybody on is built. Run by build-deb.sh; usable on its own.
set -e

DIR="$(cd "$(dirname "$0")/.." && pwd)/src/trust"
PEM="$DIR/radsys-root-ca.pem"
PINS="$DIR/radsys-root-ca.sha256"

command -v openssl >/dev/null 2>&1 || { echo "check-root-ca: openssl is needed"; exit 1; }
[ -s "$PEM" ]  || { echo "check-root-ca: $PEM is missing or empty"; exit 1; }
[ -s "$PINS" ] || { echo "check-root-ca: $PINS is missing or empty"; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# One file per certificate in the bundle.
awk -v dir="$TMP" '
    /-----BEGIN CERTIFICATE-----/ { n++; out = sprintf("%s/cert-%02d.pem", dir, n) }
    out { print > out }
    /-----END CERTIFICATE-----/   { close(out); out = "" }
' "$PEM"

# Anything but certificates in the bundle - a private key above all - is wrong.
if grep -q -- "-----BEGIN" "$PEM" && grep -- "-----BEGIN" "$PEM" | grep -vq -- "-----BEGIN CERTIFICATE-----"; then
    echo "check-root-ca: $PEM contains something other than certificates"
    exit 1
fi

: > "$TMP/found"
for cert in "$TMP"/cert-*.pem; do
    [ -e "$cert" ] || { echo "check-root-ca: no certificate in $PEM"; exit 1; }
    fp="$(openssl x509 -in "$cert" -noout -fingerprint -sha256 | cut -d= -f2 | tr -d ':' | tr 'A-F' 'a-f')"
    subject="$(openssl x509 -in "$cert" -noout -subject -nameopt multiline | sed -n 's/^ *commonName *= *//p')"
    openssl x509 -in "$cert" -noout -text | grep -q "CA:TRUE" \
        || { echo "check-root-ca: $subject is not a CA certificate"; exit 1; }
    echo "$fp" >> "$TMP/found"
    echo "check-root-ca: $subject  $fp"
done

grep -v '^[[:space:]]*#' "$PINS" | awk 'NF { print $1 }' | tr -d ':' | tr 'A-F' 'a-f' | sort -u > "$TMP/pinned"
sort -u "$TMP/found" -o "$TMP/found"

if ! cmp -s "$TMP/found" "$TMP/pinned"; then
    echo "check-root-ca: radsys-root-ca.pem and radsys-root-ca.sha256 disagree"
    echo "  in the bundle, not pinned:"; comm -23 "$TMP/found" "$TMP/pinned" | sed 's/^/    /'
    echo "  pinned, not in the bundle:"; comm -13 "$TMP/found" "$TMP/pinned" | sed 's/^/    /'
    exit 1
fi

echo "check-root-ca: OK ($(wc -l < "$TMP/found") root(s))"
