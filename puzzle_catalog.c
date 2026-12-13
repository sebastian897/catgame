#include "puzzle_catalog.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const float PuzzleCatalogDifficultyScales[PUZZLE_CATALOG_DIFFICULTY_COUNT] = {
    0.0f, 0.1f, 0.25f, 0.5f, 0.75f};
const uint8_t PuzzleCatalogTargetOptions[PUZZLE_CATALOG_DIFFICULTY_COUNT] = {
    1, 2, 3, 5, 6};

static int DifficultyIndex(uint8_t target_options) {
  for (int i = 0; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++)
    if (PuzzleCatalogTargetOptions[i] == target_options) return i;
  return -1;
}

void PuzzleCatalogInit(PuzzleCatalog* catalog) {
  if (catalog != NULL) *catalog = (PuzzleCatalog){0};
}

void PuzzleCatalogFree(PuzzleCatalog* catalog) {
  if (catalog == NULL) return;
  free(catalog->entries);
  *catalog = (PuzzleCatalog){0};
}

bool PuzzleCatalogContainsCells(const PuzzleCatalog* catalog, const PuzzleData* puzzle) {
  if (catalog == NULL || puzzle == NULL) return false;
  for (size_t i = 0; i < catalog->count; i++) {
    if (memcmp(catalog->entries[i].puzzle.cells, puzzle->cells,
               sizeof(puzzle->cells)) == 0)
      return true;
  }
  return false;
}

static bool ParseUnsigned(const char** cursor, char delimiter, unsigned long maximum,
                          unsigned long* result) {
  char* end = NULL;
  unsigned long value = strtoul(*cursor, &end, 10);
  if (end == *cursor || value > maximum || *end != delimiter) return false;
  *cursor = end + 1;
  *result = value;
  return true;
}

static bool ParseCatalogRecord(char* line, PuzzleCatalogEntry* entry) {
  const char* cursor = line;
  unsigned long value = 0;
  if (!ParseUnsigned(&cursor, ',', UINT32_MAX, &value)) return false;
  entry->id = (uint32_t)value;
  if (!ParseUnsigned(&cursor, ',', UINT8_MAX, &value) || DifficultyIndex((uint8_t)value) < 0)
    return false;
  entry->target_options = (uint8_t)value;
  for (int i = 0; i < PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE; i++) {
    char cell = cursor[i];
    if (cell < '1' || cell > '9') return false;
    entry->puzzle.cells[i] = (uint8_t)(cell - '0');
  }
  cursor += PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE;
  if (*cursor++ != ',') return false;
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    char row = cursor[color * 2];
    char column = cursor[color * 2 + 1];
    if (row < '0' || row >= '0' + PUZZLE_GRID_SIZE ||
        column < '0' || column >= '0' + PUZZLE_GRID_SIZE)
      return false;
    entry->puzzle.solution_x[color] = (uint8_t)(row - '0');
    entry->puzzle.solution_y[color] = (uint8_t)(column - '0');
    if (entry->puzzle.cells[(row - '0') * PUZZLE_GRID_SIZE + (column - '0')] != color + 1)
      return false;
  }
  cursor += PUZZLE_GRID_SIZE * 2;
  if (*cursor == '\n') return cursor[1] == '\0';
  return *cursor == '\0';
}

bool PuzzleCatalogLoad(PuzzleCatalog* catalog, const char* path) {
  if (catalog == NULL || path == NULL) return false;
  FILE* file = fopen(path, "r");
  if (file == NULL) {
    if (errno != ENOENT) return false;
    PuzzleCatalogFree(catalog);
    return true;
  }

  PuzzleCatalog loaded = {0};
  char line[256];
  bool valid = fgets(line, sizeof(line), file) != NULL &&
               strcmp(line, "CATGAME_CATALOG_V1\n") == 0;
  while (valid && fgets(line, sizeof(line), file) != NULL) {
    PuzzleCatalogEntry entry = {0};
    if (!ParseCatalogRecord(line, &entry) || PuzzleCatalogContainsCells(&loaded, &entry.puzzle)) {
      valid = false;
      break;
    }
    for (size_t i = 0; i < loaded.count; i++) {
      if (loaded.entries[i].id == entry.id) valid = false;
    }
    if (!valid) break;
    if (loaded.count == loaded.capacity) {
      size_t next_capacity = loaded.capacity == 0 ? 32 : loaded.capacity * 2;
      PuzzleCatalogEntry* next_entries =
          realloc(loaded.entries, next_capacity * sizeof(*loaded.entries));
      if (next_entries == NULL) {
        valid = false;
        break;
      }
      loaded.entries = next_entries;
      loaded.capacity = next_capacity;
    }
    loaded.entries[loaded.count++] = entry;
  }
  if (ferror(file)) valid = false;
  fclose(file);
  if (!valid) {
    PuzzleCatalogFree(&loaded);
    return false;
  }
  PuzzleCatalogFree(catalog);
  *catalog = loaded;
  return true;
}

