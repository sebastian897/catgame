#ifndef CATGAME_PUZZLE_PROGRESS_H
#define CATGAME_PUZZLE_PROGRESS_H

#include "puzzle_catalog.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Completed puzzles are remembered by catalog id plus a hash of the cell
 * layout. The hash means that if the catalog is deleted and regenerated (so
 * ids get reused for different puzzles) old progress is not applied to them. */
typedef struct PuzzleProgressRecord {
  uint32_t id;
  uint64_t layout_hash;
} PuzzleProgressRecord;

typedef struct PuzzleProgress {
  PuzzleProgressRecord* records;
  size_t count;
  size_t capacity;
} PuzzleProgress;

uint64_t PuzzleLayoutHash(const PuzzleData* puzzle);

/* A missing file is not an error (empty progress). An unreadable file or one
 * with a wrong header returns false and leaves *progress untouched. */
bool PuzzleProgressLoad(PuzzleProgress* progress, const char* path);
void PuzzleProgressFree(PuzzleProgress* progress);

bool PuzzleProgressIsComplete(const PuzzleProgress* progress, const PuzzleCatalogEntry* entry);

/* Records the puzzle in memory and appends it to the file immediately.
 * Returns false if the file write failed (the in-memory state is still updated). */
bool PuzzleProgressMarkComplete(PuzzleProgress* progress, const char* path,
                                const PuzzleCatalogEntry* entry);

/* Returns the catalog index of the next puzzle of the given difficulty slot
 * that comes after the entry with after_id (0 = start from the beginning),
 * wrapping around. Skips completed puzzles unless include_completed is set.
 * Returns -1 if there is none. */
int PuzzleProgressNextPuzzle(const PuzzleCatalog* catalog, const PuzzleProgress* progress,
                             int difficulty, uint32_t after_id, bool include_completed);

void PuzzleProgressCounts(const PuzzleCatalog* catalog, const PuzzleProgress* progress,
                          int difficulty, size_t* completed, size_t* total);

#endif
