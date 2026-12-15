#!/bin/zsh
# Builds the Erratic tools next to v2: v2e (the solver with -DERRATIC: multiset decks, Flush House) and mkprob.
set -e
cd "${0:A:h}/.."
clang -O3 -mcpu=native -Wall -Wextra -DERRATIC -o v2e v2.c -lm
clang -O3 -mcpu=native -Wall -Wextra -o erratic/mkprob erratic/mkprob.c
echo "built v2e and erratic/mkprob"