static bool WriteCatalogEntry(FILE* file, const PuzzleCatalogEntry* entry) {
  if (fprintf(file, "%u,%u,", entry->id, entry->target_options) < 0) return false;
  for (int i = 0; i < PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE; i++)
    if (fputc('0' + entry->puzzle.cells[i], file) == EOF) return false;
  if (fputc(',', file) == EOF) return false;
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    if (fputc('0' + entry->puzzle.solution_x[color], file) == EOF ||
        fputc('0' + entry->puzzle.solution_y[color], file) == EOF)
      return false;
  }
  return fputc('\n', file) != EOF;
}

bool PuzzleCatalogAppend(PuzzleCatalog* catalog, const char* path,
                         const PuzzleCatalogEntry* entry) {
  if (catalog == NULL || path == NULL || entry == NULL ||
      DifficultyIndex(entry->target_options) < 0 ||
      PuzzleCatalogContainsCells(catalog, &entry->puzzle))
    return false;
  for (size_t i = 0; i < catalog->count; i++)
    if (catalog->entries[i].id == entry->id) return false;
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    uint8_t x = entry->puzzle.solution_x[color];
    uint8_t y = entry->puzzle.solution_y[color];
    if (x >= PUZZLE_GRID_SIZE || y >= PUZZLE_GRID_SIZE ||
        entry->puzzle.cells[x * PUZZLE_GRID_SIZE + y] != color + 1)
      return false;
  }

  if (catalog->count == catalog->capacity) {
    size_t next_capacity = catalog->capacity == 0 ? 32 : catalog->capacity * 2;
    PuzzleCatalogEntry* next_entries =
        realloc(catalog->entries, next_capacity * sizeof(*catalog->entries));
    if (next_entries == NULL) return false;
    catalog->entries = next_entries;
    catalog->capacity = next_capacity;
  }

  FILE* file = fopen(path, "a+");
  if (file == NULL) return false;
  bool success = true;
  if (fseek(file, 0, SEEK_END) != 0) success = false;
  long file_size = success ? ftell(file) : -1;
  if (file_size < 0) success = false;
  if (success && file_size == 0 && fprintf(file, "CATGAME_CATALOG_V1\n") < 0)
    success = false;
  if (success && !WriteCatalogEntry(file, entry)) success = false;
  if (success && fflush(file) != 0) success = false;
  if (fclose(file) != 0) success = false;
  if (!success) return false;
  catalog->entries[catalog->count++] = *entry;
  return true;
}

void PuzzleCatalogDifficultyCounts(const PuzzleCatalog* catalog,
                                  size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT]) {
  memset(counts, 0, sizeof(size_t) * PUZZLE_CATALOG_DIFFICULTY_COUNT);
  if (catalog == NULL) return;
  for (size_t i = 0; i < catalog->count; i++) {
    int index = DifficultyIndex(catalog->entries[i].target_options);
    if (index >= 0) counts[index]++;
  }
}

int PuzzleCatalogLeastPopulatedDifficulty(
    const PuzzleCatalog* catalog, size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT]) {
  PuzzleCatalogDifficultyCounts(catalog, counts);
  int least = 0;
  for (int i = 1; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++)
    if (counts[i] < counts[least]) least = i;
  return least;
}

uint32_t PuzzleCatalogNextId(const PuzzleCatalog* catalog) {
  uint32_t next_id = 1;
  if (catalog == NULL) return next_id;
  for (size_t i = 0; i < catalog->count; i++)
    if (catalog->entries[i].id >= next_id) next_id = catalog->entries[i].id + 1;
  return next_id;
}
