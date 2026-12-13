#include "puzzle_catalog.h"

#include <stdio.h>
#include <string.h>

int main(void) {
  const char* catalog_path = "build/puzzle_catalog_test.csv";
  const char* puzzle_path = "playable_puzzle.csv";
  remove(catalog_path);

  PuzzleData puzzle;
  if (!PuzzleLoadFile(&puzzle, puzzle_path)) {
    fprintf(stderr, "catalog test could not load fixture puzzle\n");
    return 1;
  }
  PuzzleCatalog catalog;
  PuzzleCatalogInit(&catalog);
  if (!PuzzleCatalogLoad(&catalog, catalog_path)) {
    fprintf(stderr, "catalog test could not initialize absent catalog\n");
    return 1;
  }

  int varied_cell = -1;
  for (int index = 0; index < PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE && varied_cell < 0; index++) {
    bool is_solution = false;
    for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
      if (puzzle.solution_x[color] * PUZZLE_GRID_SIZE + puzzle.solution_y[color] == index)
        is_solution = true;
    }
    if (!is_solution) varied_cell = index;
  }
  if (varied_cell < 0) {
    fprintf(stderr, "catalog test fixture has no non-solution tile\n");
    return 1;
  }
  uint8_t original_value = puzzle.cells[varied_cell];
  for (int difficulty = 0; difficulty < PUZZLE_CATALOG_DIFFICULTY_COUNT; difficulty++) {
    PuzzleCatalogEntry entry = {0};
    entry.id = (uint32_t)(difficulty + 1);
    entry.target_options = PuzzleCatalogTargetOptions[difficulty];
    entry.puzzle = puzzle;
    if (difficulty > 0)
      entry.puzzle.cells[varied_cell] =
          (uint8_t)((original_value + difficulty - 1) % PUZZLE_GRID_SIZE + 1);
    if (!PuzzleCatalogAppend(&catalog, catalog_path, &entry)) {
      fprintf(stderr, "catalog append failed at difficulty target %u\n",
              entry.target_options);
      PuzzleCatalogFree(&catalog);
      remove(catalog_path);
      return 1;
    }
  }

  size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT];
  int least = PuzzleCatalogLeastPopulatedDifficulty(&catalog, counts);
  for (int difficulty = 0; difficulty < PUZZLE_CATALOG_DIFFICULTY_COUNT; difficulty++) {
    if (counts[difficulty] != 1) {
      fprintf(stderr, "catalog difficulty counts are not balanced\n");
      PuzzleCatalogFree(&catalog);
      remove(catalog_path);
      return 1;
    }
  }
  if (least != 0) {
    fprintf(stderr, "catalog tie-breaking is not deterministic\n");
    PuzzleCatalogFree(&catalog);
    remove(catalog_path);
    return 1;
  }

  PuzzleCatalogEntry duplicate = {0};
  duplicate.id = 7;
  duplicate.target_options = PuzzleCatalogTargetOptions[0];
  duplicate.puzzle = puzzle;
  if (PuzzleCatalogAppend(&catalog, catalog_path, &duplicate)) {
    fprintf(stderr, "catalog accepted a duplicate puzzle layout\n");
    PuzzleCatalogFree(&catalog);
    remove(catalog_path);
    return 1;
  }

  PuzzleCatalog reloaded;
  PuzzleCatalogInit(&reloaded);
  if (!PuzzleCatalogLoad(&reloaded, catalog_path) || reloaded.count != catalog.count ||
      PuzzleCatalogNextId(&reloaded) != 7 ||
      PuzzleCatalogContainsCells(&reloaded, &puzzle) == false) {
    fprintf(stderr, "catalog persistence or duplicate index reload failed\n");
    PuzzleCatalogFree(&catalog);
    PuzzleCatalogFree(&reloaded);
    remove(catalog_path);
    return 1;
  }

  PuzzleCatalogFree(&catalog);
  PuzzleCatalogFree(&reloaded);
  remove(catalog_path);
  puts("Puzzle catalog dedupe, persistence, and balancing checks passed.");
  return 0;
}
