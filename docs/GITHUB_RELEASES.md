# GitHub releases and in-app updates

The public release repository is supplied as `-Repository owner/name`.
The application reads `releases/latest/download/update-manifest.json` over HTTPS.
It checks 10 seconds after startup and every hour while running, including in the tray.
Failures retry at the next interval without repeated toasts. A new version is
announced once per running session; Settings > Updates retains its status.
The manual check bypasses the one-hour cache with a five-second rate limit.

Existing users must install the first GitHub-enabled build once. Older builds
without the feed cannot discover it automatically. Closed applications check
after their next launch; this is polling, not a push messaging service.

## Publish a new version

1. Increase `project(... VERSION x.y.z)` in CMakeLists.txt.
2. Save a short release summary (at most 1000 characters) as a UTF-8 text file.
3. Run `powershell -File scripts/prepare_github_release.ps1 -Repository owner/name -NotesFile notes.txt`.
4. Publish a stable GitHub release tagged `vx.y.z` with all three files from dist:
   `QarchDesktop-Setup-x.y.z.exe`, `update-manifest.json`, `SHA256SUMS.txt`.
5. Mark it as Latest and verify the stable manifest URL and installer checksum.

Do not publish prereleases as the stable feed. Keep the version-specific download URL
in the manifest so its checksum always corresponds to the downloaded installer.

Get Update opens the release in the browser for manual installation. The existing
internal installer path requires SHA-256 and a trusted Authenticode signature.
No code-signing certificate is configured on the current machine, so this release
does not claim silent or automatic installation. No signature checks were removed.
