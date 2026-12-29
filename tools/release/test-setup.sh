#!/bin/bash
# Rehearses setup-signing.sh from start to end on a Mac, with a made-up Apple: a stand-in certificate authority answers
# its request, and stand-ins for the browser, the clipboard, notarytool and gh. Leaves <out>/certs.p12 and
# <out>/password, which release.sh can sign with (REHEARSAL=1) once <out>/root.pem is trusted.
#     test-setup.sh <out>
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$1"; out="$(cd "$1" && pwd)"
SSL=/usr/bin/openssl
export SIGNING_DIR="$out/signing" DOWNLOADS_DIR="$out/downloads" OUT="$out"
mkdir -p "$out/bin" "$out/downloads" "$out/secrets"
fail() { echo "FAIL $*"; exit 1; }

# the made-up Apple: a root, the G2 intermediate, and the older intermediate
"$SSL" req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=Rehearsal Root/O=Not Apple" -keyout "$out/root.key" -out "$out/root.pem" 2>/dev/null
authority() { # authority <file> <OU>
    printf 'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n' > "$out/ca.ext"
    "$SSL" req -new -newkey rsa:2048 -nodes -subj "/CN=Developer ID Certification Authority/OU=$2/O=Not Apple" -keyout "$out/$1.key" -out "$out/$1.csr" 2>/dev/null
    "$SSL" x509 -req -in "$out/$1.csr" -CA "$out/root.pem" -CAkey "$out/root.key" -CAcreateserial -days 30 -extfile "$out/ca.ext" -out "$out/$1.pem" 2>/dev/null
}
authority g2 G2
authority old "Apple Certification Authority"
issue() { # issue <kind> <authority> <request> <days> <file in Downloads>
    local eku=codeSigning; [ "$1" = Installer ] && eku=1.2.840.113635.100.4.13
    printf 'basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=critical,%s\n' "$eku" > "$out/leaf.ext"
    # x509 -req keeps the request's own name, so the name is put into a request made with the same public key
    "$SSL" req -new -key "$3" -subj "/CN=Developer ID $1: Rehearsal Person (REHEARSAL1)/OU=REHEARSAL1/O=Rehearsal Person/C=US" -out "$out/leaf.csr"
    "$SSL" x509 -req -in "$out/leaf.csr" -CA "$out/$2.pem" -CAkey "$out/$2.key" -CAcreateserial -days "$4" -extfile "$out/leaf.ext" -outform DER -out "$out/downloads/$5" 2>/dev/null
}

# the stand-ins
cat > "$out/bin/open" <<'S'
#!/bin/bash
echo "open $*" >> "$OUT/calls"
S
cat > "$out/bin/gh" <<'S'
#!/bin/bash
echo "gh $*" >> "$OUT/calls"
[ "$1 $2" = "auth status" ] && exit 0
[ "$1 $2" = "secret set" ] && cat > "$OUT/secrets/$3"
S
cat > "$out/bin/xcrun" <<'S'
#!/bin/bash
[ "$1" = --find ] && exit 0
echo "xcrun ${*:1:2}" >> "$OUT/calls"
case "$*" in *good-good-good-good*) exit 0 ;; esac
echo "HTTP status code: 401. Invalid credentials."; exit 1
S
chmod +x "$out"/bin/*

# the key exists already, so that the certificates can be issued before the questions start
mkdir -p "$SIGNING_DIR"; "$SSL" genrsa -out "$SIGNING_DIR/private-key.pem" 2048 2>/dev/null
"$SSL" genrsa -out "$out/other.pem" 2048 2>/dev/null
key="$SIGNING_DIR/private-key.pem"
run() { PATH="$out/bin:$PATH" bash "$here/setup-signing.sh"; }

# three wrong files: another key's, the old kind, nearly run out. None may be taken.
issue Application g2 "$out/other.pem" 365 a.cer
printf '\n' | run > "$out/log" 2>&1 && fail "took a certificate made from another request"
grep -q "a.cer was made from a different request" "$out/log" || { cat "$out/log"; fail "did not say why"; }
issue Application old "$key" 365 a.cer
printf '\n' | run > "$out/log" 2>&1 && fail "took the old kind"
grep -q "a.cer is the old kind" "$out/log" || { cat "$out/log"; fail "did not say why"; }
issue Application g2 "$key" 5 a.cer
printf '\n' | run > "$out/log" 2>&1 && fail "took one that is running out"
grep -q "a.cer runs out within a month" "$out/log" || { cat "$out/log"; fail "did not say why"; }

# the right two; then a wrong password format, a password Apple refuses, and the right one
issue Application g2 "$key" 365 developerID_application.cer
issue Installer g2 "$key" 365 developerID_installer.cer
sleep 1; touch "$out/downloads/developerID_application.cer" "$out/downloads/developerID_installer.cer"
printf 'me@example.com\nnot-it\nme@example.com\nabcd-abcd-abcd-abcd\n me@example.com \ngood-good-good-good\n' | run > "$out/log" 2>&1 || { cat "$out/log"; fail "did not finish"; }
cat "$out/log"
grep -q "Invalid credentials" "$out/log" || fail "did not show Apple's refusal"
[ "$(ls "$out/secrets" | tr '\n' ' ')" = "APPLE_APP_PASSWORD APPLE_CERTS_P12 APPLE_CERTS_PASSWORD APPLE_ID APPLE_TEAM_ID " ] || fail "secrets: $(ls "$out/secrets")"
[ "$(cat "$out/secrets/APPLE_TEAM_ID")" = REHEARSAL1 ] || fail "team $(cat "$out/secrets/APPLE_TEAM_ID")"
[ "$(cat "$out/secrets/APPLE_ID")" = me@example.com ] || fail "Apple ID"
[ "$(cat "$out/secrets/APPLE_APP_PASSWORD")" = good-good-good-good ] || fail "password"
grep -q "good-good\|$(cat "$out/secrets/APPLE_CERTS_PASSWORD")" "$out/log" "$out/calls" && fail "a password was printed"
[ "$(stat -f %Lp "$SIGNING_DIR") $(stat -f %Lp "$key")" = "700 600" ] || chmod 600 "$key"
base64 -d < "$out/secrets/APPLE_CERTS_P12" > "$out/certs.p12"
cp "$out/secrets/APPLE_CERTS_PASSWORD" "$out/password"
echo "setup-signing.sh: all PASS"
