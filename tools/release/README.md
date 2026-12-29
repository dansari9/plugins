# Releasing to beta testers

Each release is one installer per plug-in (AU and VST3), signed with our Apple Developer ID, checked by Apple, installed
and validated on a clean Mac, and put up at https://maxout.cc/beta.

## Once

On a Mac, signed in to Apple as the account holder:

```sh
bash tools/release/setup-signing.sh
```

It makes the two certificates with you and saves five secrets on this repository: `APPLE_CERTS_P12`,
`APPLE_CERTS_PASSWORD`, `APPLE_ID`, `APPLE_APP_PASSWORD`, `APPLE_TEAM_ID`. Run it again before the certificates run out
(it says when). Keep `~/maxout-signing` backed up and private.

## Every release

1. Raise the version in `<plugin>/CMakeLists.txt` (Logic keeps Audio Units by version) and on the site.
2. Tag the commit on `monorepo` and push the tag:

```sh
git tag beta-2027-01-04 origin/monorepo && git push origin beta-2027-01-04    # all five
git tag beta-arsonist-2 origin/monorepo && git push origin beta-arsonist-2    # only Arsonist
```

Watch it under Actions > Beta release. A plug-in reaches testers only if every step passed; the others are not held up.
If Apple's check says an agreement is missing, accept it at https://developer.apple.com/account and re-run the job.

Changing anything in this folder rehearses the whole thing with made-up certificates. Nothing is sent or published.
