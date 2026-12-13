#ifndef CATGAME_PUZZLE_CATALOG_H
#define CATGAME_PUZZLE_CATALOG_H

#include "puzzle.h"

#include <stddef.h>
#include <stdint.h>

#define PUZZLE_CATALOG_DIFFICULTY_COUNT 6

typedef struct PuzzleCatalogEntry {
  uint32_t id;
  uint8_t target_options;
  PuzzleData puzzle;
} PuzzleCatalogEntry;

typedef struct PuzzleCatalog {
  PuzzleCatalogEntry* entries;
  size_t count;
  size_t capacity;
} PuzzleCatalog;

extern const float PuzzleCatalogDifficultyScales[PUZZLE_CATALOG_DIFFICULTY_COUNT];
extern const uint8_t PuzzleCatalogTargetOptions[PUZZLE_CATALOG_DIFFICULTY_COUNT];

void PuzzleCatalogInit(PuzzleCatalog* catalog);
void PuzzleCatalogFree(PuzzleCatalog* catalog);
bool PuzzleCatalogLoad(PuzzleCatalog* catalog, const char* path);
bool PuzzleCatalogAppend(PuzzleCatalog* catalog, const char* path,
                         const PuzzleCatalogEntry* entry);
bool PuzzleCatalogContainsCells(const PuzzleCatalog* catalog, const PuzzleData* puzzle);
void PuzzleCatalogDifficultyCounts(const PuzzleCatalog* catalog,
                                  size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT]);
int PuzzleCatalogLeastPopulatedDifficulty(const PuzzleCatalog* catalog,
                                          size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT]);
uint32_t PuzzleCatalogNextId(const PuzzleCatalog* catalog);

#endif
