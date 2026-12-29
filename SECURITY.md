# Security

**Found a security problem?** Please do not open a public issue. Use **Security > Report a vulnerability** on this repository; only the maintainer sees it. *(Português: não abra issue pública, use Security > Report a vulnerability.)*

## How updates are protected
- The plugin asks this repository for `latest.txt` when its window opens, at most every 12 hours. Nothing about you or your project is sent. Right-click the update button to switch this off.
- `latest.txt` holds the version and the SHA-256 of the installer, signed with ECDSA P-256. The public key is inside the plugin. A file without a valid signature, or with an older version, is refused.
- The private key is never in this repository or in GitHub Actions. Merging code, or even taking over the GitHub account, is not enough to ship an update.
- Installing always asks for Windows permission. The installer is not Authenticode-signed yet, so Windows may warn on the first manual download.

Only the latest release gets fixes.
