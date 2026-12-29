#!/bin/bash
# One plug-in, from the built bundles to the installer testers download. .github/workflows/beta-release.yml runs these
# steps in this order; each stops at the first thing that is not right.
#   release.sh keychain <certs.p12>      a throwaway keychain with the two Developer ID certificates (CERTS_PASSWORD)
#   release.sh sign <plugin>             signs the AU and the VST3 and checks the signatures
#   release.sh package <plugin>          builds and signs dist/<Name>-<version>.pkg
#   release.sh notarize <plugin>         Apple checks it; its approval is attached (APPLE_ID, APPLE_APP_PASSWORD, APPLE_TEAM_ID)
#   release.sh forget-keychain
#   release.sh try <plugin>              installs it on this Mac for real, then auval and pluginval
#   release.sh publish <plugin>          hands it to maxout.cc/beta (GitHub Actions only)
# REHEARSAL=1: made-up certificates (test-setup.sh), so nothing that only Apple's can pass.
set -euo pipefail

KEYCHAIN="${RUNNER_TEMP:-/tmp}/beta-release.keychain-db"
SITE="${SITE:-https://maxout.cc}"
AUDIENCE="https://maxout.cc/beta"
MIN_MACOS=12.0
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
dist="$repo/dist"

die() { echo "error: $*" >&2; exit 1; }
rehearsal() { [ "${REHEARSAL:-}" = 1 ]; }

plugin() {
    case "${1:-}" in
        arsonist) name=Arsonist type=aufx code=Arsn ;;
        starling) name=Starling type=aumf code=Silt ;;
        liven)    name=Liven    type=aufx code=Vbrt ;;
        rust)     name=Rust     type=aufx code=Rust ;;
        pitch)    name=Pitch    type=aufx code=Ptch ;;
        *) die "which plug-in? arsonist starling liven rust pitch" ;;
    esac
    id="$1"
    built="$repo/$id/build/${name}_artefacts/Release"
    au="$(ls -d "$built"/AU/*.component)"
    vst3="$(ls -d "$built"/VST3/*.vst3)"
    version="$(plist "$au" CFBundleShortVersionString)"
    [ "$version" = "$(plist "$vst3" CFBundleShortVersionString)" ] || die "the AU and the VST3 are different versions"
    grep -q "^project($name VERSION $version " "$repo/$id/CMakeLists.txt" || die "built $version, but $id/CMakeLists.txt says otherwise"
    pkg="$dist/$name-$version.pkg"
}
plist() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Contents/Info.plist"; }
# "Developer ID Application: Name (TEAM)", as it is in the keychain
identity() {
    local found
    found="$(security find-identity -v "$KEYCHAIN" | sed -n "s/.*\"\($1: .*\)\"\$/\1/p" | sort -u)"
    [ "$(printf '%s\n' "$found" | grep -c .)" = 1 ] || die "expected one valid \"$1\" certificate, found: ${found:-none}"
    printf '%s' "$found"
}

keychain() {
    local pass; pass="$(openssl rand -hex 24)"
    security create-keychain -p "$pass" "$KEYCHAIN"
    security set-keychain-settings -lut 21600 "$KEYCHAIN"
    security unlock-keychain -p "$pass" "$KEYCHAIN"
    if ! rehearsal; then # Apple's intermediate certificate, which links ours to the root every Mac trusts
        curl -fsS --retry 3 -o "${RUNNER_TEMP:-/tmp}/DeveloperIDG2CA.cer" https://www.apple.com/certificateauthority/DeveloperIDG2CA.cer
        security add-certificates -k "$KEYCHAIN" "${RUNNER_TEMP:-/tmp}/DeveloperIDG2CA.cer"
    fi
    security import "$1" -k "$KEYCHAIN" -f pkcs12 -P "$CERTS_PASSWORD" -T /usr/bin/codesign -T /usr/bin/productbuild
    security set-key-partition-list -S apple-tool:,apple: -s -k "$pass" "$KEYCHAIN" > /dev/null
    # shellcheck disable=SC2046
    security list-keychains -d user -s "$KEYCHAIN" $(security list-keychains -d user | tr -d '"')
    echo "using: $(identity 'Developer ID Application')"
    echo "using: $(identity 'Developer ID Installer')"
}
forget_keychain() { security delete-keychain "$KEYCHAIN" 2>/dev/null || true; }

