#!/bin/bash
# Run once on your own Mac. It gets the two Apple certificates that make the installers open without a warning, and
# saves them as secrets on GitHub, where the release workflow signs with them.
#     bash setup-signing.sh
# Safe to stop and run again: it carries on from what is already there. Your private key stays in ~/maxout-signing.
set -euo pipefail

REPO=dansari9/plugins
DIR="${SIGNING_DIR:-$HOME/maxout-signing}"
DOWNLOADS="${DOWNLOADS_DIR:-$HOME/Downloads}"
SSL=/usr/bin/openssl # macOS's own: a .p12 made by a newer openssl does not open on a Mac

say() { printf '\n%s\n' "$*"; }
die() { printf '\nstopped: %s\n' "$*" >&2; exit 1; }
enter() { printf '%s ' "${1:-press return to go on}"; read -r _ || die "no answer"; }

[ "$(uname)" = Darwin ] || die "this is for your Mac"
mkdir -p "$DIR"; chmod 700 "$DIR"; umask 077

# 1. the private key, and the request Apple turns into certificates
if [ ! -f "$DIR/private-key.pem" ]; then
    "$SSL" genrsa -out "$DIR/private-key.pem" 2048 2>/dev/null
fi
"$SSL" req -new -key "$DIR/private-key.pem" -subj "/CN=maxout.cc/C=US" -out "$DIR/maxout.certSigningRequest"
ours="$("$SSL" pkey -in "$DIR/private-key.pem" -pubout)"

common_name() { "$SSL" x509 -in "$1" -noout -subject -nameopt sep_multiline,utf8,esc_ctrl | sed -n 's/^ *CN *= *//p'; }
team_of() { "$SSL" x509 -in "$1" -noout -subject -nameopt sep_multiline,utf8,esc_ctrl | sed -n 's/^ *OU *= *//p' | head -n 1; }

# 2. the two certificates: the newest right one of each kind in Downloads (or kept from last time)
find_certificate() { # find_certificate Application -> application.pem
    local kind="$1" out="$DIR/$2" f pem="$DIR/checking.pem" why=""
    [ -f "$out" ] && "$SSL" x509 -in "$out" -noout -checkend 2592000 >/dev/null && return 0
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        "$SSL" x509 -inform DER -in "$f" -out "$pem" 2>/dev/null || continue
        case "$(common_name "$pem")" in "Developer ID $kind: "*) ;; *) continue ;; esac
        if [ "$("$SSL" x509 -in "$pem" -noout -pubkey)" != "$ours" ]; then
            why="$(basename "$f") was made from a different request. Use the file maxout.certSigningRequest."
        elif ! grep -Eq '^ *OU *= *G2$' <<< "$("$SSL" x509 -in "$pem" -noout -issuer -nameopt sep_multiline,utf8,esc_ctrl)"; then
            why="$(basename "$f") is the old kind, which stops working on February 1, 2027. Make it again and choose \"G2 Sub-CA\"."
        elif ! "$SSL" x509 -in "$pem" -noout -checkend 2592000 >/dev/null; then
            why="$(basename "$f") runs out within a month. Make a new one."
        else
            mv "$pem" "$out"; return 0
        fi
    done <<EOF
