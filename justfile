# Requires just 1.23.0 or later.
import 'just/loader.just'

# List available recipes
default:
    @just --list

# Fast check: the release UGens without the SuperPos fuzz test (libFuzzer 5 s for each target), against the CI commits of SuperCollider and SuperSonic, and the help pages
check:
    bash just/project/check.sh

# Build the loadable SuperCollider plugin into build/sc-plugin/isospin, then load and render it in scsynth and supernova
sc-plugin:
    bash just/project/sc-plugin.sh

# Link build/sc-plugin/isospin into your SuperCollider user extension folder
sc-install:
    bash just/project/sc-install.sh

# A/B render of two versions of a sound in NRT, with a comparison (see tools/ab/README.md)
ab config:
    bash tools/ab/ab.sh {{config}}

# A long run of the libFuzzer targets (default 600 s each) after the fast check; the corpus stays in build/fuzz
fuzz seconds="600":
    bash just/project/fuzz.sh {{seconds}}

# Mutation testing of one hand-written UGen with Mull in a throwaway container (see tools/mutation/README.md)
mutation name workers="":
    bash tools/mutation/mutation.sh {{name}} {{workers}}