sign() {
    local bundle shown who; who="$(identity 'Developer ID Application')"
    for bundle in "$au" "$vst3"; do
        lipo "$bundle/Contents/MacOS/$(plist "$bundle" CFBundleExecutable)" -verify_arch arm64 x86_64 || die "$bundle is not universal"
        [ "$(find "$bundle" -type f -perm +111 | wc -l | tr -d ' ')" = 1 ] || die "$bundle holds more programs than its own; each needs signing"
        codesign --force --options runtime --timestamp --sign "$who" --keychain "$KEYCHAIN" "$bundle"
        codesign --verify --deep --strict --verbose=2 "$bundle"
        shown="$(codesign --display --verbose=4 "$bundle" 2>&1)"
        grep -E "^(Identifier|Authority|Timestamp|TeamIdentifier|CodeDirectory)" <<< "$shown"
        grep -q "^Authority=Developer ID Application: " <<< "$shown" || die "not signed with a Developer ID"
        grep -q "^Timestamp=" <<< "$shown" || die "no secure timestamp"
        grep -Eq "flags=0x[0-9a-f]+\(([a-z-]+,)*runtime" <<< "$shown" || die "no hardened runtime"
        shown="$(codesign --display --entitlements - --xml "$bundle" 2>/dev/null)"
        ! grep -q get-task-allow <<< "$shown" || die "a debugging entitlement is left in"
    done
}

package() {
    local work kind bundle part where; work="$(mktemp -d)"
    mkdir -p "$dist"
    for kind in au vst3; do
        [ $kind = au ] && bundle="$au" where=/Library/Audio/Plug-Ins/Components || bundle="$vst3" where=/Library/Audio/Plug-Ins/VST3
        mkdir -p "$work/$kind"
        ditto "$bundle" "$work/$kind/$(basename "$bundle")"
        # Always into $where. Left to itself the installer would "update" another copy of the bundle anywhere on the disk
        # instead (the AU and the VST3 even share an identifier), and would refuse to go back a version.
        cat > "$work/$kind.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><array><dict>
    <key>RootRelativeBundlePath</key><string>$(basename "$bundle")</string>
    <key>BundleIsRelocatable</key><false/>
    <key>BundleIsVersionChecked</key><false/>
    <key>BundleHasStrictIdentifier</key><false/>
    <key>BundleOverwriteAction</key><string>upgrade</string>
</dict></array></plist>
P
        part=(pkgbuild --root "$work/$kind" --component-plist "$work/$kind.plist" --install-location "$where"
              --identifier "cc.maxout.$id.$kind" --version "$version")
        [ $kind = au ] && part+=(--scripts "$here/installer-scripts")
        "${part[@]}" "$work/$kind.pkg"
    done
    cat > "$work/distribution.xml" <<D
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$name $version</title>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <volume-check><allowed-os-versions><os-version min="$MIN_MACOS"/></allowed-os-versions></volume-check>
    <choices-outline><line choice="au"/><line choice="vst3"/></choices-outline>
    <choice id="au" title="AU" description="For Logic Pro and GarageBand."><pkg-ref id="cc.maxout.$id.au"/></choice>
    <choice id="vst3" title="VST3" description="For Ableton Live, FL Studio and others."><pkg-ref id="cc.maxout.$id.vst3"/></choice>
    <pkg-ref id="cc.maxout.$id.au" version="$version">au.pkg</pkg-ref>
    <pkg-ref id="cc.maxout.$id.vst3" version="$version">vst3.pkg</pkg-ref>
</installer-gui-script>
D
    productbuild --distribution "$work/distribution.xml" --package-path "$work" \
        --sign "$(identity 'Developer ID Installer')" --keychain "$KEYCHAIN" --timestamp "$pkg"
    rm -rf "$work"
    pkgutil --check-signature "$pkg" | tee "$dist/signature.txt"
    grep -q "1. Developer ID Installer: " "$dist/signature.txt" || die "the installer is not signed with a Developer ID"
    grep -q "Signed with a trusted timestamp" "$dist/signature.txt" || die "the installer has no secure timestamp"
}

