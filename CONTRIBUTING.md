# Contributing

You cannot change `main` directly, and that is on purpose. The path is:

1. **Fork** the repository (your own copy) and make a branch in it.
2. Change one thing. For anything big, open an issue first.
3. Run `python plugin/test/check.py`.
4. Open a **pull request**. GitHub builds and tests it by itself; the maintainer listens, reviews and decides.

Releases are built and signed only by the maintainer.

## Rules
- Nothing slow on the audio thread: no allocation, locks, files or network.
- Bypass, and every control at zero, must stay bit-transparent.
- On bass + Even is a gain per note and nothing else: no filters, no gain movement inside a note.
- Never add audio, samples or DAW projects, and never code or graphics taken from other plugins.
- Changes to `Updater.*`, `UpdateKey.h`, `tools/` and `.github/` get extra review.

## Terms
Your contribution is licensed under AGPL-3.0 like the rest. You also allow the maintainer (Unstop) to distribute it under other terms, for example in a commercial version. You confirm it is your own work.

*Pode escrever issues e pull requests em português.*
