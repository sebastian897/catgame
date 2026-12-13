#define CATGAME_STATS_RUNNER
#include "catgame.c"
#include "puzzle_catalog.h"

#include <errno.h>
#include <signal.h>

static volatile sig_atomic_t stop_requested;

static void HandleStopSignal(int signal_number) {
  (void)signal_number;
  stop_requested = 1;
}

static bool ParsePositiveArgument(const char* text, unsigned long maximum,
                                  unsigned long* value) {
  char* end = NULL;
  errno = 0;
  unsigned long parsed = strtoul(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || parsed == 0 || parsed > maximum)
    return false;
  *value = parsed;
  return true;
}

static int SelectLeastPopulatedFrom(const size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT],
                                    int start_index) {
  size_t minimum = counts[0];
  for (int i = 1; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++)
    if (counts[i] < minimum) minimum = counts[i];
  for (int offset = 0; offset < PUZZLE_CATALOG_DIFFICULTY_COUNT; offset++) {
    int index = (start_index + offset) % PUZZLE_CATALOG_DIFFICULTY_COUNT;
    if (counts[index] == minimum) return index;
  }
  return 0;
}

static void CopyGridToPuzzle(const Grid* grid, PuzzleData* puzzle) {
  memcpy(puzzle->cells, grid->cells, sizeof(puzzle->cells));
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    puzzle->solution_x[color] = (uint8_t)grid->solution[color].x;
    puzzle->solution_y[color] = (uint8_t)grid->solution[color].y;
  }
}

int main(int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr,
            "usage: %s <catalog.csv> [--per-difficulty puzzle-count] [--budget branches] "
            "[--max-attempts attempts]\n"
            "Without --per-difficulty, keeps generating until interrupted.\n",
            argv[0]);
    return 2;
  }

  const char* catalog_path = argv[1];
  unsigned long per_difficulty_target = 0;
  unsigned long branch_budget = 10000;
  unsigned long max_attempts = 0;
  for (int argument = 2; argument < argc; argument++) {
    if (strcmp(argv[argument], "--per-difficulty") == 0 && argument + 1 < argc) {
      if (!ParsePositiveArgument(argv[++argument], 10000000, &per_difficulty_target)) {
        fprintf(stderr, "invalid per-difficulty puzzle count\n");
        return 2;
      }
    } else if (strcmp(argv[argument], "--budget") == 0 && argument + 1 < argc) {
      if (!ParsePositiveArgument(argv[++argument], 1000000, &branch_budget)) {
        fprintf(stderr, "invalid branch budget\n");
        return 2;
      }
    } else if (strcmp(argv[argument], "--max-attempts") == 0 && argument + 1 < argc) {
      if (!ParsePositiveArgument(argv[++argument], 100000000, &max_attempts)) {
        fprintf(stderr, "invalid maximum attempt count\n");
        return 2;
      }
    } else {
      fprintf(stderr, "unknown or incomplete option: %s\n", argv[argument]);
      return 2;
    }
  }

  PuzzleCatalog catalog = {0};
  if (!PuzzleCatalogLoad(&catalog, catalog_path)) {
    fprintf(stderr, "could not load catalog (invalid header, duplicate ID/layout, or unreadable file): %s\n",
            catalog_path);
    return 1;
  }

  signal(SIGINT, HandleStopSignal);
  signal(SIGTERM, HandleStopSignal);
  srand((unsigned int)time(NULL));
  size_t initial_count = catalog.count;
  size_t counts[PUZZLE_CATALOG_DIFFICULTY_COUNT];
  PuzzleCatalogDifficultyCounts(&catalog, counts);
  if (per_difficulty_target > 0) {
    for (int i = 0; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++) {
      if (counts[i] > per_difficulty_target) {
        fprintf(stderr, "catalog target %u already has %zu puzzles, above requested quota %lu\n",
                PuzzleCatalogTargetOptions[i], counts[i], per_difficulty_target);
        PuzzleCatalogFree(&catalog);
        return 2;
      }
    }
  }
  unsigned long attempts = 0;
  unsigned long duplicate_candidates = 0;
  unsigned long generation_failures = 0;
  int next_difficulty = 0;

  printf("generator running: %zu catalog puzzles; balancing %d difficulty levels\n",
         catalog.count, PUZZLE_CATALOG_DIFFICULTY_COUNT);
  for (int difficulty = 0; difficulty < PUZZLE_CATALOG_DIFFICULTY_COUNT; difficulty++)
    printf("  target %u: %zu puzzles\n", PuzzleCatalogTargetOptions[difficulty],
           counts[difficulty]);
  fflush(stdout);

  bool quota_reached = false;
  while (!stop_requested && !quota_reached &&
         (max_attempts == 0 || attempts < max_attempts)) {
    if (per_difficulty_target > 0) {
      quota_reached = true;
      for (int i = 0; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++)
        if (counts[i] < per_difficulty_target) quota_reached = false;
      if (quota_reached) break;
    }
    int difficulty_index = SelectLeastPopulatedFrom(counts, next_difficulty);
    next_difficulty = (difficulty_index + 1) % PUZZLE_CATALOG_DIFFICULTY_COUNT;
    float difficulty = PuzzleCatalogDifficultyScales[difficulty_index];
    attempts++;

    Grid generated_grid = {0};
    GenerationTrialResult trial = RunGenerationTrial(difficulty, (int)branch_budget,
                             true, true, true, &generated_grid);
    if (trial.status != GENERATION_SUCCESS) {
      generation_failures++;
      printf("attempt=%lu target=%u result=%s branches=%lu max_filled=%d\n", attempts,
             PuzzleCatalogTargetOptions[difficulty_index],
             GenerationTrialStatusName(trial.status), trial.search.branches_tried,
             trial.search.max_filled);
      fflush(stdout);
      continue;
    }

    PuzzleCatalogEntry entry = {0};
    entry.id = PuzzleCatalogNextId(&catalog);
    entry.target_options = trial.target_options;
    CopyGridToPuzzle(&generated_grid, &entry.puzzle);
    if (PuzzleCatalogContainsCells(&catalog, &entry.puzzle)) {
      duplicate_candidates++;
      printf("attempt=%lu target=%u duplicate layout; not appended\n", attempts,
             entry.target_options);
      fflush(stdout);
      continue;
    }
    if (!PuzzleCatalogAppend(&catalog, catalog_path, &entry)) {
      fprintf(stderr, "failed to append puzzle %u to %s\n", entry.id, catalog_path);
      PuzzleCatalogFree(&catalog);
      return 1;
    }
    counts[difficulty_index]++;
    printf("saved puzzle_id=%u target=%u counts=", entry.id, entry.target_options);
    for (int i = 0; i < PUZZLE_CATALOG_DIFFICULTY_COUNT; i++)
      printf("%s%u:%zu", i == 0 ? "" : " ", PuzzleCatalogTargetOptions[i], counts[i]);
    putchar('\n');
    fflush(stdout);
  }

  printf("stopped: attempts=%lu added=%zu generation_failures=%lu duplicates=%lu\n",
         attempts, catalog.count - initial_count, generation_failures, duplicate_candidates);
  if (per_difficulty_target > 0 && !quota_reached && !stop_requested)
    fprintf(stderr, "quota incomplete: attempt limit reached before all difficulties reached %lu\n",
            per_difficulty_target);
  PuzzleCatalogFree(&catalog);
  return 0;
}
