#define CATGAME_STATS_RUNNER
#include "catgame.c"

static bool ParsePositiveInt(const char* text, int maximum, int* value) {
  char* end = NULL;
  long parsed = strtol(text, &end, 10);
  if (end == text || *end != '\0' || parsed < 1 || parsed > maximum) return false;
  *value = (int)parsed;
  return true;
}

static bool RunBalanceComparison(float difficulty, int search_budget, int layout_count,
                                 const char* output_path) {
  const struct {
    const char* name;
    bool enforce_early_balance;
    bool prefer_small_regions;
  } policies[] = {{"balanced", true, true},
                  {"no_early_balance", false, true},
                  {"no_soft_preference", true, false},
                  {"fully_unbalanced", false, false},
                  {"hybrid", true, true}};
  FILE* output = fopen(output_path, "w");
  if (output == NULL) {
    perror(output_path);
    return false;
  }
  fputs("layout_seed,policy,difficulty,target_options,budget,remaining_budget,status,elapsed_ms,branches_tried,cache_hits,cache_inserts,recursive_calls,max_filled\n",
        output);

  int successes[ARRAY_LENGTH(policies)] = {0};
  int limits[ARRAY_LENGTH(policies)] = {0};
  double elapsed[ARRAY_LENGTH(policies)] = {0};
  for (int layout = 0; layout < layout_count; layout++) {
    unsigned int layout_seed = 0x6B1A5u + (unsigned int)(layout * 7919);
    for (int policy = 0; policy < (int)ARRAY_LENGTH(policies); policy++) {
      srand(layout_seed);
      GenerationTrialResult result = RunGenerationTrial(difficulty, search_budget,
          policies[policy].enforce_early_balance, policies[policy].prefer_small_regions,
          policy == 4, NULL);
      const char* policy_name = policies[policy].name;
      fprintf(output, "%u,%s,%.2f,%d,%d,%d,%s,%.3f,%lu,%lu,%lu,%lu,%d\n",
              layout_seed, policy_name, difficulty, result.target_options, search_budget,
              result.remaining_budget, GenerationTrialStatusName(result.status),
              result.elapsed_ms, result.search.branches_tried, result.search.cache_hits,
              result.search.cache_inserts, result.search.recursive_calls,
              result.search.max_filled);
      elapsed[policy] += result.elapsed_ms;
      if (result.status == GENERATION_SUCCESS)
        successes[policy]++;
      else if (result.status == GENERATION_SEARCH_LIMIT)
        limits[policy]++;
      printf("layout=%d policy=%s status=%s branches=%lu cache_hits=%lu max_filled=%d elapsed=%.3fms\n",
             layout + 1, policy_name, GenerationTrialStatusName(result.status),
             result.search.branches_tried, result.search.cache_hits,
             result.search.max_filled, result.elapsed_ms);
    }
  }
  bool wrote_all = fclose(output) == 0;
  printf("SUMMARY difficulty=%.2f layouts=%d", difficulty, layout_count);
  for (int policy = 0; policy < (int)ARRAY_LENGTH(policies); policy++)
    printf(" %s_success=%d %s_limits=%d %s_avg_ms=%.3f", policies[policy].name,
           successes[policy], policies[policy].name, limits[policy], policies[policy].name,
           elapsed[policy] / layout_count);
  putchar('\n');
  printf("wrote paired CSV: %s\n", output_path);
  return wrote_all;
}

