# Mutation testing

`mutation.sh` checks how well the tests of a hand-written UGen catch faults in its DSP core. It uses [Mull](https://github.com/mull-project/mull): Mull makes many small changes to the core ("mutants": `<` to `<=`, `*` to `/`, a call replaced by a constant, and others) and runs the tests of the UGen on each one. A mutant that makes a test fail is killed. A mutant that no test catches survives: it shows behaviour of the core that no test pins down.

Mutation testing checks the tests, not the code. Use it when a UGen is new, or when its core changes substantially (see CONTRIBUTING.md). It is not part of `just check` or CI: it runs each test program once for each mutant and takes minutes to hours.

## Run

```sh
just mutation Pulsar          # or: tools/mutation/mutation.sh Pulsar [workers]
```

The name is the `name` of a `[[native]]` table in `supercollider.toml` (or in `tests/fixtures/supercollider.toml`). The script:

1. Downloads the Mull 0.39.1 packages for LLVM 20 and Ubuntu 24.04 into `build/mutation/dl/` and checks their SHA-256.
2. Starts a throwaway `ubuntu:24.04` container (podman, else docker) with the repository mounted read only, and installs `clang-20` and Mull in it. Nothing is installed on the host.
3. Builds each test program of the UGen with the core sources and Mull's compiler plugin, and runs Mull on each program in the order of the manifest. The programs share a result cache: a mutant that one program kills stays killed, and the next program runs only the mutants that are still alive. A fuzz test (a test with `fuzz` in its name) gets 3000 sets as its first argument. Each program is linked with `getenv_cache.cpp` (see Run time).

Only the core sources and the headers in the UGen folder are mutated.

## Results

In `build/mutation/<name>/`:

- `summary.txt`: the counts after all test programs.
- `survivors.txt`: each mutant that no test program caught, with file, line, column, mutator and change.
- `reports/<test>.html`, `.txt` and `.json` and `logs/<test>.log` for each test program.

A mutant is caught if a test program fails with it or runs until the timeout. `summary.py` combines the reports of all programs: the report of the last program alone is not the result. Mull's cache keeps only the killed mutants, so a mutant that made an earlier program time out runs again in the next one, and a weaker test (for example a fuzz test that only checks for finite output) can report it as survived.

## Reading the result

A score of 100 % is not the goal. Some mutants are equivalent: they do not change what the core does (for example a threshold `a < 2u` to `a <= 2u` where 2 cannot occur), and no test can kill them. Group the survivors by area of the code. Where a group shows behaviour that matters (the sound, the limits, the handling of NaN), add a test. Where it does not, write down why.

## Run time

The run time depends on how long the tests run, not on the size of the code: each mutant runs a test program from start to end. Mutants that make a test loop forever run until the timeout (120 s).

The code that Mull adds calls `getenv()` each time a mutation point runs, to find if the mutant is on. In a loop for each sample this makes a DSP test much slower: `superpos_core_test` takes 0.5 s in a plain build and 45 s in a Mull build. `getenv_cache.cpp` replaces `getenv()` in the test programs with one that keeps its results; the same test then takes 9 s. A SuperPos run with and without it gave the same 162 surviving mutants.

On 12 CPUs (2026-11-21): Pulsar (320 mutants) takes about 3 minutes, SuperPos (541 mutants) about 23 minutes. To make a run shorter, put the fast tests first in the `tests` list of the manifest: each program runs only the mutants that the programs before it did not kill.
