#include "puzzle_progress.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROGRESS_HEADER "CATGAME_PROGRESS_V1\n"

uint64_t PuzzleLayoutHash(const PuzzleData* puzzle) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (size_t i = 0; i < sizeof(puzzle->cells); i++) {
    hash ^= puzzle->cells[i];
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

static bool HasRecord(const PuzzleProgress* progress, uint32_t id, uint64_t hash) {
  for (size_t i = 0; i < progress->count; i++)
    if (progress->records[i].id == id && progress->records[i].layout_hash == hash) return true;
  return false;
}

static bool AddRecord(PuzzleProgress* progress, uint32_t id, uint64_t hash) {
  if (progress->count == progress->capacity) {
    size_t next_capacity = progress->capacity == 0 ? 32 : progress->capacity * 2;
    PuzzleProgressRecord* next = realloc(progress->records, next_capacity * sizeof(*next));
    if (next == NULL) return false;
    progress->records = next;
    progress->capacity = next_capacity;
  }
  progress->records[progress->count++] = (PuzzleProgressRecord){id, hash};
  return true;
}

void PuzzleProgressFree(PuzzleProgress* progress) {
  if (progress == NULL) return;
  free(progress->records);
  *progress = (PuzzleProgress){0};
}

bool PuzzleProgressLoad(PuzzleProgress* progress, const char* path) {
  if (progress == NULL || path == NULL) return false;
  FILE* file = fopen(path, "r");
  if (file == NULL) {
    if (errno != ENOENT) return false;
    PuzzleProgressFree(progress);
    return true;
  }

  PuzzleProgress loaded = {0};
  char line[128];
  bool valid = true;
  if (fgets(line, sizeof(line), file) != NULL) {
    valid = strcmp(line, PROGRESS_HEADER) == 0;
    while (valid && fgets(line, sizeof(line), file) != NULL) {
      /* Malformed lines (e.g. a write cut short by a crash) are skipped so one
       * bad line never throws away the rest of the player's progress. */
      char* end = NULL;
      unsigned long id = strtoul(line, &end, 10);
      if (end == line || *end != ',' || id > UINT32_MAX) continue;
      const char* hash_text = end + 1;
      unsigned long long hash = strtoull(hash_text, &end, 16);
      if (end == hash_text || (*end != '\n' && *end != '\0')) continue;
      if (!HasRecord(&loaded, (uint32_t)id, (uint64_t)hash) &&
          !AddRecord(&loaded, (uint32_t)id, (uint64_t)hash))
        valid = false;
    }
  }
  if (ferror(file)) valid = false;
  fclose(file);
  if (!valid) {
    PuzzleProgressFree(&loaded);
    return false;
  }
  PuzzleProgressFree(progress);
  *progress = loaded;
  return true;
}

bool PuzzleProgressIsComplete(const PuzzleProgress* progress, const PuzzleCatalogEntry* entry) {
  if (progress == NULL || entry == NULL) return false;
  return HasRecord(progress, entry->id, PuzzleLayoutHash(&entry->puzzle));
}

bool PuzzleProgressMarkComplete(PuzzleProgress* progress, const char* path,
                                const PuzzleCatalogEntry* entry) {
  if (progress == NULL || path == NULL || entry == NULL) return false;
  uint64_t hash = PuzzleLayoutHash(&entry->puzzle);
  if (HasRecord(progress, entry->id, hash)) return true;
  if (!AddRecord(progress, entry->id, hash)) return false;

  FILE* file = fopen(path, "a+b");
  if (file == NULL) return false;
  bool success = fseek(file, 0, SEEK_END) == 0;
  long size = success ? ftell(file) : -1;
  if (size < 0) success = false;
  if (success && size == 0) {
    if (fputs(PROGRESS_HEADER, file) < 0) success = false;
  } else if (success) {
    /* If an earlier write was cut off mid-line, start this record on a new line. */
    int last = fseek(file, -1, SEEK_END) == 0 ? fgetc(file) : EOF;
    if (last == EOF || fseek(file, 0, SEEK_END) != 0)
      success = false;
    else if (last != '\n' && fputc('\n', file) == EOF)
      success = false;
  }
  if (success && fprintf(file, "%u,%016llx\n", (unsigned int)entry->id,
                         (unsigned long long)hash) < 0)
    success = false;
  if (success && fflush(file) != 0) success = false;
  if (fclose(file) != 0) success = false;
  return success;
}

int PuzzleProgressNextPuzzle(const PuzzleCatalog* catalog, const PuzzleProgress* progress,
                             int difficulty, uint32_t after_id, bool include_completed) {
  if (catalog == NULL || progress == NULL || catalog->count == 0 || difficulty < 0 ||
      difficulty >= PUZZLE_CATALOG_DIFFICULTY_COUNT)
    return -1;
  size_t start = 0;
  if (after_id != 0) {
    for (size_t i = 0; i < catalog->count; i++) {
      if (catalog->entries[i].id == after_id) {
        start = (i + 1) % catalog->count;
        break;
      }
    }
  }
  for (size_t offset = 0; offset < catalog->count; offset++) {
    size_t i = (start + offset) % catalog->count;
    const PuzzleCatalogEntry* entry = &catalog->entries[i];
    if (entry->target_options != PuzzleCatalogTargetOptions[difficulty]) continue;
    if (!include_completed && PuzzleProgressIsComplete(progress, entry)) continue;
    return (int)i;
  }
  return -1;
}

void PuzzleProgressCounts(const PuzzleCatalog* catalog, const PuzzleProgress* progress,
                          int difficulty, size_t* completed, size_t* total) {
  *completed = 0;
  *total = 0;
  if (catalog == NULL || progress == NULL || difficulty < 0 ||
      difficulty >= PUZZLE_CATALOG_DIFFICULTY_COUNT)
    return;
  for (size_t i = 0; i < catalog->count; i++) {
    const PuzzleCatalogEntry* entry = &catalog->entries[i];
    if (entry->target_options != PuzzleCatalogTargetOptions[difficulty]) continue;
    (*total)++;
    if (PuzzleProgressIsComplete(progress, entry)) (*completed)++;
  }
}
