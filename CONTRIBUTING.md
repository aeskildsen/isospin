# Contributing

Contributions are welcome and appreciated.

- **Report bugs and request features** in [Issues](../../issues)
- **Submit pull requests** to fix bugs or add new features
- Commit messages must conform to the [Conventional Commits](https://www.conventionalcommits.org/) specification
- **Improve documentation** directly via pull requests
- All contributors are expected to follow the [Code of Conduct](CODE_OF_CONDUCT.md)
- Security issues must be reported privately; see [SECURITY.md](SECURITY.md)
- By contributing, you confirm that you have the right to license your contribution under the project [licence](LICENSE)

## Names

Each SuperCollider class of isospin starts with `Iso` and a capital letter: `IsoWoodbar`, `IsoPulsar`. Then the classes do not have the same names as the classes of other extensions. `scripts/build-sc-static.py` gives each Faust UGen this prefix, and it stops if a hand-written UGen has a class without it. Give the Pd externals and the CLAP plugins the same prefix when they are added.

## Hand-written C++ UGens

Each hand-written UGen has tests for its DSP core, among them a fuzz test, and the build checks run them (see "Build checks" in `DEVELOPING.md`). The checks show that the core is safe to run; they do not show that the tests catch a wrong result.

So, when a UGen is new, or when its DSP core changes substantially, run mutation testing once before the release: `just mutation <name>` (see `tools/mutation/README.md`). Then go through the surviving mutants. Where they show behaviour that matters (the sound, the limits, the handling of bad values) and that no test pins down, add tests. Where they do not matter, say why. Give the result in the pull request: the number of mutants, the survivors, and what you did about them.

## AI-assisted contributions

You may use AI assistance for code, documentation, and GitHub communication. Every contribution must have a responsible person in the loop who reviews and understands it before submission and remains accountable for it.

- AI-assisted contributions must meet the same project standards as other contributions.
- Check AI-assisted material for licence and attribution requirements before submission.
- AI tools may assist reviews, but a person must make the final decision.
- Answer questions about your contribution and respond to feedback yourself, without relaying messages between reviewers and AI tools.
- Do not add an AI identity to `Signed-off-by` or `Co-authored-by` trailers. `Signed-off-by` is a commit trailer for a person who makes the stated certification.
- You may disclose material AI assistance with an `Assisted-by:` trailer, for example `Assisted-by: tool:model`.
- Routine tools for grammar, spelling, or language clarity do not need disclosure.