int main(int argc, char** argv) {
  if (argc == 6 && strcmp(argv[1], "--ablate-region-balance") == 0) {
    char* difficulty_end = NULL;
    float difficulty = strtof(argv[2], &difficulty_end);
    int search_budget;
    int layout_count;
    if (difficulty_end == argv[2] || *difficulty_end != '\0' || difficulty < 0.0f ||
        difficulty > 1.0f || !ParsePositiveInt(argv[3], 1000000, &search_budget) ||
        !ParsePositiveInt(argv[4], 10000, &layout_count)) {
      fprintf(stderr,
              "usage: %s --ablate-region-balance <difficulty:0-1> <budget> <layouts> <output.csv>\n",
              argv[0]);
      return 2;
    }
    return RunBalanceComparison(difficulty, search_budget, layout_count, argv[5])
               ? 0
               : 1;
  }
  int trials_per_difficulty = 10;
  int search_budget = 10000;
  int layouts_per_trial = 32;
  const char* output_path = "generation_stats.csv";
  const char* puzzle_export_path = NULL;
  bool single_difficulty = false;
  float selected_difficulty = 0.0f;
  if (argc > 1 && !ParsePositiveInt(argv[1], 1000, &trials_per_difficulty)) {
    fprintf(stderr, "usage: %s [trials:1-1000] [budget:1-1000000] [output.csv] [difficulty:0-1|all] [layouts:1-10000]\n", argv[0]);
    return 2;
  }
  if (argc > 2 && !ParsePositiveInt(argv[2], 1000000, &search_budget)) {
    fprintf(stderr, "usage: %s [trials:1-1000] [budget:1-1000000] [output.csv] [difficulty:0-1|all] [layouts:1-10000]\n", argv[0]);
    return 2;
  }
  if (argc > 3) output_path = argv[3];
  if (argc > 4) {
    if (strcmp(argv[4], "all") != 0) {
      char* end = NULL;
      selected_difficulty = strtof(argv[4], &end);
      if (end == argv[4] || *end != '\0' || selected_difficulty < 0.0f ||
          selected_difficulty > 1.0f) {
        fprintf(stderr, "usage: %s [trials:1-1000] [budget:1-1000000] [output.csv] [difficulty:0-1|all] [layouts:1-10000]\n", argv[0]);
        return 2;
      }
      single_difficulty = true;
    }
  }
  if (argc > 5 && !ParsePositiveInt(argv[5], 10000, &layouts_per_trial)) {
    fprintf(stderr, "usage: %s [trials:1-1000] [budget:1-1000000] [output.csv] [difficulty:0-1|all] [layouts:1-10000]\n", argv[0]);
    return 2;
  }
  if (argc > 6) puzzle_export_path = argv[6];
  if (argc > 7) {
    fprintf(stderr, "usage: %s [trials:1-1000] [budget:1-1000000] [output.csv] [difficulty:0-1|all] [layouts:1-10000]\n", argv[0]);
    return 2;
  }

  FILE* output = fopen(output_path, "w");
  if (output == NULL) {
    perror(output_path);
    return 1;
  }
  fputs("difficulty,target_options,trial,layout,budget,remaining_budget,status,elapsed_ms,placement_nodes,recursive_calls,branches_tried,uniqueness_rejections,backtracks,uniqueness_solver_nodes,stranded_empty_prunes,unreachable_region_prunes,cache_hits,cache_inserts,cache_full,budget_cutoffs,max_filled\n", output);

  const float difficulties[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
  const int difficulty_count = single_difficulty ? 1 : (int)ARRAY_LENGTH(difficulties);
  srand(0x51A715);
  bool all_difficulties_succeeded = true;
  bool puzzle_exported = false;
  for (int difficulty_index = 0; difficulty_index < difficulty_count; difficulty_index++) {
    float difficulty = single_difficulty ? selected_difficulty : difficulties[difficulty_index];
    int successes = 0;
    int search_limits = 0;
    int exhausted = 0;
    int difficulty_mismatches = 0;
    int total_layouts = 0;
    double total_ms = 0.0;
    unsigned long total_uniqueness_solver_nodes = 0;
    for (int trial = 1; trial <= trials_per_difficulty; trial++) {
      bool trial_succeeded = false;
      double trial_elapsed_ms = 0.0;
      for (int layout = 1; layout <= layouts_per_trial && !trial_succeeded; layout++) {
        Grid successful_grid;
        GenerationTrialResult result = RunGenerationTrial(
          difficulty, search_budget, true, true, false,
            puzzle_export_path != NULL && !puzzle_exported ? &successful_grid : NULL);
        total_layouts++;
        trial_elapsed_ms += result.elapsed_ms;
        total_uniqueness_solver_nodes += result.search.uniqueness_solver_nodes;
        fprintf(output, "%.2f,%d,%d,%d,%d,%d,%s,%.3f,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%d\n",
                difficulty, result.target_options, trial, layout, search_budget,
                result.remaining_budget, GenerationTrialStatusName(result.status),
                result.elapsed_ms, result.placement_nodes, result.search.recursive_calls,
                result.search.branches_tried, result.search.uniqueness_rejections,
                result.search.backtracks, result.search.uniqueness_solver_nodes,
          result.search.stranded_empty_prunes,
          result.search.unreachable_region_prunes,
              result.search.cache_hits, result.search.cache_inserts,
              result.search.cache_full, result.search.budget_cutoffs,
                result.search.max_filled);
        if (result.status == GENERATION_SUCCESS) {
          trial_succeeded = true;
          successes++;
          total_ms += trial_elapsed_ms;
          if (puzzle_export_path != NULL && !puzzle_exported) {
            if (!SavePuzzleFile(&successful_grid, puzzle_export_path)) {
              perror(puzzle_export_path);
              fclose(output);
              return 1;
            }
            puzzle_exported = true;
            printf("exported playable puzzle: %s\n", puzzle_export_path);
          }
        } else if (result.status == GENERATION_SEARCH_LIMIT) {
          search_limits++;
        } else if (result.status == GENERATION_TREE_EXHAUSTED) {
          exhausted++;
        } else if (result.status == GENERATION_DIFFICULTY_MISMATCH) {
          difficulty_mismatches++;
        }
         printf("difficulty=%.2f trial=%d layout=%d status=%s branches=%lu cache_hits=%lu remaining=%d max_filled=%d elapsed=%.3fms\n",
               difficulty, trial, layout, GenerationTrialStatusName(result.status),
           result.search.branches_tried, result.search.cache_hits,
           result.remaining_budget,
               result.search.max_filled, result.elapsed_ms);
      }
    }
    double success_rate = 100.0 * successes / trials_per_difficulty;
    double average_success_ms = successes == 0 ? 0.0 : total_ms / successes;
            printf("SUMMARY difficulty=%.2f target_options=%d success=%d/%d (%.1f%%) layouts=%d search_limit_layouts=%d tree_exhausted_layouts=%d difficulty_mismatch_layouts=%d average_success_ms=%.3f avg_uniqueness_solver_nodes_per_layout=%lu\n",
           difficulty, GetTargetEasiestOptions(difficulty), successes,
              trials_per_difficulty, success_rate, total_layouts, search_limits, exhausted,
          difficulty_mismatches, average_success_ms,
              total_uniqueness_solver_nodes / (unsigned long)total_layouts);
    if (successes != trials_per_difficulty) all_difficulties_succeeded = false;
  }

  if (fclose(output) != 0) {
    perror(output_path);
    return 1;
  }
  printf("wrote CSV: %s\n", output_path);
  return all_difficulties_succeeded ? 0 : 1;
}
