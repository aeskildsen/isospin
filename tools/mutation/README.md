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
3. Builds each test program of the UGen with the core sources and Mull's compiler plugin, and runs Mull on each program in the order of the manifest. The programs share a result cache: a mutant that one program kills stays killed, and the next program runs only the mutants that are still alive. A fuzz test (a test with `fuzz` in its name) gets 3000 sets as its first argument.

Only the core sources and the headers in the UGen folder are mutated.

## Results

In `build/mutation/<name>/`:

- `summary.txt`: the count of surviving mutants after all tests.
- `reports/<last test>.txt`: each surviving mutant, with file, line and change.
- `reports/<last test>.html`: the same as an interactive page (Mutation Testing Elements).
- `reports/<test>.*` and `logs/<test>.log` for each test program.

## Reading the result

A score of 100 % is not the goal. Some mutants are equivalent: they do not change what the core does (for example a threshold `a < 2u` to `a <= 2u` where 2 cannot occur), and no test can kill them. Group the survivors by area of the code. Where a group shows behaviour that matters (the sound, the limits, the handling of NaN), add a test. Where it does not, write down why.

## Run time

The run time depends on how long the tests run, not on the size of the code: each mutant runs a test program from start to end. On 12 CPUs, Pulsar (320 mutants, tests of a few seconds) takes about 7 minutes. SuperPos (541 mutants, a core test of about 45 s) took about 2.5 hours; nearly all of it is `superpos_core_test`. Mutants that make a test loop forever run until the timeout (120 s).
