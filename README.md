# blockgame

## Puzzle generator

Build the standalone generator with `cmake --build build --target catgame_gen`.
It appends puzzles to a persistent catalog, rejects duplicate cell layouts, and
always attempts a least-populated difficulty first. The configured target counts
are 1, 2, 3, 5, 6, and 8.

Generate a fixed quota for every difficulty:

```sh
./build/catgame_gen puzzles.catalog --per-difficulty 10
```

Run continuously, balancing the catalog as it grows, and stop with Ctrl+C:

```sh
./build/catgame_gen puzzles.catalog
```

Use `--budget 10000` to set the recursive branch budget per layout and
`--max-attempts 100` to stop after a bounded number of attempts. Failed or
duplicate candidates are not added and do not change difficulty counts. If a
difficulty cannot currently be generated, the requested equal quota remains
incomplete rather than being silently replaced by easier puzzles.