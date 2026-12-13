#include "puzzle_progress.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      fprintf(stderr, "check failed (line %d): %s\n", __LINE__, #cond);   \
      failures++;                                                         \
    }                                                                     \
  } while (0)

static PuzzleCatalogEntry MakeEntry(uint32_t id, int difficulty, uint8_t variant) {
  PuzzleCatalogEntry entry = {0};
  entry.id = id;
  entry.target_options = PuzzleCatalogTargetOptions[difficulty];
  memset(entry.puzzle.cells, 1, sizeof(entry.puzzle.cells));
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    entry.puzzle.cells[color * PUZZLE_GRID_SIZE + color] = (uint8_t)(color + 1);
    entry.puzzle.solution_x[color] = (uint8_t)color;
    entry.puzzle.solution_y[color] = (uint8_t)color;
  }
  entry.puzzle.cells[8 * PUZZLE_GRID_SIZE] = variant;
  return entry;
}

int main(void) {
  const char* path = "build/puzzle_progress_test.txt";
  remove(path);

  /* ids 10..60; difficulty slot alternates 0,1,0,1,0,1 */
  PuzzleCatalog catalog = {0};
  catalog.entries = calloc(6, sizeof(*catalog.entries));
  catalog.count = catalog.capacity = 6;
  for (int i = 0; i < 6; i++)
    catalog.entries[i] = MakeEntry((uint32_t)(i + 1) * 10, i % 2, (uint8_t)(i + 1));

  PuzzleProgress progress = {0};
  CHECK(PuzzleProgressLoad(&progress, path) && progress.count == 0);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 0, false) == 0);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 1, 0, false) == 1);

  CHECK(PuzzleProgressMarkComplete(&progress, path, &catalog.entries[0]));
  CHECK(PuzzleProgressIsComplete(&progress, &catalog.entries[0]));
  CHECK(PuzzleProgressMarkComplete(&progress, path, &catalog.entries[0]));  /* idempotent */
  CHECK(progress.count == 1);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 0, false) == 2);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 30, false) == 4);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 50, false) == 2); /* wraps, skips done */

  size_t completed, total;
  PuzzleProgressCounts(&catalog, &progress, 0, &completed, &total);
  CHECK(completed == 1 && total == 3);

  CHECK(PuzzleProgressMarkComplete(&progress, path, &catalog.entries[2]));
  CHECK(PuzzleProgressMarkComplete(&progress, path, &catalog.entries[4]));
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 0, false) == -1);
  CHECK(PuzzleProgressNextPuzzle(&catalog, &progress, 0, 50, true) == 0);  /* replay mode */

  PuzzleProgress reloaded = {0};
  CHECK(PuzzleProgressLoad(&reloaded, path) && reloaded.count == 3);
  CHECK(PuzzleProgressIsComplete(&reloaded, &catalog.entries[0]));
  CHECK(PuzzleProgressIsComplete(&reloaded, &catalog.entries[2]));
  CHECK(PuzzleProgressIsComplete(&reloaded, &catalog.entries[4]));
  CHECK(!PuzzleProgressIsComplete(&reloaded, &catalog.entries[1]));

  /* same id but a different layout (regenerated catalog) must not count as done */
  PuzzleCatalogEntry changed = catalog.entries[0];
  changed.puzzle.cells[8 * PUZZLE_GRID_SIZE] = 9;
  CHECK(!PuzzleProgressIsComplete(&reloaded, &changed));

  /* a cut-off line is skipped and the next record still lands on its own line */
  FILE* file = fopen(path, "ab");
  CHECK(file != NULL);
  if (file != NULL) {
    fputs("garbage-with-no-newline", file);
    fclose(file);
  }
  CHECK(PuzzleProgressMarkComplete(&reloaded, path, &catalog.entries[1]));
  PuzzleProgress after_garbage = {0};
  CHECK(PuzzleProgressLoad(&after_garbage, path) && after_garbage.count == 4);
  CHECK(PuzzleProgressIsComplete(&after_garbage, &catalog.entries[1]));

  /* wrong header is rejected and leaves the target untouched */
  file = fopen(path, "w");
  CHECK(file != NULL);
  if (file != NULL) {
    fputs("NOT A PROGRESS FILE\n", file);
    fclose(file);
  }
  CHECK(!PuzzleProgressLoad(&after_garbage, path) && after_garbage.count == 4);

  PuzzleProgressFree(&progress);
  PuzzleProgressFree(&reloaded);
  PuzzleProgressFree(&after_garbage);
  free(catalog.entries);
  remove(path);
  if (failures == 0) puts("Puzzle progress checks passed.");
  return failures == 0 ? 0 : 1;
}