notarize() {
    local login=(--apple-id "$APPLE_ID" --password "$APPLE_APP_PASSWORD" --team-id "$APPLE_TEAM_ID") answer="$dist/$id-notary.json" ticket status
    xcrun notarytool submit "$pkg" "${login[@]}" --wait --timeout 2h --output-format json > "$answer" || cat "$answer"
    ticket="$(jq -r '.id // empty' "$answer")"; status="$(jq -r '.status // empty' "$answer")"
    [ -n "$ticket" ] || die "Apple did not take the file"
    xcrun notarytool log "$ticket" "${login[@]}" || true # worth reading even when it is accepted: warnings turn into errors
    [ "$status" = Accepted ] || die "Apple said: ${status:-nothing}"
    xcrun stapler staple "$pkg"
    xcrun stapler validate "$pkg"
    spctl --assess --verbose=2 --type install "$pkg" 2>&1 | tee "$dist/gatekeeper.txt"
    grep -q "source=Notarized Developer ID" "$dist/gatekeeper.txt" || die "macOS would still warn about this file"
}

try() {
    local at bundle known
    # as a browser leaves it
    xattr -w com.apple.quarantine "0083;$(printf %x "$(date +%s)");Safari;$(uuidgen)" "$pkg"
    sudo installer -pkg "$pkg" -target / || die "it does not install"
    for at in "/Library/Audio/Plug-Ins/Components/$(basename "$au")" "/Library/Audio/Plug-Ins/VST3/$(basename "$vst3")"; do
        [ -d "$at" ] || die "nothing at $at"
        [ "$(plist "$at" CFBundleShortVersionString)" = "$version" ] || die "$at is another version"
        codesign --verify --deep --strict --verbose=2 "$at"
        rehearsal || codesign --verify --test-requirement="=notarized" --check-notarization --verbose=2 "$at" || die "$at is not notarized"
    done
    for _ in $(seq 20); do
        known="$(auval -a 2>/dev/null)"
        grep -q "$type $code Dwks" <<< "$known" && break
        sleep 3
    done
    auval -v "$type" "$code" Dwks > "$dist/$id-auval.txt" 2>&1 || { cat "$dist/$id-auval.txt"; die "auval failed"; }
    grep -E "Component Version|AU VALIDATION" "$dist/$id-auval.txt"
    grep -q "Component Version: $version " "$dist/$id-auval.txt" || die "auval looked at another version"
    [ -z "${PLUGINVAL:-}" ] || for bundle in "/Library/Audio/Plug-Ins/VST3/$(basename "$vst3")" "/Library/Audio/Plug-Ins/Components/$(basename "$au")"; do
        "$PLUGINVAL" --strictness-level 5 --validate "$bundle" > "$dist/$id-pluginval.txt" 2>&1 || { tail -n 80 "$dist/$id-pluginval.txt"; die "pluginval failed on $bundle"; }
        echo "pluginval: $(basename "$bundle") passed"
    done
}

publish() {
    rehearsal && die "a rehearsal is never published"
    local token size sha start url
    token="$(curl -fsS --retry 3 -H "Authorization: bearer $ACTIONS_ID_TOKEN_REQUEST_TOKEN" "$ACTIONS_ID_TOKEN_REQUEST_URL&audience=$AUDIENCE" | jq -r .value)"
    size="$(stat -f %z "$pkg")"; sha="$(shasum -a 256 "$pkg" | cut -d' ' -f1)"
    ask() { # prints the answer; stops unless it is ok
        local answer
        answer="$(curl -sS --retry 3 -X POST "$SITE/api/testers-publish" -H "Authorization: Bearer $token" -H "Content-Type: application/json" -d "$1")"
        [ "$(printf '%s' "$answer" | jq -r '.ok' 2>/dev/null)" = true ] || die "$SITE said: $(printf '%s' "$answer" | jq -r '.error' 2>/dev/null || printf '%s' "$answer" | head -c 300)"
        printf '%s' "$answer"
    }
    start="$(ask "$(jq -nc --arg p "$id" --arg v "$version" --argjson s "$size" '{step:"start",plugin:$p,version:$v,size:$s}')")"
    url="$(printf '%s' "$start" | jq -r .url)"
    echo "::add-mask::$url"
    curl -fsS --retry 3 -X PUT -H "Content-Type: application/octet-stream" --data-binary "@$pkg" "$url" > /dev/null
    ask "$(jq -nc --arg p "$id" --arg v "$version" --argjson s "$size" --arg h "$sha" '{step:"finish",plugin:$p,version:$v,size:$s,sha256:$h}')" > /dev/null
    echo "$name $version is up for testers ($size bytes, sha256 $sha)"
}

case "${1:-}" in
    keychain) keychain "$2" ;;
    forget-keychain) forget_keychain ;;
    sign|package|notarize|try|publish) step="$1"; plugin "${2:-}"; "$step" ;;
    *) sed -n '2,13p' "$0"; exit 1 ;;
esac