$(ls -t "$DOWNLOADS"/*.cer 2>/dev/null)
EOF
    rm -f "$pem"
    [ -z "$why" ] || printf '\n%s\n' "$why"
    return 1
}

for kind in Application Installer; do
    [ $kind = Application ] && file=application.pem || file=installer.pem
    if ! find_certificate "$kind" "$file"; then
        say "The \"Developer ID $kind\" certificate. Your browser opens Apple's page (sign in as the account holder):"
        cat <<EOF
  1. under Software > Developer ID, pick "Developer ID $kind", then Continue
  2. choose "G2 Sub-CA (Xcode 11.4.1 or later)"
  3. Choose File: maxout.certSigningRequest, shown in the Finder window, then Continue
  4. Download. Leave the file in Downloads.
EOF
        open "https://developer.apple.com/account/resources/certificates/add"
        open -R "$DIR/maxout.certSigningRequest"
        until enter "press return when it has downloaded:"; find_certificate "$kind" "$file"; do
            echo "not found yet in $DOWNLOADS."
        done
    fi
    echo "ok: $(common_name "$DIR/$file")"
done
team="$(team_of "$DIR/application.pem")"
[ "$team" = "$(team_of "$DIR/installer.pem")" ] || die "the two certificates belong to different Apple teams"
grep -Eq '^[A-Z0-9]{10}$' <<< "$team" || die "could not read your Apple team ID from the certificate"

# 3. both certificates and the key in one file
password="$("$SSL" rand -hex 24)"
cat "$DIR/application.pem" "$DIR/installer.pem" > "$DIR/both.pem"
printf '%s' "$password" | "$SSL" pkcs12 -export -inkey "$DIR/private-key.pem" -in "$DIR/both.pem" -name maxout -passout stdin -out "$DIR/certificates.p12"
rm -f "$DIR/both.pem"

# 4. the login Apple's checking service wants
say "An app-specific password, so GitHub can hand the installers to Apple for checking. Your browser opens Apple's page:"
echo '  Sign-In and Security > App-Specific Passwords > Generate, name it "maxout release".'
open "https://account.apple.com/account/manage"
while :; do
    printf 'your Apple ID (email): '; read -r apple_id || die "no answer"
    printf 'the app-specific password (xxxx-xxxx-xxxx-xxxx, it stays hidden): '; read -rs apple_password || die "no answer"; echo
    apple_id="$(printf '%s' "$apple_id" | tr -d '[:space:]')"; apple_password="$(printf '%s' "$apple_password" | tr -d '[:space:]')"
    grep -Eq '^[a-z]{4}(-[a-z]{4}){3}$' <<< "$apple_password" || { echo "that is not an app-specific password: four groups of four letters."; continue; }
    if ! xcode-select -p >/dev/null 2>&1 || ! xcrun --find notarytool >/dev/null 2>&1; then
        echo "(not checked: Xcode is not on this Mac. GitHub will check it.)"; break
    fi
    if answer="$(xcrun notarytool history --apple-id "$apple_id" --password "$apple_password" --team-id "$team" 2>&1)"; then
        echo "ok: Apple accepts it"; break
    fi
    printf '\nApple said:\n%s\n' "$answer"
    echo "if it mentions an agreement, accept it at https://developer.apple.com/account and try again."
done

# 5. the five secrets on GitHub
secret() {
    if [ "$gh" = yes ]; then printf '%s' "$2" | gh secret set "$1" --repo "$REPO"
    else
        printf '%s' "$2" | pbcopy
        open "https://github.com/$REPO/settings/secrets/actions/new"
        printf '\n  Name:   %s\n  Secret: paste (it is on your clipboard)\n' "$1"
        enter "press return after \"Add secret\":"
    fi
}
if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then gh=yes; else
    gh=no; say "Five secrets to save on GitHub. For each, a page opens: type the name, paste, Add secret."
fi
secret APPLE_CERTS_P12 "$(base64 < "$DIR/certificates.p12" | tr -d '\n')"
secret APPLE_CERTS_PASSWORD "$password"
secret APPLE_ID "$apple_id"
secret APPLE_APP_PASSWORD "$apple_password"
secret APPLE_TEAM_ID "$team"
[ "$gh" = yes ] || printf '' | pbcopy
rm -f "$DIR/certificates.p12"

say "Done. GitHub can now sign for team $team."
echo "Keep a copy of $DIR somewhere safe and private, and never send it to anyone: it is your signature."
echo "The certificates run out on $("$SSL" x509 -in "$DIR/application.pem" -noout -enddate | cut -d= -f2). Run this again before then."
