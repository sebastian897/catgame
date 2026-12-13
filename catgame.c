#include <raylib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "puzzle.h"
#include "puzzle_progress.h"
#include "puzzle_catalog.h"

#define ARRAY_LENGTH(x) (sizeof(x) / sizeof((x)[0]))
#define GRID_IDX(col, row) ((col) * grid_size + (row))

enum {
  grid_size = 9,
  placement_test_size = 8,
  fps = 60,
  max_a = 255,
  max_easiest_options = grid_size - 1
};

_Static_assert((int)grid_size == (int)PUZZLE_GRID_SIZE,
               "game grid must match puzzle file format");

const float window_size = 0.8f;
const float square_amount = 0.95f;
const float game_difficulty_scale = 0.5f;
int screen_width;
int screen_height;
int square_length;

#define EMPTY (Color){30, 30, 30, 255}
Color palette[] = {EMPTY, MAROON, ORANGE, DARKGREEN, DARKBLUE, DARKPURPLE, DARKBROWN,
                   RED,    GOLD,   LIME,   BLUE,      VIOLET,   BROWN,      PINK,
                   YELLOW, GREEN,  SKYBLUE, PURPLE,   BEIGE};

typedef struct ScreenPos {
  int x;
  int y;
} ScreenPos;

typedef struct PixelSize {
  int width;
  int height;
} PixelSize;

typedef struct GridPos {
  int x;
  int y;
} GridPos;

typedef struct Canvas {
  ScreenPos origin;
  PixelSize size;
  struct Canvas* next;
} Canvas;

typedef struct Grid {
  uint8_t cells[grid_size * grid_size];
  uint8_t colors[grid_size];
  GridPos circles[grid_size];
  GridPos solution[grid_size];
  GridPos pending_circle;
  bool has_pending_circle;
  bool crosses[grid_size * grid_size];
  int lives;
  Canvas canvas;
  Canvas lives_canvas;
} Grid;

typedef struct PlacementBitboard {
  uint8_t rows[placement_test_size];
  uint8_t columns[placement_test_size];
} PlacementBitboard;

typedef struct CandidateDomains {
  uint8_t rows[placement_test_size][placement_test_size];
} CandidateDomains;

typedef PuzzleCandidateDomains GridCandidateDomains;

typedef struct GridPlacementBitboard {
  uint16_t rows[grid_size];
  uint16_t columns[grid_size];
} GridPlacementBitboard;

typedef PuzzleSolverStats SearchTreeStats;

typedef struct GenerationSearchStats {
  unsigned long recursive_calls;
  unsigned long branches_tried;
  unsigned long uniqueness_rejections;
  unsigned long backtracks;
  unsigned long uniqueness_solver_nodes;
  unsigned long stranded_empty_prunes;
  unsigned long unreachable_region_prunes;
  unsigned long cache_hits;
  unsigned long cache_inserts;
  unsigned long cache_full;
  unsigned long budget_cutoffs;
  int max_filled;
} GenerationSearchStats;

typedef enum GenerationSearchStatus {
  GROW_SEARCH_FOUND,
  GROW_SEARCH_DEAD,
  GROW_SEARCH_LIMIT
} GenerationSearchStatus;

typedef struct GenerationCacheEntry {
  uint64_t hash;
  uint8_t cells[grid_size * grid_size];
  uint8_t easiest_color;
  uint8_t target_options;
  bool occupied;
} GenerationCacheEntry;

typedef struct GenerationSearchCache {
  GenerationCacheEntry* entries;
  size_t capacity;
} GenerationSearchCache;

Canvas screen_canvas = {0};

void ShiftCanvas(Canvas* head, ScreenPos offset) {
  for (Canvas* current = head; current != NULL; current = current->next) {
    current->origin.x += offset.x;
    current->origin.y += offset.y;
  }
}

Canvas* PrependCanvas(Canvas* head, Canvas* added) {
  added->next = head;
  return added;
}

PixelSize GetCanvasSize(const Canvas* canvas) {
  PixelSize max_size = {0};
  for (const Canvas* current = canvas; current != NULL; current = current->next) {
    PixelSize size = {current->size.width + current->origin.x - canvas->origin.x,
                      current->size.height + current->origin.y - canvas->origin.y};
    if (size.width > max_size.width) max_size.width = size.width;
    if (size.height > max_size.height) max_size.height = size.height;
  }
  return max_size;
}

void CenterCanvas(const Canvas* container, bool all_container_canvases, Canvas* target,
                  bool all_target_canvases, bool center_x, bool center_y) {
  PixelSize container_size = all_container_canvases ? GetCanvasSize(container) : container->size;
  PixelSize target_size = all_target_canvases ? GetCanvasSize(target) : target->size;
  ScreenPos offset = {center_x ? container->origin.x + (container_size.width - target_size.width) / 2 : 0,
                      center_y ? container->origin.y + (container_size.height - target_size.height) / 2 : 0};
  ShiftCanvas(target, offset);
}

Canvas* StackLeft(Canvas* left, Canvas* right) {
  int dx = right->origin.x - left->origin.x;
  int width = GetCanvasSize(left).width;
  for (Canvas* current = right; current != NULL; current = current->next) {
    current->origin.x += width - dx;
  }
  PrependCanvas(right, left);
  return left;
}

Canvas* StackAbove(Canvas* top, Canvas* bottom) {
  bottom->origin.y = top->origin.y + top->size.height;
  PrependCanvas(bottom, top);
  return top;
}

PixelSize GridToPixel(int width, int height) {
  return (PixelSize){width * square_length, height * square_length};
}

ScreenPos CanvasToScreen(GridPos pos, Canvas canvas) {
  return (ScreenPos){pos.x * square_length + canvas.origin.x,
                     pos.y * square_length + canvas.origin.y};
}

GridPos ScreenToGrid(ScreenPos pos, Canvas canvas) {
  int x = pos.x - canvas.origin.x;
  int y = pos.y - canvas.origin.y;
  if (x < 0 || y < 0 || x >= canvas.size.width || y >= canvas.size.height) return (GridPos){-1, -1};
  return (GridPos){x / square_length, y / square_length};
}

void ReCalc(void) {
#if defined(PLATFORM_ANDROID)
  int monitor_width = GetScreenWidth();
  int monitor_height = GetScreenHeight();
#else
  int monitor_width = GetMonitorWidth(GetCurrentMonitor()) * window_size;
  int monitor_height = GetMonitorHeight(GetCurrentMonitor()) * window_size;
#endif
  int max_square_width = monitor_width / grid_size;
  int max_square_height = monitor_height / (grid_size + 1);
  square_length = max_square_width < max_square_height ? max_square_width : max_square_height;
  screen_width = square_length * grid_size;
  screen_height = square_length * (grid_size + 1);
#if defined(PLATFORM_DESKTOP)
  SetWindowSize(screen_width, screen_height);
#endif
}

void PositionCanvases(Grid* grid) {
  grid->canvas = (Canvas){{0, 0}, GridToPixel(grid_size, grid_size), NULL};
  grid->lives_canvas = (Canvas){{0, 0}, GridToPixel(grid_size, 1), NULL};
  Canvas* game_canvas = StackAbove(&grid->lives_canvas, &grid->canvas);
  CenterCanvas(&screen_canvas, false, game_canvas, true, true, true);
}

bool IsValidCirclePosition(const GridPos placed[grid_size], int color, GridPos candidate) {
  for (int other_color = 0; other_color < grid_size; other_color++) {
    if (other_color == color || placed[other_color].x < 0) continue;
    GridPos other = placed[other_color];
    if (other.x == candidate.x || other.y == candidate.y) return false;
    if (abs(other.x - candidate.x) <= 1 && abs(other.y - candidate.y) <= 1) return false;
  }
  return true;
}

bool IsValidBitboardPlacement(const PlacementBitboard* board, GridPos candidate) {
  if (candidate.x < 0 || candidate.y < 0 || candidate.x >= placement_test_size ||
      candidate.y >= placement_test_size)
    return false;
  if (board->rows[candidate.x] != 0 || board->columns[candidate.y] != 0) return false;

  uint8_t neighbor_columns = (uint8_t)(1u << candidate.y);
  if (candidate.y > 0) neighbor_columns |= (uint8_t)(1u << (candidate.y - 1));
  if (candidate.y + 1 < placement_test_size)
    neighbor_columns |= (uint8_t)(1u << (candidate.y + 1));
  if (candidate.x > 0 && (board->rows[candidate.x - 1] & neighbor_columns) != 0) return false;
  if (candidate.x + 1 < placement_test_size &&
      (board->rows[candidate.x + 1] & neighbor_columns) != 0)
    return false;
  return true;
}

void PlaceBitboardCircle(PlacementBitboard* board, GridPos position) {
  board->rows[position.x] |= (uint8_t)(1u << position.y);
  board->columns[position.y] |= (uint8_t)(1u << position.x);
}

int CountCandidateSquares(const uint8_t rows[placement_test_size]) {
  int count = 0;
  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      if ((rows[row] & (uint8_t)(1u << column)) != 0) count++;
    }
  }
  return count;
}

void RemovePlacementConflicts(CandidateDomains* domains, int placed_color, GridPos position,
                              uint8_t assigned_colors) {
  uint8_t column_bit = (uint8_t)(1u << position.y);
  for (int color = 0; color < placement_test_size; color++) {
    if (color == placed_color || (assigned_colors & (uint8_t)(1u << color)) != 0) continue;
    for (int row = 0; row < placement_test_size; row++) {
      if (row == position.x) {
        domains->rows[color][row] = 0;
      } else {
        domains->rows[color][row] &= (uint8_t)~column_bit;
      }
    }
    if (position.x > 0 && position.y > 0)
      domains->rows[color][position.x - 1] &= (uint8_t)~(1u << (position.y - 1));
    if (position.x > 0 && position.y + 1 < placement_test_size)
      domains->rows[color][position.x - 1] &= (uint8_t)~(1u << (position.y + 1));
    if (position.x + 1 < placement_test_size && position.y > 0)
      domains->rows[color][position.x + 1] &= (uint8_t)~(1u << (position.y - 1));
    if (position.x + 1 < placement_test_size && position.y + 1 < placement_test_size)
      domains->rows[color][position.x + 1] &= (uint8_t)~(1u << (position.y + 1));
  }
}

bool SearchCandidateDomains(const CandidateDomains* domains, uint8_t assigned_colors,
                            GridPos placements[placement_test_size]) {
  int best_color = -1;
  int best_count = placement_test_size * placement_test_size + 1;
  for (int color = 0; color < placement_test_size; color++) {
    if ((assigned_colors & (uint8_t)(1u << color)) != 0) continue;
    int count = CountCandidateSquares(domains->rows[color]);
    if (count == 0) return false;
    if (count < best_count) {
      best_color = color;
      best_count = count;
    }
  }
  if (best_color < 0) return true;

  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      if ((domains->rows[best_color][row] & (uint8_t)(1u << column)) == 0) continue;
      CandidateDomains next_domains = *domains;
      GridPos position = {row, column};
      uint8_t next_assigned = assigned_colors | (uint8_t)(1u << best_color);
      RemovePlacementConflicts(&next_domains, best_color, position, next_assigned);
      placements[best_color] = position;
      if (SearchCandidateDomains(&next_domains, next_assigned, placements)) return true;
      placements[best_color] = (GridPos){-1, -1};
    }
  }
  return false;
}

int CountCandidateSolutions(const CandidateDomains* domains, uint8_t assigned_colors, int limit,
                            int depth, SearchTreeStats* stats) {
  stats->nodes++;
  if (depth > stats->deepest_level) stats->deepest_level = depth;

  int best_color = -1;
  int best_count = placement_test_size * placement_test_size + 1;
  for (int color = 0; color < placement_test_size; color++) {
    if ((assigned_colors & (uint8_t)(1u << color)) != 0) continue;
    int count = CountCandidateSquares(domains->rows[color]);
    if (count == 0) return 0;
    if (count < best_count) {
      best_color = color;
      best_count = count;
    }
  }
  if (best_color < 0) return 1;

  int solutions = 0;
  for (int row = 0; row < placement_test_size && solutions < limit; row++) {
    for (int column = 0; column < placement_test_size && solutions < limit; column++) {
      if ((domains->rows[best_color][row] & (uint8_t)(1u << column)) == 0) continue;
      CandidateDomains next_domains = *domains;
      GridPos position = {row, column};
      uint8_t next_assigned = assigned_colors | (uint8_t)(1u << best_color);
      RemovePlacementConflicts(&next_domains, best_color, position, next_assigned);
      int found = CountCandidateSolutions(&next_domains, next_assigned, limit - solutions,
                                          depth + 1, stats);
      if (found == 0) stats->rejected_branches++;
      solutions += found;
    }
  }
  return solutions;
}

int CountGridCandidateSquares(const uint16_t rows[grid_size]) {
  return PuzzleCountCandidateSquares(rows);
}

int GetGridMinimumCandidateCount(const GridCandidateDomains* domains, uint16_t assigned_colors) {
  return PuzzleMinimumCandidateCount(domains, assigned_colors);
}

void RemoveGridPlacementConflicts(GridCandidateDomains* domains, int placed_color,
                                  GridPos position, uint16_t assigned_colors) {
  PuzzleRemovePlacementConflicts(domains, placed_color,
                                 (PuzzlePosition){position.x, position.y}, assigned_colors);
}

int CountGridCandidateSolutions(const GridCandidateDomains* domains, uint16_t assigned_colors,
                                int limit, int depth, SearchTreeStats* stats) {
  return PuzzleCountCandidateSolutions(domains, assigned_colors, limit, depth, stats);
}

bool BuildGridCandidateDomains(const Grid* grid, GridCandidateDomains* domains,
                               uint16_t* assigned_colors) {
  PuzzleData puzzle = {0};
  PuzzlePosition placed[grid_size];
  memcpy(puzzle.cells, grid->cells, sizeof(puzzle.cells));
  for (int color = 0; color < grid_size; color++)
    placed[color] = (PuzzlePosition){grid->circles[color].x, grid->circles[color].y};
  return PuzzleBuildCandidateDomains(&puzzle, placed, domains, assigned_colors);
}

bool HasCompletionWithForcedCandidate(const Grid* grid, int color, GridPos candidate,
                                      SearchTreeStats* stats) {
  if (color < 0 || color >= grid_size || candidate.x < 0 || candidate.y < 0 ||
      candidate.x >= grid_size || candidate.y >= grid_size ||
      grid->cells[GRID_IDX(candidate.x, candidate.y)] != color + 1)
    return false;

  GridCandidateDomains domains;
  uint16_t assigned_colors;
  if (!BuildGridCandidateDomains(grid, &domains, &assigned_colors) ||
      (assigned_colors & (uint16_t)(1u << color)) != 0)
    return false;

  memset(domains.rows[color], 0, sizeof(domains.rows[color]));
  domains.rows[color][candidate.x] = (uint16_t)(1u << candidate.y);
  assigned_colors |= (uint16_t)(1u << color);
  RemoveGridPlacementConflicts(&domains, color, candidate, assigned_colors);
  return CountGridCandidateSolutions(&domains, assigned_colors, 1, 0, stats) > 0;
}

bool IsValidGridBitboardPlacement(const GridPlacementBitboard* board, GridPos candidate) {
  if (candidate.x < 0 || candidate.y < 0 || candidate.x >= grid_size ||
      candidate.y >= grid_size)
    return false;
  if (board->rows[candidate.x] != 0 || board->columns[candidate.y] != 0) return false;

  uint16_t neighbor_columns = (uint16_t)(1u << candidate.y);
  if (candidate.y > 0) neighbor_columns |= (uint16_t)(1u << (candidate.y - 1));
  if (candidate.y + 1 < grid_size)
    neighbor_columns |= (uint16_t)(1u << (candidate.y + 1));
  if (candidate.x > 0 && (board->rows[candidate.x - 1] & neighbor_columns) != 0) return false;
  if (candidate.x + 1 < grid_size &&
      (board->rows[candidate.x + 1] & neighbor_columns) != 0)
    return false;
  return true;
}

void PlaceGridBitboardCircle(GridPlacementBitboard* board, GridPos position) {
  board->rows[position.x] |= (uint16_t)(1u << position.y);
  board->columns[position.y] |= (uint16_t)(1u << position.x);
}

bool GenerateGridPlacementRecursive(int row, GridPlacementBitboard board,
                                    GridPos placements[grid_size], SearchTreeStats* stats) {
  stats->nodes++;
  if (row > stats->deepest_level) stats->deepest_level = row;
  if (row == grid_size) return true;

  int first_column = rand() % grid_size;
  for (int offset = 0; offset < grid_size; offset++) {
    GridPos candidate = {row, (first_column + offset) % grid_size};
    if (!IsValidGridBitboardPlacement(&board, candidate)) continue;
    GridPlacementBitboard next_board = board;
    PlaceGridBitboardCircle(&next_board, candidate);
    placements[row] = candidate;
    if (GenerateGridPlacementRecursive(row + 1, next_board, placements, stats)) return true;
    placements[row] = (GridPos){-1, -1};
    stats->rejected_branches++;
  }
  return false;
}

bool GrowUniqueGridColoring(Grid* grid, int color_counts[grid_size], int filled,
                            int target_easiest_options, int target_anchor_color,
                            int* search_budget,
                            SearchTreeStats* tree_stats,
                            SearchTreeStats* solver_stats) {
  tree_stats->nodes++;
  if (filled > tree_stats->deepest_level) tree_stats->deepest_level = filled;
  if (target_anchor_color < 0) {
    int anchor_colors[grid_size];
    int anchor_count = 0;
    int smallest_incomplete_region = grid_size * grid_size;
    for (int color = 0; color < grid_size; color++) {
      if (color_counts[color] < target_easiest_options &&
          color_counts[color] < smallest_incomplete_region)
        smallest_incomplete_region = color_counts[color];
    }
    if (smallest_incomplete_region == grid_size * grid_size) {
      for (int color = 0; color < grid_size; color++) {
        if (color_counts[color] == target_easiest_options)
          anchor_colors[anchor_count++] = color;
      }
      if (anchor_count == 0) return false;
      target_anchor_color = anchor_colors[rand() % anchor_count];
    }
  }
  if (filled == grid_size * grid_size) {
    GridCandidateDomains completed_domains;
    uint16_t assigned_colors;
    return target_anchor_color >= 0 &&
           color_counts[target_anchor_color] == target_easiest_options &&
           BuildGridCandidateDomains(grid, &completed_domains, &assigned_colors) &&
           GetGridMinimumCandidateCount(&completed_domains, assigned_colors) ==
               target_easiest_options;
  }
  if (*search_budget <= 0) return false;

  int smallest_incomplete_region = grid_size * grid_size;
  if (target_anchor_color < 0) {
    for (int color = 0; color < grid_size; color++) {
      if (color_counts[color] < target_easiest_options &&
          color_counts[color] < smallest_incomplete_region)
        smallest_incomplete_region = color_counts[color];
    }
  }

  int frontier_rows[grid_size * grid_size];
  int frontier_columns[grid_size * grid_size];
  bool frontier_colors[grid_size * grid_size][grid_size] = {{false}};
  int frontier_count = 0;
  int scan_start = rand() % (grid_size * grid_size);
  for (int offset = 0; offset < grid_size * grid_size; offset++) {
    int index = (scan_start + offset) % (grid_size * grid_size);
    int row = index / grid_size;
    int column = index % grid_size;
    if (grid->cells[GRID_IDX(row, column)] != 0) continue;

    bool adjacent_colors[grid_size] = {false};
    const GridPos neighbors[] = {{row - 1, column}, {row + 1, column},
                                 {row, column - 1}, {row, column + 1}};
    for (int n = 0; n < 4; n++) {
      GridPos neighbor = neighbors[n];
      if (neighbor.x >= 0 && neighbor.y >= 0 && neighbor.x < grid_size && neighbor.y < grid_size) {
        uint8_t cell = grid->cells[GRID_IDX(neighbor.x, neighbor.y)];
        if (cell > 0) adjacent_colors[cell - 1] = true;
      }
    }
    bool is_frontier = false;
    for (int color = 0; color < grid_size; color++) {
      if (adjacent_colors[color]) is_frontier = true;
    }
    if (!is_frontier) continue;
    frontier_rows[frontier_count] = row;
    frontier_columns[frontier_count] = column;
    memcpy(frontier_colors[frontier_count], adjacent_colors, sizeof(adjacent_colors));
    frontier_count++;
  }
  if (frontier_count == 0) return false;

  int first_frontier = rand() % frontier_count;
  for (int offset = 0; offset < frontier_count && *search_budget > 0; offset++) {
    int frontier = (first_frontier + offset) % frontier_count;
    int first_color = rand() % grid_size;
    for (int color_offset = 0; color_offset < grid_size && *search_budget > 0; color_offset++) {
      int color = (first_color + color_offset) % grid_size;
      if (!frontier_colors[frontier][color]) continue;
      if (target_anchor_color < 0) {
        if (color_counts[color] >= target_easiest_options ||
            color_counts[color] != smallest_incomplete_region)
          continue;
      } else if (color == target_anchor_color || color_counts[color] >= 18) {
        continue;
      }
      (*search_budget)--;
      int row = frontier_rows[frontier];
      int column = frontier_columns[frontier];
      grid->cells[GRID_IDX(row, column)] = (uint8_t)(color + 1);
      color_counts[color]++;

      GridCandidateDomains domains;
      uint16_t assigned_colors;
      SearchTreeStats branch_solver_stats = {0};
      bool domains_built = BuildGridCandidateDomains(grid, &domains, &assigned_colors);
      int minimum_options = domains_built
                ? GetGridMinimumCandidateCount(&domains, assigned_colors)
                : 0;
      bool unique_so_far = domains_built && minimum_options > 0 &&
               minimum_options <= target_easiest_options &&
               CountGridCandidateSolutions(&domains, assigned_colors, 2, 0,
                       &branch_solver_stats) == 1;
      solver_stats->nodes += branch_solver_stats.nodes;
      solver_stats->rejected_branches += branch_solver_stats.rejected_branches;
      if (branch_solver_stats.deepest_level > solver_stats->deepest_level)
        solver_stats->deepest_level = branch_solver_stats.deepest_level;
      if (unique_so_far && GrowUniqueGridColoring(grid, color_counts, filled + 1,
                     target_easiest_options, target_anchor_color,
                                                 search_budget, tree_stats, solver_stats))
        return true;

      tree_stats->rejected_branches++;
      color_counts[color]--;
      grid->cells[GRID_IDX(row, column)] = 0;
    }
  }
  return false;
}

bool GenerateUniqueGridWithMasks(Grid* result, int arrangement_limit, int growth_budget,
                                 int target_easiest_options,
                                 SearchTreeStats* placement_stats,
                                 SearchTreeStats* growth_stats,
                                 SearchTreeStats* solver_stats) {
  for (int arrangement = 0; arrangement < arrangement_limit; arrangement++) {
    Grid candidate = {0};
    GridPos placements[grid_size];
    for (int color = 0; color < grid_size; color++) {
      candidate.circles[color] = (GridPos){-1, -1};
      candidate.solution[color] = (GridPos){-1, -1};
      placements[color] = (GridPos){-1, -1};
    }
    GridPlacementBitboard board = {0};
    SearchTreeStats attempt_placement_stats = {0};
    if (!GenerateGridPlacementRecursive(0, board, placements, &attempt_placement_stats)) continue;
    placement_stats->nodes += attempt_placement_stats.nodes;
    placement_stats->rejected_branches += attempt_placement_stats.rejected_branches;
    if (attempt_placement_stats.deepest_level > placement_stats->deepest_level)
      placement_stats->deepest_level = attempt_placement_stats.deepest_level;

    int color_counts[grid_size] = {0};
    for (int color = 0; color < grid_size; color++) {
      GridPos position = placements[color];
      candidate.solution[color] = position;
      candidate.cells[GRID_IDX(position.x, position.y)] = (uint8_t)(color + 1);
      color_counts[color] = 1;
    }
    GridCandidateDomains domains;
    uint16_t assigned_colors;
    SearchTreeStats initial_solver_stats = {0};
    if (!BuildGridCandidateDomains(&candidate, &domains, &assigned_colors) ||
        CountGridCandidateSolutions(&domains, assigned_colors, 2, 0, &initial_solver_stats) != 1)
      continue;
    solver_stats->nodes += initial_solver_stats.nodes;

    int attempt_budget = growth_budget;
    SearchTreeStats attempt_growth_stats = {0};
    if (GrowUniqueGridColoring(&candidate, color_counts, grid_size, target_easiest_options, -1,
                   &attempt_budget,
                               &attempt_growth_stats, solver_stats)) {
      *result = candidate;
      growth_stats->nodes += attempt_growth_stats.nodes;
      growth_stats->rejected_branches += attempt_growth_stats.rejected_branches;
      if (attempt_growth_stats.deepest_level > growth_stats->deepest_level)
        growth_stats->deepest_level = attempt_growth_stats.deepest_level;
      return true;
    }
    growth_stats->nodes += attempt_growth_stats.nodes;
    growth_stats->rejected_branches += attempt_growth_stats.rejected_branches;
    if (attempt_growth_stats.deepest_level > growth_stats->deepest_level)
      growth_stats->deepest_level = attempt_growth_stats.deepest_level;
  }
  return false;
}

void BuildCandidateDomains(const uint8_t cells[placement_test_size][placement_test_size],
                           CandidateDomains* domains) {
  memset(domains, 0, sizeof(*domains));
  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      int color = cells[row][column];
      if (color < placement_test_size)
        domains->rows[color][row] |= (uint8_t)(1u << column);
    }
  }
}

bool GeneratePlacementRecursive(int row, PlacementBitboard board,
                                 GridPos placements[placement_test_size], SearchTreeStats* stats) {
  stats->nodes++;
  if (row > stats->deepest_level) stats->deepest_level = row;
  if (row == placement_test_size) return true;

  int first_column = rand() % placement_test_size;
  for (int offset = 0; offset < placement_test_size; offset++) {
    GridPos candidate = {row, (first_column + offset) % placement_test_size};
    if (!IsValidBitboardPlacement(&board, candidate)) continue;
    PlacementBitboard next_board = board;
    PlaceBitboardCircle(&next_board, candidate);
    placements[row] = candidate;
    if (GeneratePlacementRecursive(row + 1, next_board, placements, stats)) return true;
    placements[row] = (GridPos){-1, -1};
    stats->rejected_branches++;
  }
  return false;
}

bool FindSolution(const Grid* grid, int color, GridPos placed[grid_size]) {
  if (color == grid_size) return true;
  if (placed[color].x >= 0) return FindSolution(grid, color + 1, placed);
  int start = rand() % (grid_size * grid_size);
  for (int offset = 0; offset < grid_size * grid_size; offset++) {
    int index = (start + offset) % (grid_size * grid_size);
    GridPos candidate = {index / grid_size, index % grid_size};
    if (grid->cells[GRID_IDX(candidate.x, candidate.y)] != color + 1 ||
        !IsValidCirclePosition(placed, color, candidate))
      continue;
    placed[color] = candidate;
    if (FindSolution(grid, color + 1, placed)) return true;
    placed[color] = (GridPos){-1, -1};
  }
  return false;
}

int CountSolutionsReference(const Grid* grid, GridPos placed[grid_size], int limit) {
  int best_color = -1;
  GridPos best_candidates[grid_size * grid_size];
  int best_count = grid_size * grid_size + 1;

  for (int color = 0; color < grid_size; color++) {
    if (placed[color].x >= 0) continue;
    GridPos candidates[grid_size * grid_size];
    int candidate_count = 0;
    for (int x = 0; x < grid_size; x++) {
      for (int y = 0; y < grid_size; y++) {
        GridPos candidate = {x, y};
        if (grid->cells[GRID_IDX(x, y)] == color + 1 &&
            IsValidCirclePosition(placed, color, candidate))
          candidates[candidate_count++] = candidate;
      }
    }
    if (candidate_count == 0) return 0;
    if (candidate_count < best_count) {
      best_color = color;
      best_count = candidate_count;
      memcpy(best_candidates, candidates, candidate_count * sizeof(GridPos));
    }
  }

  if (best_color < 0) return 1;
  int solutions = 0;
  for (int i = 0; i < best_count && solutions < limit; i++) {
    placed[best_color] = best_candidates[i];
    solutions += CountSolutionsReference(grid, placed, limit - solutions);
    placed[best_color] = (GridPos){-1, -1};
  }
  return solutions;
}

int CountSolutions(const Grid* grid, const GridPos placed[grid_size], int limit) {
  if (limit <= 0) return 0;
  Grid solver_grid = *grid;
  memcpy(solver_grid.circles, placed, sizeof(solver_grid.circles));

  GridCandidateDomains domains;
  uint16_t assigned_colors;
  if (!BuildGridCandidateDomains(&solver_grid, &domains, &assigned_colors)) return 0;
  SearchTreeStats stats = {0};
  return CountGridCandidateSolutions(&domains, assigned_colors, limit, 0, &stats);
}

int GetEasiestCircleOptionCount(const Grid* grid) {
  int easiest_count = grid_size * grid_size + 1;
  for (int color = 0; color < grid_size; color++) {
    if (grid->circles[color].x >= 0) continue;
    int options = 0;
    for (int x = 0; x < grid_size; x++) {
      for (int y = 0; y < grid_size; y++) {
        GridPos candidate = {x, y};
        if (grid->cells[GRID_IDX(x, y)] == color + 1 &&
            IsValidCirclePosition(grid->circles, color, candidate))
          options++;
      }
    }
    if (options < easiest_count) easiest_count = options;
  }
  return easiest_count == grid_size * grid_size + 1 ? 0 : easiest_count;
}

int GetTargetEasiestOptions(float difficulty_scale) {
  if (difficulty_scale < 0.0f) difficulty_scale = 0.0f;
  if (difficulty_scale > 1.0f) difficulty_scale = 1.0f;
  return 1 + (int)(difficulty_scale * (max_easiest_options - 1) + 0.5f);
}

bool GenerateSolution(int color, GridPos placed[grid_size]) {
  if (color == grid_size) return true;
  int start = rand() % (grid_size * grid_size);
  for (int offset = 0; offset < grid_size * grid_size; offset++) {
    int index = (start + offset) % (grid_size * grid_size);
    GridPos candidate = {index / grid_size, index % grid_size};
    if (!IsValidCirclePosition(placed, color, candidate)) continue;
    placed[color] = candidate;
    if (GenerateSolution(color + 1, placed)) return true;
    placed[color] = (GridPos){-1, -1};
  }
  return false;
}

typedef struct GrowthOption {
  int x;
  int y;
  int color;
} GrowthOption;

bool GrowFromKnownSolution(Grid* grid, const GridPos solution[grid_size], int easiest_color,
                           int target_easiest_options) {
  int color_counts[grid_size] = {0};
  for (int color = 0; color < grid_size; color++) {
    GridPos seed = solution[color];
    grid->cells[GRID_IDX(seed.x, seed.y)] = color + 1;
    color_counts[color] = 1;
  }

  for (int color = 0; color < grid_size; color++) {
    while (color_counts[color] < target_easiest_options) {
      GrowthOption options[grid_size * grid_size];
      int option_count = 0;
      for (int x = 0; x < grid_size; x++) {
        for (int y = 0; y < grid_size; y++) {
          if (grid->cells[GRID_IDX(x, y)] != 0) continue;
          const GridPos neighbors[] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
          for (int n = 0; n < 4; n++) {
            GridPos neighbor = neighbors[n];
            if (neighbor.x >= 0 && neighbor.y >= 0 && neighbor.x < grid_size && neighbor.y < grid_size &&
                grid->cells[GRID_IDX(neighbor.x, neighbor.y)] == color + 1) {
              options[option_count++] = (GrowthOption){x, y, color};
              break;
            }
          }
        }
      }
      if (option_count == 0) return false;
      GrowthOption selected = options[rand() % option_count];
      grid->cells[GRID_IDX(selected.x, selected.y)] = selected.color + 1;
      color_counts[selected.color]++;
    }
  }

  int filled = grid_size;
  for (int color = 0; color < grid_size; color++) filled += color_counts[color] - 1;
  while (filled < grid_size * grid_size) {
    GrowthOption options[grid_size * grid_size * 4];
    int option_count = 0;
    for (int x = 0; x < grid_size; x++) {
      for (int y = 0; y < grid_size; y++) {
        if (grid->cells[GRID_IDX(x, y)] != 0) continue;
        bool adjacent_colors[grid_size] = {false};
        const GridPos neighbors[] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (int n = 0; n < 4; n++) {
          GridPos neighbor = neighbors[n];
          if (neighbor.x >= 0 && neighbor.y >= 0 && neighbor.x < grid_size && neighbor.y < grid_size) {
            int adjacent_color = grid->cells[GRID_IDX(neighbor.x, neighbor.y)] - 1;
            if (adjacent_color >= 0) adjacent_colors[adjacent_color] = true;
          }
        }
        for (int color = 0; color < grid_size; color++) {
          if (adjacent_colors[color] && color_counts[color] < 18 &&
              (color != easiest_color || color_counts[color] < target_easiest_options))
            options[option_count++] = (GrowthOption){x, y, color};
        }
      }
    }
    if (option_count == 0) return false;

    int smallest_region = grid_size * grid_size;
    for (int i = 0; i < option_count; i++) {
      if (color_counts[options[i].color] < smallest_region)
        smallest_region = color_counts[options[i].color];
    }
    GrowthOption smallest_options[grid_size * grid_size * 4];
    int smallest_count = 0;
    for (int i = 0; i < option_count; i++) {
      if (color_counts[options[i].color] == smallest_region)
        smallest_options[smallest_count++] = options[i];
    }
    GrowthOption selected = smallest_options[rand() % smallest_count];
    grid->cells[GRID_IDX(selected.x, selected.y)] = selected.color + 1;
    color_counts[selected.color]++;
    filled++;
  }
  return true;
}

bool HasStrandedEmptyComponent(const Grid* grid, const int color_counts[grid_size],
                               int easiest_color, int target_easiest_options) {
  bool visited[grid_size][grid_size] = {{false}};
  for (int start_x = 0; start_x < grid_size; start_x++) {
    for (int start_y = 0; start_y < grid_size; start_y++) {
      if (grid->cells[GRID_IDX(start_x, start_y)] != 0 || visited[start_x][start_y]) continue;
      GridPos queue[grid_size * grid_size];
      int queue_start = 0;
      int queue_end = 0;
      bool touches_growable_color = false;
      queue[queue_end++] = (GridPos){start_x, start_y};
      visited[start_x][start_y] = true;
      while (queue_start < queue_end) {
        GridPos current = queue[queue_start++];
        const GridPos neighbors[] = {{current.x - 1, current.y}, {current.x + 1, current.y},
                                     {current.x, current.y - 1}, {current.x, current.y + 1}};
        for (int i = 0; i < 4; i++) {
          GridPos neighbor = neighbors[i];
          if (neighbor.x < 0 || neighbor.y < 0 || neighbor.x >= grid_size ||
              neighbor.y >= grid_size)
            continue;
          if (grid->cells[GRID_IDX(neighbor.x, neighbor.y)] != 0) {
            int color = grid->cells[GRID_IDX(neighbor.x, neighbor.y)] - 1;
            if (color_counts[color] < 18 &&
                (color != easiest_color || color_counts[color] < target_easiest_options))
              touches_growable_color = true;
          } else if (!visited[neighbor.x][neighbor.y]) {
            visited[neighbor.x][neighbor.y] = true;
            queue[queue_end++] = neighbor;
          }
        }
      }
      if (!touches_growable_color) return true;
    }
  }
  return false;
}

bool HasGrowthRoomForSmallRegions(const Grid* grid, const int color_counts[grid_size],
                                  int target_size) {
  for (int color = 0; color < grid_size; color++) {
    if (color_counts[color] >= target_size) continue;
    bool can_grow = false;
    for (int x = 0; x < grid_size && !can_grow; x++) {
      for (int y = 0; y < grid_size && !can_grow; y++) {
        if (grid->cells[GRID_IDX(x, y)] != color + 1) continue;
        const GridPos neighbors[] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (int i = 0; i < 4; i++) {
          GridPos neighbor = neighbors[i];
          if (neighbor.x >= 0 && neighbor.y >= 0 && neighbor.x < grid_size &&
              neighbor.y < grid_size && grid->cells[GRID_IDX(neighbor.x, neighbor.y)] == 0) {
            can_grow = true;
            break;
          }
        }
      }
    }
    if (!can_grow) return false;
  }
  return true;
}

uint64_t HashGenerationState(const Grid* grid, int easiest_color, int target_options) {
  uint64_t hash = UINT64_C(1469598103934665603);
  for (int index = 0; index < grid_size * grid_size; index++) {
    hash ^= grid->cells[index];
    hash *= UINT64_C(1099511628211);
  }
  hash ^= (uint8_t)easiest_color;
  hash *= UINT64_C(1099511628211);
  hash ^= (uint8_t)target_options;
  hash *= UINT64_C(1099511628211);
  return hash;
}

bool IsKnownDeadGenerationState(const GenerationSearchCache* cache, const Grid* grid,
                                int easiest_color, int target_options, uint64_t hash) {
  if (cache->entries == NULL) return false;
  size_t slot = (size_t)hash & (cache->capacity - 1);
  for (size_t probe = 0; probe < cache->capacity; probe++) {
    const GenerationCacheEntry* entry = &cache->entries[slot];
    if (!entry->occupied) return false;
    if (entry->hash == hash && entry->easiest_color == easiest_color &&
        entry->target_options == target_options &&
        memcmp(entry->cells, grid->cells, sizeof(entry->cells)) == 0)
      return true;
    slot = (slot + 1) & (cache->capacity - 1);
  }
  return false;
}

void RememberDeadGenerationState(GenerationSearchCache* cache, const Grid* grid,
                                 int easiest_color, int target_options, uint64_t hash,
                                 GenerationSearchStats* stats) {
  if (cache->entries == NULL) return;
  size_t slot = (size_t)hash & (cache->capacity - 1);
  for (size_t probe = 0; probe < cache->capacity; probe++) {
    GenerationCacheEntry* entry = &cache->entries[slot];
    if (!entry->occupied) {
      entry->hash = hash;
      memcpy(entry->cells, grid->cells, sizeof(entry->cells));
      entry->easiest_color = (uint8_t)easiest_color;
      entry->target_options = (uint8_t)target_options;
      entry->occupied = true;
      stats->cache_inserts++;
      return;
    }
    if (entry->hash == hash && entry->easiest_color == easiest_color &&
        entry->target_options == target_options &&
        memcmp(entry->cells, grid->cells, sizeof(entry->cells)) == 0)
      return;
    slot = (slot + 1) & (cache->capacity - 1);
  }
  stats->cache_full++;
}

GenerationSearchStatus GrowUniqueColorRegionsRecursive(
  Grid* grid, int color_counts[grid_size], int easiest_color, int target_easiest_options,
  bool enforce_early_balance, bool prefer_small_regions, int* search_budget,
  GenerationSearchStats* stats,
  GenerationSearchCache* cache) {
  int filled = 0;
  stats->recursive_calls++;
  bool target_sizes_reached = true;
  for (int color = 0; color < grid_size; color++) {
    filled += color_counts[color];
    if (color_counts[color] < target_easiest_options) target_sizes_reached = false;
  }
  if (filled > stats->max_filled) stats->max_filled = filled;
  if (filled == grid_size * grid_size) return GROW_SEARCH_FOUND;
  uint64_t state_hash = HashGenerationState(grid, easiest_color, target_easiest_options);
  if (IsKnownDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                 state_hash)) {
    stats->cache_hits++;
    return GROW_SEARCH_DEAD;
  }
  if (HasStrandedEmptyComponent(grid, color_counts, easiest_color, target_easiest_options)) {
    stats->stranded_empty_prunes++;
    RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                state_hash, stats);
    return GROW_SEARCH_DEAD;
  }
  if (!HasGrowthRoomForSmallRegions(grid, color_counts, target_easiest_options)) {
    stats->unreachable_region_prunes++;
    RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                state_hash, stats);
    return GROW_SEARCH_DEAD;
  }

  GrowthOption options[grid_size * grid_size * 4];
  uint8_t cell_option_counts[grid_size][grid_size] = {{0}};
  int option_count = 0;
  int smallest_region = grid_size * grid_size;
  if (!target_sizes_reached) {
    for (int color = 0; color < grid_size; color++) {
      if (color_counts[color] < target_easiest_options &&
          color_counts[color] < smallest_region)
        smallest_region = color_counts[color];
    }
  }

  for (int x = 0; x < grid_size; x++) {
    for (int y = 0; y < grid_size; y++) {
      if (grid->cells[GRID_IDX(x, y)] != 0) continue;
      bool adjacent_colors[grid_size] = {false};
      const GridPos neighbors[] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
      for (int n = 0; n < 4; n++) {
        GridPos neighbor = neighbors[n];
        if (neighbor.x < 0 || neighbor.y < 0 || neighbor.x >= grid_size || neighbor.y >= grid_size)
          continue;
        int adjacent_color = grid->cells[GRID_IDX(neighbor.x, neighbor.y)] - 1;
        if (adjacent_color >= 0) adjacent_colors[adjacent_color] = true;
      }
      for (int color = 0; color < grid_size; color++) {
        if (!adjacent_colors[color]) continue;
        if (!target_sizes_reached) {
            if ((!enforce_early_balance || color_counts[color] == smallest_region) &&
              color_counts[color] < target_easiest_options) {
            options[option_count++] = (GrowthOption){x, y, color};
            cell_option_counts[x][y]++;
          }
        } else if ((color != easiest_color || color_counts[color] < target_easiest_options) &&
             color_counts[color] < 18) {
          options[option_count++] = (GrowthOption){x, y, color};
          cell_option_counts[x][y]++;
        }
      }
    }
  }

  if (option_count == 0) {
    RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                state_hash, stats);
    return GROW_SEARCH_DEAD;
  }

  while (option_count > 0 && *search_budget > 0) {
    int smallest_frontier_count = grid_size + 1;
    for (int i = 0; i < option_count; i++) {
      int frontier_count = cell_option_counts[options[i].x][options[i].y];
      if (frontier_count < smallest_frontier_count) smallest_frontier_count = frontier_count;
    }
    int choices[grid_size * grid_size * 4];
    int choice_count = 0;
    for (int i = 0; i < option_count; i++) {
      if (cell_option_counts[options[i].x][options[i].y] == smallest_frontier_count)
        choices[choice_count++] = i;
    }
    int smallest_choice_region = grid_size * grid_size;
    for (int i = 0; i < choice_count; i++) {
      int color_count = color_counts[options[choices[i]].color];
      if (color_count < smallest_choice_region) smallest_choice_region = color_count;
    }
    int balanced_choices[grid_size * grid_size * 4];
    int balanced_count = 0;
    for (int i = 0; i < choice_count; i++) {
      int choice = choices[i];
      if (color_counts[options[choice].color] == smallest_choice_region)
        balanced_choices[balanced_count++] = choice;
    }
    int selected_index = prefer_small_regions ? balanced_choices[rand() % balanced_count]
                          : choices[rand() % choice_count];
    GrowthOption selected = options[selected_index];
    cell_option_counts[selected.x][selected.y]--;
    options[selected_index] = options[--option_count];
    grid->cells[GRID_IDX(selected.x, selected.y)] = selected.color + 1;
    uint64_t child_hash = HashGenerationState(grid, easiest_color, target_easiest_options);
    if (IsKnownDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                   child_hash)) {
      stats->cache_hits++;
      grid->cells[GRID_IDX(selected.x, selected.y)] = 0;
      continue;
    }
    (*search_budget)--;
    stats->branches_tried++;

    SearchTreeStats uniqueness_stats = {0};
    bool creates_alternative = HasCompletionWithForcedCandidate(
      grid, selected.color, (GridPos){selected.x, selected.y}, &uniqueness_stats);
    stats->uniqueness_solver_nodes += uniqueness_stats.nodes;
    if (!creates_alternative) {
      color_counts[selected.color]++;
      bool viable = !HasStrandedEmptyComponent(grid, color_counts, easiest_color,
                       target_easiest_options) &&
                    HasGrowthRoomForSmallRegions(grid, color_counts, target_easiest_options);
        GenerationSearchStatus child_status =
          viable ? GrowUniqueColorRegionsRecursive(grid, color_counts, easiest_color,
                               target_easiest_options, enforce_early_balance,
                               prefer_small_regions, search_budget,
                               stats, cache)
               : GROW_SEARCH_DEAD;
             if (child_status == GROW_SEARCH_FOUND) return GROW_SEARCH_FOUND;
      if (!viable) {
        if (HasStrandedEmptyComponent(grid, color_counts, easiest_color,
                    target_easiest_options))
          stats->stranded_empty_prunes++;
        else
          stats->unreachable_region_prunes++;
        RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                    child_hash, stats);
      }
      color_counts[selected.color]--;
      stats->backtracks++;
      if (child_status == GROW_SEARCH_LIMIT) {
        grid->cells[GRID_IDX(selected.x, selected.y)] = 0;
        return GROW_SEARCH_LIMIT;
      }
    } else {
      stats->uniqueness_rejections++;
      RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                                  child_hash, stats);
    }
    grid->cells[GRID_IDX(selected.x, selected.y)] = 0;
  }
  if (option_count > 0 && *search_budget <= 0) {
    stats->budget_cutoffs++;
    return GROW_SEARCH_LIMIT;
  }
  RememberDeadGenerationState(cache, grid, easiest_color, target_easiest_options,
                              state_hash, stats);
  return GROW_SEARCH_DEAD;
}

bool GrowUniqueColorRegions(Grid* grid, const GridPos solution[grid_size], int easiest_color,
                            int target_easiest_options, bool enforce_early_balance,
                            bool prefer_small_regions, int search_budget,
                            GenerationSearchStats* stats, int* remaining_budget) {
  int color_counts[grid_size] = {0};
  for (int color = 0; color < grid_size; color++) {
    GridPos seed = solution[color];
    grid->cells[GRID_IDX(seed.x, seed.y)] = color + 1;
    color_counts[color] = 1;
  }
  GenerationSearchCache cache = {0};
  cache.capacity = 16384;
  cache.entries = calloc(cache.capacity, sizeof(*cache.entries));
  GenerationSearchStatus status = GrowUniqueColorRegionsRecursive(
      grid, color_counts, easiest_color, target_easiest_options, enforce_early_balance,
      prefer_small_regions, &search_budget, stats, &cache);
  free(cache.entries);
  if (remaining_budget != NULL) *remaining_budget = search_budget;
  return status == GROW_SEARCH_FOUND;
}

void AddGenerationSearchStats(GenerationSearchStats* total,
                              const GenerationSearchStats* added) {
  total->recursive_calls += added->recursive_calls;
  total->branches_tried += added->branches_tried;
  total->uniqueness_rejections += added->uniqueness_rejections;
  total->backtracks += added->backtracks;
  total->uniqueness_solver_nodes += added->uniqueness_solver_nodes;
  total->stranded_empty_prunes += added->stranded_empty_prunes;
  total->unreachable_region_prunes += added->unreachable_region_prunes;
  total->cache_hits += added->cache_hits;
  total->cache_inserts += added->cache_inserts;
  total->cache_full += added->cache_full;
  total->budget_cutoffs += added->budget_cutoffs;
  if (added->max_filled > total->max_filled) total->max_filled = added->max_filled;
}

void SeedColorRegions(Grid* grid, const GridPos solution[grid_size],
                      int color_counts[grid_size]) {
  memset(grid->cells, 0, sizeof(grid->cells));
  for (int color = 0; color < grid_size; color++) {
    GridPos seed = solution[color];
    grid->cells[GRID_IDX(seed.x, seed.y)] = (uint8_t)(color + 1);
    color_counts[color] = 1;
  }
}

bool GrowUniqueColorRegionsHybrid(Grid* grid, const GridPos solution[grid_size],
                                  int easiest_color, int target_easiest_options,
                                  int search_budget, GenerationSearchStats* stats,
                                  int* remaining_budget) {
  int color_counts[grid_size] = {0};
  SeedColorRegions(grid, solution, color_counts);
  int balanced_budget = search_budget / 10;
  if (balanced_budget == 0 && search_budget > 0) balanced_budget = 1;
  int balanced_remaining = balanced_budget;
  GenerationSearchStats balanced_stats = {0};
  GenerationSearchCache balanced_cache = {0};
  balanced_cache.capacity = 16384;
  balanced_cache.entries = calloc(balanced_cache.capacity, sizeof(*balanced_cache.entries));
  GenerationSearchStatus balanced_status = GrowUniqueColorRegionsRecursive(
      grid, color_counts, easiest_color, target_easiest_options, true, true,
      &balanced_remaining, &balanced_stats, &balanced_cache);
  free(balanced_cache.entries);
  AddGenerationSearchStats(stats, &balanced_stats);
  if (balanced_status == GROW_SEARCH_FOUND) {
    if (remaining_budget != NULL) *remaining_budget = search_budget - (balanced_budget - balanced_remaining);
    return true;
  }

  int spent_balanced = balanced_budget - balanced_remaining;
  int relaxed_budget = search_budget - spent_balanced;
  SeedColorRegions(grid, solution, color_counts);
  GenerationSearchStats relaxed_stats = {0};
  GenerationSearchCache relaxed_cache = {0};
  relaxed_cache.capacity = 16384;
  relaxed_cache.entries = calloc(relaxed_cache.capacity, sizeof(*relaxed_cache.entries));
  GenerationSearchStatus relaxed_status = GrowUniqueColorRegionsRecursive(
      grid, color_counts, easiest_color, target_easiest_options, false, true,
      &relaxed_budget, &relaxed_stats, &relaxed_cache);
  free(relaxed_cache.entries);
  AddGenerationSearchStats(stats, &relaxed_stats);
  if (remaining_budget != NULL) *remaining_budget = relaxed_budget;
  return relaxed_status == GROW_SEARCH_FOUND;
}

bool BuildSolvableGridLegacy(Grid* grid, float difficulty_scale) {
  uint8_t available_colors[ARRAY_LENGTH(palette) - 1];
  for (int i = 0; i < (int)ARRAY_LENGTH(available_colors); i++) available_colors[i] = i + 1;

  for (int i = (int)ARRAY_LENGTH(available_colors) - 1; i > 0; i--) {
    int swap_index = rand() % (i + 1);
    uint8_t temp = available_colors[i];
    available_colors[i] = available_colors[swap_index];
    available_colors[swap_index] = temp;
  }
  memcpy(grid->colors, available_colors, sizeof(grid->colors));

  int target_easiest_options = GetTargetEasiestOptions(difficulty_scale);
  bool generated = false;
  clock_t generation_started = clock();
  for (int attempt = 0; attempt < 10000 && !generated; attempt++) {
    GridPos solution[grid_size];
    for (int color = 0; color < grid_size; color++) solution[color] = (GridPos){-1, -1};
    if (!GenerateSolution(0, solution)) continue;
    memset(grid->cells, 0, sizeof(grid->cells));
    int easiest_color = rand() % grid_size;
    if (!GrowFromKnownSolution(grid, solution, easiest_color, target_easiest_options)) continue;
    for (int color = 0; color < grid_size; color++) grid->circles[color] = (GridPos){-1, -1};
    if (GetEasiestCircleOptionCount(grid) != target_easiest_options) continue;
    GridPos placements[grid_size];
    for (int color = 0; color < grid_size; color++) placements[color] = (GridPos){-1, -1};
    if (CountSolutions(grid, placements, 2) != 1) continue;
    memcpy(grid->solution, solution, sizeof(grid->solution));
    generated = true;
  }
  if (generated) {
    double milliseconds = 1000.0 * (double)(clock() - generation_started) / CLOCKS_PER_SEC;
    fprintf(stderr, "board generated in %.2f ms\n", milliseconds);
  }
  if (!generated) return false;
  memset(grid->crosses, 0, sizeof(grid->crosses));
  grid->has_pending_circle = false;
  grid->pending_circle = (GridPos){-1, -1};
  grid->lives = 3;
  return true;
}

bool BuildSolvableGrid(Grid* grid, float difficulty_scale) {
  uint8_t available_colors[ARRAY_LENGTH(palette) - 1];
  for (int i = 0; i < (int)ARRAY_LENGTH(available_colors); i++) available_colors[i] = i + 1;

  for (int i = (int)ARRAY_LENGTH(available_colors) - 1; i > 0; i--) {
    int swap_index = rand() % (i + 1);
    uint8_t temp = available_colors[i];
    available_colors[i] = available_colors[swap_index];
    available_colors[swap_index] = temp;
  }

  Grid generated_grid = {0};
  int target_easiest_options = GetTargetEasiestOptions(difficulty_scale);
  clock_t generation_started = clock();
  bool generated = false;
  int generation_attempt = 0;
  for (; generation_attempt < 128 && !generated; generation_attempt++) {
    Grid candidate = {0};
    GridPos solution[grid_size];
    for (int color = 0; color < grid_size; color++) {
      candidate.circles[color] = (GridPos){-1, -1};
      candidate.solution[color] = (GridPos){-1, -1};
      solution[color] = (GridPos){-1, -1};
    }
    GridPlacementBitboard placement_board = {0};
    SearchTreeStats placement_stats = {0};
    if (!GenerateGridPlacementRecursive(0, placement_board, solution, &placement_stats)) continue;
    int easiest_color = rand() % grid_size;
    GenerationSearchStats generation_stats = {0};
    if (!GrowUniqueColorRegionsHybrid(&candidate, solution, easiest_color,
                     target_easiest_options, 10000, &generation_stats, NULL))
      continue;
    memcpy(candidate.solution, solution, sizeof(candidate.solution));
    if (GetEasiestCircleOptionCount(&candidate) != target_easiest_options) continue;
    GridPos unplaced[grid_size];
    for (int color = 0; color < grid_size; color++) unplaced[color] = (GridPos){-1, -1};
    if (CountSolutions(&candidate, unplaced, 2) != 1) continue;
    generated_grid = candidate;
    generated = true;
  }
  if (!generated) return false;

  memcpy(grid->cells, generated_grid.cells, sizeof(grid->cells));
  memcpy(grid->colors, available_colors, sizeof(grid->colors));
  memcpy(grid->solution, generated_grid.solution, sizeof(grid->solution));
  for (int color = 0; color < grid_size; color++) grid->circles[color] = (GridPos){-1, -1};
  memset(grid->crosses, 0, sizeof(grid->crosses));
  grid->has_pending_circle = false;
  grid->pending_circle = (GridPos){-1, -1};
  grid->lives = 3;

  double milliseconds = 1000.0 * (double)(clock() - generation_started) / CLOCKS_PER_SEC;
  fprintf(stderr, "recursive mask board generated in %.2f ms (attempts=%d)\n", milliseconds,
          generation_attempt);
  return true;
}

typedef enum GenerationTrialStatus {
  GENERATION_SUCCESS,
  GENERATION_SEARCH_LIMIT,
  GENERATION_TREE_EXHAUSTED,
  GENERATION_DIFFICULTY_MISMATCH,
  GENERATION_MASK_NOT_UNIQUE,
  GENERATION_SOLVER_MISMATCH,
  GENERATION_PLACEMENT_FAILED
} GenerationTrialStatus;

typedef struct GenerationTrialResult {
  GenerationTrialStatus status;
  int target_options;
  int remaining_budget;
  double elapsed_ms;
  GenerationSearchStats search;
  unsigned long placement_nodes;
} GenerationTrialResult;

const char* GenerationTrialStatusName(GenerationTrialStatus status) {
  switch (status) {
    case GENERATION_SUCCESS: return "success";
    case GENERATION_SEARCH_LIMIT: return "search_limit";
    case GENERATION_TREE_EXHAUSTED: return "tree_exhausted";
    case GENERATION_DIFFICULTY_MISMATCH: return "difficulty_mismatch";
    case GENERATION_MASK_NOT_UNIQUE: return "mask_not_unique";
    case GENERATION_SOLVER_MISMATCH: return "solver_mismatch";
    case GENERATION_PLACEMENT_FAILED: return "placement_failed";
  }
  return "unknown";
}

GenerationTrialResult RunGenerationTrial(float difficulty_scale, int search_budget,
                                         bool enforce_early_balance,
                                         bool prefer_small_regions,
                                         bool hybrid,
                                         Grid* successful_grid) {
  GenerationTrialResult result = {0};
  result.status = GENERATION_PLACEMENT_FAILED;
  result.target_options = GetTargetEasiestOptions(difficulty_scale);
  result.remaining_budget = search_budget;
  clock_t started = clock();

  Grid grid = {0};
  GridPos solution[grid_size];
  for (int color = 0; color < grid_size; color++) {
    grid.circles[color] = (GridPos){-1, -1};
    grid.solution[color] = (GridPos){-1, -1};
    solution[color] = (GridPos){-1, -1};
  }
  SearchTreeStats placement_stats = {0};
  GridPlacementBitboard placement_board = {0};
  if (!GenerateGridPlacementRecursive(0, placement_board, solution, &placement_stats)) {
    result.elapsed_ms = 1000.0 * (double)(clock() - started) / CLOCKS_PER_SEC;
    return result;
  }
  result.placement_nodes = placement_stats.nodes;
  memcpy(grid.solution, solution, sizeof(grid.solution));

  int easiest_color = rand() % grid_size;
  bool grew = hybrid
                  ? GrowUniqueColorRegionsHybrid(&grid, solution, easiest_color,
                                                 result.target_options, search_budget,
                                                 &result.search, &result.remaining_budget)
                  : GrowUniqueColorRegions(&grid, solution, easiest_color,
                                           result.target_options, enforce_early_balance,
                                           prefer_small_regions, search_budget, &result.search,
                                           &result.remaining_budget);
  if (!grew) {
    result.status = result.search.budget_cutoffs > 0 ? GENERATION_SEARCH_LIMIT
                             : GENERATION_TREE_EXHAUSTED;
    result.elapsed_ms = 1000.0 * (double)(clock() - started) / CLOCKS_PER_SEC;
    return result;
  }

  if (GetEasiestCircleOptionCount(&grid) != result.target_options) {
    result.status = GENERATION_DIFFICULTY_MISMATCH;
    result.elapsed_ms = 1000.0 * (double)(clock() - started) / CLOCKS_PER_SEC;
    return result;
  }
  GridPos unplaced[grid_size];
  for (int color = 0; color < grid_size; color++) unplaced[color] = (GridPos){-1, -1};
  int mask_solutions = CountSolutions(&grid, unplaced, 2);
  int reference_solutions = CountSolutionsReference(&grid, unplaced, 2);
  if (mask_solutions != 1) {
    result.status = GENERATION_MASK_NOT_UNIQUE;
  } else if (reference_solutions != mask_solutions) {
    result.status = GENERATION_SOLVER_MISMATCH;
  } else {
    result.status = GENERATION_SUCCESS;
  }
  if (result.status == GENERATION_SUCCESS && successful_grid != NULL) *successful_grid = grid;
  result.elapsed_ms = 1000.0 * (double)(clock() - started) / CLOCKS_PER_SEC;
  return result;
}

bool SavePuzzleFile(const Grid* grid, const char* path) {
  PuzzleData puzzle = {0};
  memcpy(puzzle.cells, grid->cells, sizeof(puzzle.cells));
  for (int color = 0; color < grid_size; color++) {
    puzzle.solution_x[color] = (uint8_t)grid->solution[color].x;
    puzzle.solution_y[color] = (uint8_t)grid->solution[color].y;
  }
  return PuzzleSaveFile(&puzzle, path);
}

bool LoadPuzzleData(Grid* grid, const PuzzleData* source) {
  PuzzleData puzzle = *source;
  Grid loaded = {0};
    memcpy(loaded.cells, puzzle.cells, sizeof(loaded.cells));
  for (int color = 0; color < grid_size; color++) {
    loaded.circles[color] = (GridPos){-1, -1};
    loaded.colors[color] = (uint8_t)(color + 1);
    loaded.solution[color] = (GridPos){puzzle.solution_x[color], puzzle.solution_y[color]};
  }
  loaded.pending_circle = (GridPos){-1, -1};
  loaded.lives = 3;
  memcpy(grid->cells, loaded.cells, sizeof(grid->cells));
  memcpy(grid->colors, loaded.colors, sizeof(grid->colors));
  memcpy(grid->circles, loaded.circles, sizeof(grid->circles));
  memcpy(grid->solution, loaded.solution, sizeof(grid->solution));
  memcpy(grid->crosses, loaded.crosses, sizeof(grid->crosses));
  grid->pending_circle = loaded.pending_circle;
  grid->has_pending_circle = false;
  grid->lives = loaded.lives;
  return true;
}

bool LoadPuzzleFile(Grid* grid, const char* path) {
  PuzzleData puzzle;
  if (!PuzzleLoadFile(&puzzle, path)) return false;
  return LoadPuzzleData(grid, &puzzle);
}

void DrawGameGrid(const Grid* grid, bool show_answer) {
  for (int x = 0; x < grid_size; x++) {
    for (int y = 0; y < grid_size; y++) {
      ScreenPos pos = CanvasToScreen((GridPos){x, y}, grid->canvas);
      Rectangle tile = {pos.x, pos.y, square_length * square_amount, square_length * square_amount};
      DrawRectangleRec(tile, palette[grid->colors[grid->cells[GRID_IDX(x, y)] - 1]]);
      if (!show_answer && grid->crosses[GRID_IDX(x, y)]) {
        int inset = square_length / 4;
        int left = pos.x + inset;
        int right = pos.x + square_length - inset;
        int top = pos.y + inset;
        int bottom = pos.y + square_length - inset;
        DrawLineEx((Vector2){left, top}, (Vector2){right, bottom}, square_length / 12.0f, BLACK);
        DrawLineEx((Vector2){right, top}, (Vector2){left, bottom}, square_length / 12.0f, BLACK);
      }
      int color = grid->cells[GRID_IDX(x, y)] - 1;
      bool has_circle = show_answer ? grid->solution[color].x == x && grid->solution[color].y == y
                : grid->circles[color].x == x && grid->circles[color].y == y;
      if (has_circle) {
        Vector2 center = {pos.x + square_length / 2.0f, pos.y + square_length / 2.0f};
        DrawCircleV(center, square_length * 0.29f, (Color){245, 245, 245, max_a});
        DrawCircleLines((int)center.x, (int)center.y, square_length * 0.29f, (Color){25, 25, 25, max_a});
      }
        if (!show_answer && grid->has_pending_circle && grid->pending_circle.x == x &&
          grid->pending_circle.y == y) {
        Vector2 center = {pos.x + square_length / 2.0f, pos.y + square_length / 2.0f};
        DrawCircleV(center, square_length * 0.29f, (Color){245, 245, 245, 105});
        DrawCircleLines((int)center.x, (int)center.y, square_length * 0.29f,
                        (Color){25, 25, 25, 105});
      }
    }
  }
}

bool IsComplete(const Grid* grid) {
  for (int color = 0; color < grid_size; color++) {
    if (grid->circles[color].x < 0) return false;
  }
  return true;
}

void ToggleCross(Grid* grid, GridPos pos) {
  if (pos.x < 0 || pos.y < 0 || IsComplete(grid) || grid->lives <= 0) return;
  grid->crosses[GRID_IDX(pos.x, pos.y)] = !grid->crosses[GRID_IDX(pos.x, pos.y)];
}

void SetCross(Grid* grid, GridPos pos, bool marked) {
  if (pos.x < 0 || pos.y < 0 || pos.x >= grid_size || pos.y >= grid_size || IsComplete(grid) ||
      grid->lives <= 0)
    return;
  grid->crosses[GRID_IDX(pos.x, pos.y)] = marked;
}

void PlaceCircle(Grid* grid, GridPos pos) {
  if (pos.x < 0 || pos.y < 0 || IsComplete(grid) || grid->lives <= 0) return;
  int color = grid->cells[GRID_IDX(pos.x, pos.y)] - 1;
  if (grid->circles[color].x >= 0 || grid->solution[color].x != pos.x ||
      grid->solution[color].y != pos.y || !IsValidCirclePosition(grid->circles, color, pos)) {
    grid->lives--;
    return;
  }

  GridPos proposed[grid_size];
  memcpy(proposed, grid->circles, sizeof(proposed));
  proposed[color] = pos;
  if (!FindSolution(grid, 0, proposed)) {
    grid->lives--;
    return;
  }

  grid->circles[color] = pos;
  grid->crosses[GRID_IDX(pos.x, pos.y)] = false;
}

void HandleCircleClick(Grid* grid, GridPos pos) {
  if (pos.x < 0 || pos.y < 0 || IsComplete(grid) || grid->lives <= 0) {
    grid->has_pending_circle = false;
    return;
  }
  if (grid->has_pending_circle && grid->pending_circle.x == pos.x && grid->pending_circle.y == pos.y) {
    PlaceCircle(grid, pos);
    grid->has_pending_circle = false;
    return;
  }
  grid->pending_circle = pos;
  grid->has_pending_circle = true;
}

bool TestPlacementBitboard(void) {
  const GridPos expected_placements[placement_test_size] = {
      {0, 0}, {1, 4}, {2, 7}, {3, 5}, {4, 2}, {5, 6}, {6, 1}, {7, 3}};
  const GridPos center = {3, 3};
  for (int row_offset = -1; row_offset <= 1; row_offset++) {
    for (int column_offset = -1; column_offset <= 1; column_offset++) {
      if (row_offset == 0 && column_offset == 0) continue;
      PlacementBitboard neighbor_board = {0};
      GridPos neighbor_placed[grid_size];
      for (int color = 0; color < grid_size; color++) neighbor_placed[color] = (GridPos){-1, -1};
      neighbor_placed[0] = center;
      PlaceBitboardCircle(&neighbor_board, center);
      GridPos neighbor = {center.x + row_offset, center.y + column_offset};
      if (IsValidBitboardPlacement(&neighbor_board, neighbor) ||
          IsValidCirclePosition(neighbor_placed, 1, neighbor)) {
        fprintf(stderr, "8x8 touching-neighbor check failed at (%d, %d)\n", neighbor.x,
                neighbor.y);
        return false;
      }
    }
  }

  PlacementBitboard nearby_board = {0};
  GridPos nearby_placed[grid_size];
  for (int color = 0; color < grid_size; color++) nearby_placed[color] = (GridPos){-1, -1};
  nearby_placed[0] = center;
  PlaceBitboardCircle(&nearby_board, center);
  const GridPos non_touching[] = {{1, 1}, {1, 2}, {2, 1}};
  for (int i = 0; i < (int)ARRAY_LENGTH(non_touching); i++) {
    if (!IsValidBitboardPlacement(&nearby_board, non_touching[i]) ||
        !IsValidCirclePosition(nearby_placed, 1, non_touching[i])) {
      fprintf(stderr, "8x8 non-touching placement check failed at (%d, %d)\n",
              non_touching[i].x, non_touching[i].y);
      return false;
    }
  }

  PlacementBitboard board = {0};
  GridPos placed[grid_size];
  for (int color = 0; color < grid_size; color++) placed[color] = (GridPos){-1, -1};

  for (int color = 0; color < placement_test_size; color++) {
    for (int row = 0; row < placement_test_size; row++) {
      for (int column = 0; column < placement_test_size; column++) {
        GridPos candidate = {row, column};
        bool bitboard_valid = IsValidBitboardPlacement(&board, candidate);
        bool reference_valid = IsValidCirclePosition(placed, color, candidate);
        if (bitboard_valid != reference_valid) {
          fprintf(stderr, "8x8 placement mismatch at (%d, %d) after %d placements\n", row,
                  column, color);
          return false;
        }
      }
    }

    GridPos position = expected_placements[color];
    if (!IsValidBitboardPlacement(&board, position) ||
        !IsValidCirclePosition(placed, color, position)) {
      fprintf(stderr, "8x8 fixture placement %d is invalid\n", color);
      return false;
    }
    PlaceBitboardCircle(&board, position);
    placed[color] = position;
    if (board.rows[position.x] != (uint8_t)(1u << position.y) ||
        board.columns[position.y] != (uint8_t)(1u << position.x)) {
      fprintf(stderr, "8x8 row/column bitboards disagree after placement %d\n", color);
      return false;
    }
  }

  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      GridPos candidate = {row, column};
      if (IsValidBitboardPlacement(&board, candidate) !=
          IsValidCirclePosition(placed, placement_test_size, candidate)) {
        fprintf(stderr, "8x8 final placement mismatch at (%d, %d)\n", row, column);
        return false;
      }
    }
  }
  return true;
}

bool TestGridSizedCandidateSolver(void) {
  const GridPos expected_placements[grid_size] = {
      {0, 0}, {1, 2}, {2, 4}, {3, 6}, {4, 8}, {5, 1}, {6, 3}, {7, 5}, {8, 7}};
  GridPos placed[grid_size];
  for (int color = 0; color < grid_size; color++) placed[color] = (GridPos){-1, -1};

  GridCandidateDomains domains = {0};
  for (int color = 0; color < grid_size; color++) {
    GridPos position = expected_placements[color];
    if (!IsValidCirclePosition(placed, color, position)) {
      fprintf(stderr, "9x9 candidate fixture placement %d is invalid\n", color);
      return false;
    }
    placed[color] = position;
    domains.rows[color][position.x] |= (uint16_t)(1u << position.y);
  }

  if ((domains.rows[4][4] & (uint16_t)(1u << 8)) == 0) {
    fprintf(stderr, "9x9 candidate mask lost column 8\n");
    return false;
  }
  SearchTreeStats stats = {0};
  if (CountGridCandidateSolutions(&domains, 0, 2, 0, &stats) != 1 ||
      stats.deepest_level != grid_size) {
    fprintf(stderr, "9x9 singleton candidate masks did not produce one full solution\n");
    return false;
  }

  GridCandidateDomains impossible = domains;
  memset(impossible.rows[8], 0, sizeof(impossible.rows[8]));
  impossible.rows[8][0] = (uint16_t)(1u << 7);
  SearchTreeStats impossible_stats = {0};
  if (CountGridCandidateSolutions(&impossible, 0, 2, 0, &impossible_stats) != 0) {
    fprintf(stderr, "9x9 candidate solver accepted two circles in one row\n");
    return false;
  }

  GridCandidateDomains multiple = {0};
  multiple.rows[0][0] = (uint16_t)((1u << 0) | (1u << 4));
  multiple.rows[1][2] = (uint16_t)((1u << 2) | (1u << 6));
  const uint16_t other_colors_assigned = (uint16_t)0x1fc;
  SearchTreeStats multiple_stats = {0};
  if (CountGridCandidateSolutions(&multiple, other_colors_assigned, 2, 0, &multiple_stats) != 2) {
    fprintf(stderr, "9x9 candidate solver did not stop after finding two solutions\n");
    return false;
  }
  return true;
}

bool TestGridCandidateDomainBuild(void) {
  const GridPos expected_placements[grid_size] = {
      {0, 0}, {1, 2}, {2, 4}, {3, 6}, {4, 8}, {5, 1}, {6, 3}, {7, 5}, {8, 7}};
  Grid grid = {0};
  for (int color = 0; color < grid_size; color++) {
    grid.circles[color] = expected_placements[color];
    GridPos position = expected_placements[color];
    grid.cells[GRID_IDX(position.x, position.y)] = (uint8_t)(color + 1);
  }

  GridCandidateDomains domains;
  uint16_t assigned_colors = 0;
  if (!BuildGridCandidateDomains(&grid, &domains, &assigned_colors) ||
      assigned_colors != (uint16_t)0x1ff) {
    fprintf(stderr, "9x9 grid candidate builder failed with all circles fixed\n");
    return false;
  }
  SearchTreeStats stats = {0};
  if (CountGridCandidateSolutions(&domains, assigned_colors, 2, 0, &stats) != 1) {
    fprintf(stderr, "9x9 fixed-circle candidate state lost its solution\n");
    return false;
  }

  for (int color = 4; color < grid_size; color++) grid.circles[color] = (GridPos){-1, -1};
  if (!BuildGridCandidateDomains(&grid, &domains, &assigned_colors) ||
      CountGridCandidateSolutions(&domains, assigned_colors, 2, 0, &stats) != 1) {
    fprintf(stderr, "9x9 grid candidate builder failed with partial circles fixed\n");
    return false;
  }

  grid.circles[8] = grid.circles[0];
  if (BuildGridCandidateDomains(&grid, &domains, &assigned_colors)) {
    fprintf(stderr, "9x9 grid candidate builder accepted an invalid fixed circle\n");
    return false;
  }
  return true;
}

bool TestGrowthDeadEndPruning(void) {
  Grid grid = {0};
  int color_counts[grid_size] = {0};
  for (int x = 0; x < grid_size; x++) {
    for (int y = 0; y < grid_size; y++) grid.cells[GRID_IDX(x, y)] = 2;
  }
  color_counts[1] = 18;
  for (int x = 3; x <= 5; x++) {
    for (int y = 3; y <= 5; y++) grid.cells[GRID_IDX(x, y)] = 0;
  }
  if (!HasStrandedEmptyComponent(&grid, color_counts, 0, 1)) {
    fprintf(stderr, "growth pruning missed an empty component bounded by a capped color\n");
    return false;
  }

  grid.cells[GRID_IDX(2, 4)] = 3;
  color_counts[2] = 1;
  if (HasStrandedEmptyComponent(&grid, color_counts, 0, 1)) {
    fprintf(stderr, "growth pruning rejected an empty component touching a growable color\n");
    return false;
  }

  memset(&grid, 0, sizeof(grid));
  for (int x = 0; x < grid_size; x++) {
    for (int y = 0; y < grid_size; y++) grid.cells[GRID_IDX(x, y)] = 2;
  }
  memset(color_counts, 0, sizeof(color_counts));
  for (int color = 1; color < grid_size; color++) color_counts[color] = 2;
  grid.cells[GRID_IDX(4, 4)] = 1;
  color_counts[0] = 1;
  if (HasGrowthRoomForSmallRegions(&grid, color_counts, 2)) {
    fprintf(stderr, "growth pruning missed an undersized color with no empty neighbor\n");
    return false;
  }
  grid.cells[GRID_IDX(4, 5)] = 0;
  if (!HasGrowthRoomForSmallRegions(&grid, color_counts, 2)) {
    fprintf(stderr, "growth pruning rejected an undersized color with an empty neighbor\n");
    return false;
  }
  return true;
}

bool TestGenerationDeadStateCache(void) {
  GenerationCacheEntry entries[64] = {0};
  GenerationSearchCache cache = {entries, ARRAY_LENGTH(entries)};
  GenerationSearchStats stats = {0};
  Grid grid = {0};
  grid.cells[GRID_IDX(2, 4)] = 3;
  uint64_t hash = HashGenerationState(&grid, 1, 2);
  RememberDeadGenerationState(&cache, &grid, 1, 2, hash, &stats);
  if (!IsKnownDeadGenerationState(&cache, &grid, 1, 2, hash) ||
      IsKnownDeadGenerationState(&cache, &grid, 0, 2, hash) ||
      IsKnownDeadGenerationState(&cache, &grid, 1, 3, hash)) {
    fprintf(stderr, "generation dead-state cache did not match its full key\n");
    return false;
  }
  grid.cells[GRID_IDX(2, 5)] = 4;
  if (IsKnownDeadGenerationState(&cache, &grid, 1, 2,
                                 HashGenerationState(&grid, 1, 2))) {
    fprintf(stderr, "generation dead-state cache accepted a different partial grid\n");
    return false;
  }

  Grid seeded = {0};
  const GridPos placements[grid_size] = {
      {0, 0}, {1, 2}, {2, 4}, {3, 6}, {4, 8}, {5, 1}, {6, 3}, {7, 5}, {8, 7}};
  int color_counts[grid_size];
  for (int color = 0; color < grid_size; color++) {
    seeded.cells[GRID_IDX(placements[color].x, placements[color].y)] = (uint8_t)(color + 1);
    color_counts[color] = 1;
  }
  int no_budget = 0;
  GenerationSearchStats cutoff_stats = {0};
  uint64_t seeded_hash = HashGenerationState(&seeded, 0, 1);
  GenerationSearchStatus result = GrowUniqueColorRegionsRecursive(
      &seeded, color_counts, 0, 1, true, true, &no_budget, &cutoff_stats, &cache);
  if (result != GROW_SEARCH_LIMIT || cutoff_stats.budget_cutoffs == 0 ||
      IsKnownDeadGenerationState(&cache, &seeded, 0, 1, seeded_hash)) {
    fprintf(stderr, "generation budget cutoff was incorrectly cached as a dead state\n");
    return false;
  }
  return true;
}

bool TestPuzzleLoaderPreservesCanvases(void) {
  Grid grid = {0};
  grid.canvas = (Canvas){{31, 47}, {270, 270}, NULL};
  grid.lives_canvas = (Canvas){{31, 17}, {270, 30}, &grid.canvas};
  Canvas* grid_canvas = &grid.canvas;
  Canvas* lives_canvas = &grid.lives_canvas;
  if (!LoadPuzzleFile(&grid, "playable_puzzle.csv")) {
    fprintf(stderr, "puzzle loader regression fixture could not be loaded\n");
    return false;
  }
  if (&grid.canvas != grid_canvas || &grid.lives_canvas != lives_canvas ||
      grid.lives_canvas.next != &grid.canvas || grid.canvas.next != NULL ||
      grid.canvas.origin.x != 31 || grid.canvas.origin.y != 47 ||
      grid.canvas.size.width != 270 || grid.canvas.size.height != 270 ||
      grid.lives_canvas.origin.x != 31 || grid.lives_canvas.origin.y != 17 ||
      grid.lives_canvas.size.width != 270 || grid.lives_canvas.size.height != 30) {
    fprintf(stderr, "puzzle loader changed positioned canvas layout\n");
    return false;
  }
  return true;
}

bool CompareGridSolutionCounts(const Grid* grid, int expected, const char* case_name) {
  GridPos old_placements[grid_size];
  memcpy(old_placements, grid->circles, sizeof(old_placements));
  int old_count = CountSolutionsReference(grid, old_placements, 2);

  GridCandidateDomains domains;
  uint16_t assigned_colors;
  if (!BuildGridCandidateDomains(grid, &domains, &assigned_colors)) {
    fprintf(stderr, "%s: mask-domain build rejected the grid\n", case_name);
    return false;
  }
  int new_count = CountSolutions(grid, old_placements, 2);
  if (old_count != expected || new_count != expected || old_count != new_count) {
    fprintf(stderr, "%s: old solver=%d, mask solver=%d, expected=%d\n", case_name,
            old_count, new_count, expected);
    return false;
  }
  return true;
}

bool TestGridSolverParity(void) {
  const GridPos expected_placements[grid_size] = {
      {0, 0}, {1, 2}, {2, 4}, {3, 6}, {4, 8}, {5, 1}, {6, 3}, {7, 5}, {8, 7}};
  Grid unique_grid = {0};
  for (int color = 0; color < grid_size; color++) {
    unique_grid.circles[color] = (GridPos){-1, -1};
    GridPos position = expected_placements[color];
    unique_grid.cells[GRID_IDX(position.x, position.y)] = (uint8_t)(color + 1);
  }
  if (!CompareGridSolutionCounts(&unique_grid, 1, "unique grid")) return false;

  Grid partial_grid = unique_grid;
  for (int color = 0; color < 3; color++) partial_grid.circles[color] = expected_placements[color];
  if (!CompareGridSolutionCounts(&partial_grid, 1, "partially placed grid")) return false;

  Grid multiple_grid = {0};
  for (int color = 0; color < grid_size; color++) multiple_grid.circles[color] = (GridPos){-1, -1};
  multiple_grid.cells[GRID_IDX(0, 0)] = 1;
  multiple_grid.cells[GRID_IDX(0, 4)] = 1;
  multiple_grid.cells[GRID_IDX(1, 2)] = 2;
  multiple_grid.cells[GRID_IDX(2, 0)] = 3;
  multiple_grid.cells[GRID_IDX(2, 4)] = 3;
  for (int color = 3; color < grid_size; color++) {
    GridPos position = expected_placements[color];
    multiple_grid.circles[color] = position;
    multiple_grid.cells[GRID_IDX(position.x, position.y)] = (uint8_t)(color + 1);
  }
  if (!CompareGridSolutionCounts(&multiple_grid, 2, "multiple-solution grid")) return false;

  Grid impossible_grid = multiple_grid;
  impossible_grid.cells[GRID_IDX(2, 0)] = 0;
  impossible_grid.cells[GRID_IDX(2, 4)] = 0;
  impossible_grid.cells[GRID_IDX(2, 1)] = 3;
  if (!CompareGridSolutionCounts(&impossible_grid, 0, "zero-solution grid")) return false;
  return true;
}

bool TestForcedCandidateAlternativeParity(void) {
  const GridPos expected_placements[grid_size] = {
      {0, 0}, {1, 2}, {2, 4}, {3, 6}, {4, 8}, {5, 1}, {6, 3}, {7, 5}, {8, 7}};
  Grid seeded_grid = {0};
  GridPos unplaced[grid_size];
  for (int color = 0; color < grid_size; color++) {
    seeded_grid.circles[color] = (GridPos){-1, -1};
    unplaced[color] = (GridPos){-1, -1};
    GridPos position = expected_placements[color];
    seeded_grid.cells[GRID_IDX(position.x, position.y)] = (uint8_t)(color + 1);
  }
  if (CountSolutionsReference(&seeded_grid, unplaced, 2) != 1) {
    fprintf(stderr, "forced-candidate test seed is not uniquely solvable\n");
    return false;
  }

  for (int row = 0; row < grid_size; row++) {
    for (int column = 0; column < grid_size; column++) {
      if (seeded_grid.cells[GRID_IDX(row, column)] != 0) continue;
      for (int color = 0; color < grid_size; color++) {
        Grid trial = seeded_grid;
        trial.cells[GRID_IDX(row, column)] = (uint8_t)(color + 1);
        GridPos reference_placements[grid_size];
        for (int i = 0; i < grid_size; i++) reference_placements[i] = (GridPos){-1, -1};
        bool has_second_solution = CountSolutionsReference(&trial, reference_placements, 2) > 1;
        SearchTreeStats stats = {0};
        bool forced_candidate_completes = HasCompletionWithForcedCandidate(
            &trial, color, (GridPos){row, column}, &stats);
        if (has_second_solution != forced_candidate_completes) {
          fprintf(stderr,
                  "forced-candidate mismatch adding color %d at (%d, %d): second=%d forced=%d\n",
                  color + 1, row, column, has_second_solution, forced_candidate_completes);
          return false;
        }
      }
    }
  }
  return true;
}

bool TestGeneratedGridSolverParity(void) {
  srand(0xC0FFEE);
  Grid generated_grid = {0};
  if (!BuildSolvableGrid(&generated_grid, game_difficulty_scale)) {
    fprintf(stderr, "live generator could not build a grid for solver parity testing\n");
    return false;
  }
  if (!CompareGridSolutionCounts(&generated_grid, 1, "generated 9x9 grid")) return false;

  for (int color = 0; color < 4; color++)
    generated_grid.circles[color] = generated_grid.solution[color];
  if (!CompareGridSolutionCounts(&generated_grid, 1, "generated grid with fixed circles"))
    return false;
  return true;
}

bool TestGeneratedPuzzleUiRoundTrip(void) {
  const char* puzzle_path = "build/ui_roundtrip_test.csv";
  srand(0x71A1);
  Grid generated_grid = {0};
  if (!BuildSolvableGrid(&generated_grid, game_difficulty_scale)) {
    fprintf(stderr, "UI round-trip test could not generate a puzzle\n");
    return false;
  }
  if (!SavePuzzleFile(&generated_grid, puzzle_path)) {
    fprintf(stderr, "UI round-trip test could not save its generated puzzle\n");
    return false;
  }

  square_length = 20;
  screen_canvas = (Canvas){{0, 0}, {500, 500}, NULL};
  Grid client_grid = {0};
  screen_canvas.size = (PixelSize){500, 500};
  PositionCanvases(&client_grid);
  if (!LoadPuzzleFile(&client_grid, puzzle_path)) {
    fprintf(stderr, "UI round-trip test could not load puzzle into client grid\n");
    remove(puzzle_path);
    return false;
  }
  if (client_grid.canvas.next != NULL || client_grid.lives_canvas.next != &client_grid.canvas) {
    fprintf(stderr, "UI round-trip load did not preserve client canvas layout\n");
    remove(puzzle_path);
    return false;
  }

  for (int color = 0; color < grid_size; color++) {
    GridPos solution = client_grid.solution[color];
    ScreenPos cell_origin = CanvasToScreen(solution, client_grid.canvas);
    ScreenPos click = {cell_origin.x + square_length / 2,
                       cell_origin.y + square_length / 2};
    GridPos hit = ScreenToGrid(click, client_grid.canvas);
    if (hit.x != solution.x || hit.y != solution.y) {
      fprintf(stderr, "UI round-trip hit test mapped solution %d to the wrong cell\n", color);
      remove(puzzle_path);
      return false;
    }
    HandleCircleClick(&client_grid, hit);
    if (!client_grid.has_pending_circle || client_grid.lives != 3) {
      fprintf(stderr, "UI round-trip first click failed for color %d\n", color);
      remove(puzzle_path);
      return false;
    }
    HandleCircleClick(&client_grid, hit);
    if (client_grid.has_pending_circle || client_grid.circles[color].x != solution.x ||
        client_grid.circles[color].y != solution.y || client_grid.lives != 3) {
      fprintf(stderr, "UI round-trip placement failed for color %d\n", color);
      remove(puzzle_path);
      return false;
    }
  }
  bool completed = IsComplete(&client_grid) && client_grid.lives == 3;
  if (!completed) fprintf(stderr, "UI round-trip client did not complete the puzzle\n");
  remove(puzzle_path);
  return completed;
}

bool TestRecursiveCandidateSearch(void) {
  const GridPos guaranteed_solution[placement_test_size] = {
      {0, 0}, {1, 4}, {2, 7}, {3, 5}, {4, 2}, {5, 6}, {6, 1}, {7, 3}};
  uint8_t test_cells[placement_test_size][placement_test_size];
  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      test_cells[row][column] = (uint8_t)((row * 3 + column * 5) % placement_test_size);
    }
  }
  for (int color = 0; color < placement_test_size; color++) {
    GridPos position = guaranteed_solution[color];
    test_cells[position.x][position.y] = (uint8_t)color;
  }

  CandidateDomains domains = {0};
  for (int row = 0; row < placement_test_size; row++) {
    for (int column = 0; column < placement_test_size; column++) {
      int color = test_cells[row][column];
      domains.rows[color][row] |= (uint8_t)(1u << column);
    }
  }

  GridPos placements[placement_test_size];
  for (int color = 0; color < placement_test_size; color++) placements[color] = (GridPos){-1, -1};
  if (!SearchCandidateDomains(&domains, 0, placements)) {
    fprintf(stderr, "8x8 recursive candidate search found no solution\n");
    return false;
  }

  GridPos reference_placements[grid_size];
  for (int color = 0; color < grid_size; color++) reference_placements[color] = (GridPos){-1, -1};
  for (int color = 0; color < placement_test_size; color++) {
    GridPos position = placements[color];
    if (position.x < 0 || position.y < 0 || test_cells[position.x][position.y] != color) {
      fprintf(stderr, "8x8 recursive search returned a square with the wrong color\n");
      return false;
    }
    reference_placements[color] = position;
  }

  PlacementBitboard board = {0};
  for (int color = 0; color < placement_test_size; color++) {
    if (!IsValidCirclePosition(reference_placements, color, placements[color]) ||
        !IsValidBitboardPlacement(&board, placements[color])) {
      fprintf(stderr, "8x8 recursive search returned an invalid placement for color %d\n", color);
      return false;
    }
    PlaceBitboardCircle(&board, placements[color]);
  }
  return true;
}

bool GrowUniqueColoring(uint8_t cells[placement_test_size][placement_test_size], int filled,
                        int* search_budget, SearchTreeStats* tree_stats,
                        SearchTreeStats* solver_stats) {
  tree_stats->nodes++;
  if (filled > tree_stats->deepest_level) tree_stats->deepest_level = filled;
  if (filled == placement_test_size * placement_test_size) return true;
  if (*search_budget <= 0) return false;

  int frontier_rows[placement_test_size * placement_test_size];
  int frontier_columns[placement_test_size * placement_test_size];
  bool frontier_colors[placement_test_size * placement_test_size][placement_test_size] = {{false}};
  int frontier_count = 0;
  int scan_start = rand() % (placement_test_size * placement_test_size);
  for (int offset = 0; offset < placement_test_size * placement_test_size; offset++) {
    int index = (scan_start + offset) % (placement_test_size * placement_test_size);
    int row = index / placement_test_size;
    int column = index % placement_test_size;
    if (cells[row][column] != UINT8_MAX) continue;

    bool adjacent_colors[placement_test_size] = {false};
    const GridPos neighbors[] = {{row - 1, column}, {row + 1, column},
                                 {row, column - 1}, {row, column + 1}};
    for (int n = 0; n < 4; n++) {
      GridPos neighbor = neighbors[n];
      if (neighbor.x >= 0 && neighbor.y >= 0 && neighbor.x < placement_test_size &&
          neighbor.y < placement_test_size && cells[neighbor.x][neighbor.y] != UINT8_MAX)
        adjacent_colors[cells[neighbor.x][neighbor.y]] = true;
    }
    bool has_adjacent_color = false;
    for (int color = 0; color < placement_test_size; color++)
      if (adjacent_colors[color]) has_adjacent_color = true;
    if (has_adjacent_color) {
      frontier_rows[frontier_count] = row;
      frontier_columns[frontier_count] = column;
      memcpy(frontier_colors[frontier_count], adjacent_colors, sizeof(adjacent_colors));
      frontier_count++;
    }
  }
  if (frontier_count == 0) return false;

  int first_frontier = rand() % frontier_count;
  for (int offset = 0; offset < frontier_count && *search_budget > 0; offset++) {
    int frontier = (first_frontier + offset) % frontier_count;
    int first_color = rand() % placement_test_size;
    for (int color_offset = 0; color_offset < placement_test_size && *search_budget > 0;
         color_offset++) {
      int color = (first_color + color_offset) % placement_test_size;
      if (!frontier_colors[frontier][color]) continue;
      (*search_budget)--;
      cells[frontier_rows[frontier]][frontier_columns[frontier]] = (uint8_t)color;

      CandidateDomains domains;
      BuildCandidateDomains((const uint8_t (*)[placement_test_size])cells, &domains);
      if (CountCandidateSolutions(&domains, 0, 2, 0, solver_stats) == 1 &&
          GrowUniqueColoring(cells, filled + 1, search_budget, tree_stats, solver_stats))
        return true;

      tree_stats->rejected_branches++;
      cells[frontier_rows[frontier]][frontier_columns[frontier]] = UINT8_MAX;
    }
  }
  return false;
}

bool TestThreeStepGeneration(void) {
  srand(0x5eed);
  SearchTreeStats placement_stats = {0};
  SearchTreeStats growth_stats = {0};
  SearchTreeStats solver_stats = {0};
  uint8_t cells[placement_test_size][placement_test_size];
  bool generated = false;
  int best_filled = 0;
  for (int arrangement = 0; arrangement < 8 && !generated; arrangement++) {
    GridPos placements[placement_test_size];
    for (int color = 0; color < placement_test_size; color++)
      placements[color] = (GridPos){-1, -1};
    PlacementBitboard board = {0};
    SearchTreeStats attempt_placement_stats = {0};
    if (!GeneratePlacementRecursive(0, board, placements, &attempt_placement_stats)) continue;
    placement_stats.nodes += attempt_placement_stats.nodes;
    placement_stats.rejected_branches += attempt_placement_stats.rejected_branches;
    if (attempt_placement_stats.deepest_level > placement_stats.deepest_level)
      placement_stats.deepest_level = attempt_placement_stats.deepest_level;

    memset(cells, UINT8_MAX, sizeof(cells));
    for (int color = 0; color < placement_test_size; color++)
      cells[placements[color].x][placements[color].y] = (uint8_t)color;

    CandidateDomains seeded_domains;
    BuildCandidateDomains((const uint8_t (*)[placement_test_size])cells, &seeded_domains);
    if (CountCandidateSolutions(&seeded_domains, 0, 2, 0, &solver_stats) != 1) continue;

    int search_budget = 25000;
    SearchTreeStats attempt_growth_stats = {0};
    generated = GrowUniqueColoring(cells, placement_test_size, &search_budget,
                                   &attempt_growth_stats, &solver_stats);
    growth_stats.nodes += attempt_growth_stats.nodes;
    growth_stats.rejected_branches += attempt_growth_stats.rejected_branches;
    if (attempt_growth_stats.deepest_level > growth_stats.deepest_level)
      growth_stats.deepest_level = attempt_growth_stats.deepest_level;
    if (attempt_growth_stats.deepest_level > best_filled)
      best_filled = attempt_growth_stats.deepest_level;
  }
  if (!generated) {
    fprintf(stderr,
            "8x8 color growth search stopped at best %d/64 tiles after 8 arrangements "
            "(growth-nodes=%lu, rejected=%lu, solver-nodes=%lu)\n",
            best_filled, growth_stats.nodes, growth_stats.rejected_branches, solver_stats.nodes);
    return false;
  }

  CandidateDomains completed_domains;
  BuildCandidateDomains((const uint8_t (*)[placement_test_size])cells, &completed_domains);
  SearchTreeStats final_solver_stats = {0};
  if (CountCandidateSolutions(&completed_domains, 0, 2, 0, &final_solver_stats) != 1) {
    fprintf(stderr, "8x8 completed grid is not uniquely solvable\n");
    return false;
  }
  fprintf(stderr,
          "8x8 three-step generation passed (placement-nodes=%lu, growth-nodes=%lu, "
          "rejected=%lu, solver-nodes=%lu)\n",
          placement_stats.nodes, growth_stats.nodes, growth_stats.rejected_branches,
          solver_stats.nodes);
  return true;
}

bool TestGeneratedLevel(void) {
  Grid grid = {0};
  for (int attempt = 0; attempt < 12; attempt++) {
    if (!BuildSolvableGrid(&grid, game_difficulty_scale)) {
      fprintf(stderr, "easy board generation failed on test %d\n", attempt);
      return false;
    }
    if (GetEasiestCircleOptionCount(&grid) != GetTargetEasiestOptions(game_difficulty_scale)) {
      fprintf(stderr, "easy option count mismatch: got %d\n", GetEasiestCircleOptionCount(&grid));
      return false;
    }
    grid.lives = 3;
    int color_counts[grid_size] = {0};
    int largest_region = 0;
    for (int x = 0; x < grid_size; x++) {
      for (int y = 0; y < grid_size; y++) {
        int color = grid.cells[GRID_IDX(x, y)] - 1;
        if (color < 0 || color >= grid_size) return false;
        color_counts[color]++;
      }
    }
    for (int color = 0; color < grid_size; color++) {
      if (color_counts[color] > largest_region) largest_region = color_counts[color];
    }
    if (largest_region > 18) {
      fprintf(stderr, "region balance failed: largest region has %d tiles\n", largest_region);
      return false;
    }

    for (int color = 0; color < grid_size; color++) {
      bool visited[grid_size][grid_size] = {{false}};
      GridPos queue[grid_size * grid_size];
      int queue_start = 0;
      int queue_end = 0;
      GridPos first = {-1, -1};
      for (int x = 0; x < grid_size && first.x < 0; x++) {
        for (int y = 0; y < grid_size; y++) {
          if (grid.cells[GRID_IDX(x, y)] == color + 1) {
            first = (GridPos){x, y};
            break;
          }
        }
      }
      queue[queue_end++] = first;
      visited[first.x][first.y] = true;
      while (queue_start < queue_end) {
        GridPos current = queue[queue_start++];
        const GridPos neighbors[] = {{current.x - 1, current.y}, {current.x + 1, current.y},
                                     {current.x, current.y - 1}, {current.x, current.y + 1}};
        for (int n = 0; n < 4; n++) {
          GridPos neighbor = neighbors[n];
          if (neighbor.x < 0 || neighbor.y < 0 || neighbor.x >= grid_size || neighbor.y >= grid_size ||
              visited[neighbor.x][neighbor.y] ||
              grid.cells[GRID_IDX(neighbor.x, neighbor.y)] != color + 1)
            continue;
          visited[neighbor.x][neighbor.y] = true;
          queue[queue_end++] = neighbor;
        }
      }
      if (queue_end != color_counts[color]) {
        fprintf(stderr, "color %d is disconnected (%d of %d tiles reached)\n", color, queue_end,
                color_counts[color]);
        return false;
      }
      if (color_counts[color] > 1) {
        for (int x = 0; x < grid_size; x++) {
          for (int y = 0; y < grid_size; y++) {
            if (grid.cells[GRID_IDX(x, y)] != color + 1) continue;
            bool has_same_color_neighbor =
                (x > 0 && grid.cells[GRID_IDX(x - 1, y)] == color + 1) ||
                (x + 1 < grid_size && grid.cells[GRID_IDX(x + 1, y)] == color + 1) ||
                (y > 0 && grid.cells[GRID_IDX(x, y - 1)] == color + 1) ||
                (y + 1 < grid_size && grid.cells[GRID_IDX(x, y + 1)] == color + 1);
            if (!has_same_color_neighbor) return false;
          }
        }
      }
    }

    GridPos found_solution[grid_size];
    for (int color = 0; color < grid_size; color++) found_solution[color] = (GridPos){-1, -1};
    if (!FindSolution(&grid, 0, found_solution)) {
      fprintf(stderr, "generated grid has no legal circle solution\n");
      return false;
    }
    GridPos counted_placements[grid_size];
    for (int color = 0; color < grid_size; color++) counted_placements[color] = (GridPos){-1, -1};
    if (CountSolutions(&grid, counted_placements, 2) != 1) {
      fprintf(stderr, "generated grid does not have exactly one solution\n");
      return false;
    }
    for (int color = 0; color < grid_size; color++) {
      if (grid.cells[GRID_IDX(grid.solution[color].x, grid.solution[color].y)] != color + 1 ||
          !IsValidCirclePosition(grid.solution, color, grid.solution[color]))
        return false;
    }

    grid.lives = 3;
    GridPos marked = {0, 0};
    ToggleCross(&grid, marked);
    if (!grid.crosses[GRID_IDX(marked.x, marked.y)] || grid.lives != 3) return false;
    ToggleCross(&grid, marked);
    if (grid.crosses[GRID_IDX(marked.x, marked.y)] || grid.lives != 3) return false;
    SetCross(&grid, marked, true);
    SetCross(&grid, marked, true);
    if (!grid.crosses[GRID_IDX(marked.x, marked.y)] || grid.lives != 3) return false;
    SetCross(&grid, marked, false);
    SetCross(&grid, marked, false);
    if (grid.crosses[GRID_IDX(marked.x, marked.y)] || grid.lives != 3) return false;

    HandleCircleClick(&grid, grid.solution[0]);
    if (!grid.has_pending_circle || grid.circles[0].x >= 0 || grid.lives != 3) return false;
    HandleCircleClick(&grid, grid.solution[0]);
    if (grid.has_pending_circle || grid.circles[0].x != grid.solution[0].x || grid.lives != 3)
      return false;
    for (int color = 0; color < grid_size; color++) grid.circles[color] = (GridPos){-1, -1};

    int repeated_color = -1;
    GridPos duplicate_color = {-1, -1};
    for (int color = 0; color < grid_size && repeated_color < 0; color++) {
      for (int x = 0; x < grid_size && duplicate_color.x < 0; x++) {
        for (int y = 0; y < grid_size; y++) {
          if (grid.cells[GRID_IDX(x, y)] == color + 1 &&
              (x != grid.solution[color].x || y != grid.solution[color].y)) {
            repeated_color = color;
            duplicate_color = (GridPos){x, y};
            break;
          }
        }
      }
    }
    if (repeated_color < 0 || duplicate_color.x < 0) return false;
    GridPos wrong_first_choice = {-1, -1};
    for (int x = 0; x < grid_size && wrong_first_choice.x < 0; x++) {
      for (int y = 0; y < grid_size; y++) {
        if (grid.cells[GRID_IDX(x, y)] == repeated_color + 1 &&
            (x != grid.solution[repeated_color].x || y != grid.solution[repeated_color].y)) {
          wrong_first_choice = (GridPos){x, y};
          break;
        }
      }
    }
    if (wrong_first_choice.x < 0) return false;
    HandleCircleClick(&grid, wrong_first_choice);
    if (!grid.has_pending_circle || grid.lives != 3) return false;
    HandleCircleClick(&grid, wrong_first_choice);
    if (grid.lives != 2 || grid.circles[repeated_color].x >= 0) return false;
    grid.lives = 3;

    PlaceCircle(&grid, grid.solution[repeated_color]);
    if (grid.circles[repeated_color].x != grid.solution[repeated_color].x ||
      grid.circles[repeated_color].y != grid.solution[repeated_color].y || grid.lives != 3)
      return false;
    PlaceCircle(&grid, duplicate_color);
    if (grid.lives != 2 || grid.circles[repeated_color].x != grid.solution[repeated_color].x ||
      grid.circles[repeated_color].y != grid.solution[repeated_color].y)
      return false;
  }

  Grid reset_grid = {0};
  if (!BuildSolvableGrid(&reset_grid, game_difficulty_scale)) return false;
  reset_grid.crosses[GRID_IDX(2, 3)] = true;
  reset_grid.has_pending_circle = true;
  reset_grid.pending_circle = (GridPos){2, 3};
  if (!BuildSolvableGrid(&reset_grid, game_difficulty_scale) || reset_grid.has_pending_circle ||
      reset_grid.crosses[GRID_IDX(2, 3)] || reset_grid.lives != 3)
    return false;

  Grid hard_grid = {0};
  if (!BuildSolvableGrid(&hard_grid, 1.0f)) {
    fprintf(stderr, "hard board generation failed\n");
    return false;
  }
  if (GetEasiestCircleOptionCount(&hard_grid) != GetTargetEasiestOptions(1.0f)) {
    fprintf(stderr, "hard option count mismatch: got %d\n", GetEasiestCircleOptionCount(&hard_grid));
    return false;
  }
  return true;
}

bool BenchmarkUniqueGeneration(int target_samples, float difficulty_scale) {
  int attempts = 0;
  int generated = 0;
  double total_generation_ms = 0.0;
  SearchTreeStats solver_stats = {0};
  while (generated < target_samples && attempts < target_samples * 3) {
    Grid grid = {0};
    clock_t started = clock();
    bool built = BuildSolvableGrid(&grid, difficulty_scale);
    double generation_ms = 1000.0 * (double)(clock() - started) / CLOCKS_PER_SEC;
    attempts++;
    if (!built) {
      printf("live generation attempt %d failed\n", attempts);
      continue;
    }

    GridCandidateDomains domains;
    uint16_t assigned_colors;
    SearchTreeStats validation_stats = {0};
    if (!BuildGridCandidateDomains(&grid, &domains, &assigned_colors) ||
        CountGridCandidateSolutions(&domains, assigned_colors, 2, 0, &validation_stats) != 1) {
      fprintf(stderr, "mask-generated board failed final uniqueness validation\n");
      return false;
    }
    generated++;
    total_generation_ms += generation_ms;
    solver_stats.nodes += validation_stats.nodes;
    printf("unique live 9x9 puzzle %d: %.3f ms\n", generated, generation_ms);
    printf("circle positions:");
    for (int color = 0; color < grid_size; color++)
      printf(" %d=(%d,%d)", color + 1, grid.solution[color].x, grid.solution[color].y);
    putchar('\n');
  }

  if (generated == 0) {
    printf("no unique puzzles generated in %d attempts\n", attempts);
    return false;
  }
        printf("average live generation time: %.3f ms across %d unique 9x9 puzzles at difficulty %.2f "
          "(%d attempts; validation nodes=%lu)\n",
        total_generation_ms / generated, generated, difficulty_scale, attempts, solver_stats.nodes);
  return generated == target_samples;
}

void DrawGameStatus(const Grid* grid, bool show_answer) {
  const float slot_size = square_length * 0.55f;
  const float slot_gap = square_length * 0.2f;
  const float total_width = slot_size * 3 + slot_gap * 2;
  float start_x = grid->lives_canvas.origin.x + (grid->lives_canvas.size.width - total_width) / 2.0f;
  float y = grid->lives_canvas.origin.y + (grid->lives_canvas.size.height - slot_size) / 2.0f;
  for (int slot = 0; slot < 3; slot++) {
    Color color = slot < grid->lives ? (Color){230, 230, 230, max_a} : (Color){82, 82, 82, max_a};
    DrawRectangleRec((Rectangle){start_x + slot * (slot_size + slot_gap), y, slot_size, slot_size}, color);
  }
  if (grid->lives == 0) {
    const char* message = show_answer ? "Answer shown. V: your game   R: new puzzle"
                                      : "Your game. V: show answer   R: new puzzle";
    int width = MeasureText(message, square_length / 2);
    DrawRectangle(grid->canvas.origin.x, grid->canvas.origin.y + grid->canvas.size.height / 2 - square_length / 2,
                  grid->canvas.size.width, square_length, (Color){0, 0, 0, 210});
    DrawText(message, (GetScreenWidth() - width) / 2,
             grid->canvas.origin.y + grid->canvas.size.height / 2 - square_length / 4,
             square_length / 2, RAYWHITE);
  }
}

#ifndef CATGAME_STATS_RUNNER

typedef enum AppScreen { SCREEN_MENU, SCREEN_PLAYING } AppScreen;

static const char* const difficulty_names[PUZZLE_CATALOG_DIFFICULTY_COUNT] = {
    "Beginner", "Easy", "Medium", "Hard", "Expert", "Master"};

typedef struct Session {
  PuzzleCatalog catalog;
  PuzzleProgress progress;
  const char* progress_path;
  int difficulty;     /* difficulty slot being played */
  int current_entry;  /* index into catalog.entries, -1 when none */
  bool replaying;     /* every puzzle of this difficulty is already done */
  bool recorded;      /* completion of the current puzzle already saved */
  bool save_failed;   /* progress file could not be written */
} Session;

/* Loads the next unfinished puzzle of a difficulty that comes after after_id
 * (0 = from the start). Once everything is finished it cycles through the
 * completed puzzles instead ("replay"). */
static bool StartNextPuzzle(Session* session, Grid* grid, int difficulty, uint32_t after_id) {
  bool replaying = false;
  int entry_index = PuzzleProgressNextPuzzle(&session->catalog, &session->progress, difficulty,
                                             after_id, false);
  if (entry_index < 0) {
    entry_index = PuzzleProgressNextPuzzle(&session->catalog, &session->progress, difficulty,
                                           after_id, true);
    replaying = true;
  }
  if (entry_index < 0) return false;
  if (!LoadPuzzleData(grid, &session->catalog.entries[entry_index].puzzle)) return false;
  session->difficulty = difficulty;
  session->current_entry = entry_index;
  session->replaying = replaying;
  session->recorded = false;
  return true;
}

static Rectangle MenuButtonRect(int slot) {
  float button_width = square_length * 6.0f;
  return (Rectangle){(GetScreenWidth() - button_width) / 2.0f,
                     square_length * (1.9f + 1.1f * (float)slot), button_width,
                     square_length * 0.9f};
}

/* Returns true when a puzzle was started and the game screen should open. */
static bool UpdateMenu(Session* session, Grid* grid) {
  Vector2 mouse = GetMousePosition();
  for (int slot = 0; slot < PUZZLE_CATALOG_DIFFICULTY_COUNT; slot++) {
    bool clicked = IsMouseButtonPressed(MOUSE_LEFT_BUTTON) &&
                   CheckCollisionPointRec(mouse, MenuButtonRect(slot));
    bool pressed_key = IsKeyPressed(KEY_ONE + slot);
    if ((clicked || pressed_key) && StartNextPuzzle(session, grid, slot, 0)) return true;
  }
  return false;
}

static void DrawMenu(const Session* session) {
  const int title_size = square_length * 7 / 10;
  const int label_size = square_length / 3;
  const int note_size = square_length / 4;
  const char* title = "Color Circles";
  DrawText(title, (GetScreenWidth() - MeasureText(title, title_size)) / 2,
           square_length * 4 / 10, title_size, RAYWHITE);
  const char* hint = "Pick a difficulty (click or press 1-6)";
  DrawText(hint, (GetScreenWidth() - MeasureText(hint, note_size)) / 2,
           square_length * 12 / 10, note_size, LIGHTGRAY);

  for (int slot = 0; slot < PUZZLE_CATALOG_DIFFICULTY_COUNT; slot++) {
    size_t completed = 0;
    size_t total = 0;
    PuzzleProgressCounts(&session->catalog, &session->progress, slot, &completed, &total);
    Rectangle rect = MenuButtonRect(slot);
    bool enabled = total > 0;
    bool hovered = enabled && CheckCollisionPointRec(GetMousePosition(), rect);
    Color fill = !enabled ? (Color){55, 55, 55, max_a}
                          : hovered ? (Color){115, 115, 115, max_a} : (Color){80, 80, 80, max_a};
    DrawRectangleRec(rect, fill);
    if (enabled && completed > 0) {
      float bar_height = square_length / 12.0f;
      DrawRectangleRec((Rectangle){rect.x, rect.y + rect.height - bar_height,
                                   rect.width * (float)completed / (float)total, bar_height},
                       (Color){90, 170, 110, max_a});
    }
    int text_y = (int)(rect.y + (rect.height - (float)label_size) / 2.0f);
    DrawText(TextFormat("%d. %s", slot + 1, difficulty_names[slot]),
             (int)rect.x + square_length / 3, text_y, label_size, enabled ? RAYWHITE : GRAY);
    const char* status = total == 0           ? "no puzzles"
                         : completed == total ? "all done - replay"
                                              : TextFormat("%zu / %zu done", completed, total);
    DrawText(status, (int)(rect.x + rect.width) - MeasureText(status, note_size) - square_length / 3,
             (int)(rect.y + (rect.height - (float)note_size) / 2.0f), note_size,
             enabled ? LIGHTGRAY : GRAY);
  }

  if (session->catalog.count == 0) {
    const char* note = "No puzzles found. Generate some with catgame_gen.";
    DrawText(note, (GetScreenWidth() - MeasureText(note, note_size)) / 2,
             square_length * 91 / 10, note_size, ORANGE);
  }
}

int main(int argc, char** argv) {
  srand((unsigned int)time(NULL));
  if (argc > 1 && strcmp(argv[1], "--test-ui-roundtrip") == 0) {
    bool passed = TestGeneratedPuzzleUiRoundTrip();
    puts(passed ? "Generated-save-load-play UI round-trip passed."
                : "Generated-save-load-play UI round-trip failed.");
    return passed ? 0 : 1;
  }
  if (argc == 3 && strcmp(argv[1], "--validate-puzzle") == 0) {
    Grid puzzle = {0};
    if (!LoadPuzzleFile(&puzzle, argv[2])) {
      fprintf(stderr, "invalid puzzle file: %s\n", argv[2]);
      return 1;
    }
    GridPos placements[grid_size];
    for (int color = 0; color < grid_size; color++) placements[color] = (GridPos){-1, -1};
    int mask_solutions = CountSolutions(&puzzle, placements, 2);
    int reference_solutions = CountSolutionsReference(&puzzle, placements, 2);
    if (mask_solutions != 1 || reference_solutions != 1) {
      fprintf(stderr, "puzzle is not uniquely solvable (mask=%d reference=%d)\n",
              mask_solutions, reference_solutions);
      return 1;
    }
    puts("Puzzle loaded and verified uniquely solvable by both solvers.");
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--benchmark-generation") == 0) {
    int samples = 3;
    float difficulty_scale = game_difficulty_scale;
    if (argc > 2) {
      char* end = NULL;
      long parsed_samples = strtol(argv[2], &end, 10);
      if (end == argv[2] || *end != '\0' || parsed_samples < 1 || parsed_samples > 10) {
        fprintf(stderr, "sample count must be an integer from 1 to 10\n");
        return 2;
      }
      samples = (int)parsed_samples;
    }
    if (argc > 3) {
      char* end = NULL;
      difficulty_scale = strtof(argv[3], &end);
      if (end == argv[3] || *end != '\0' || difficulty_scale < 0.0f || difficulty_scale > 1.0f) {
        fprintf(stderr, "difficulty must be a number from 0 to 1\n");
        return 2;
      }
    }
    srand(0xC0FFEE);
    return BenchmarkUniqueGeneration(samples, difficulty_scale) ? 0 : 1;
  }
  if (argc > 1 && strcmp(argv[1], "--test-placement") == 0) {
    bool passed = TestPlacementBitboard() && TestRecursiveCandidateSearch() &&
                  TestThreeStepGeneration() && TestGridSizedCandidateSolver() &&
                  TestGridCandidateDomainBuild() && TestPuzzleLoaderPreservesCanvases() &&
                  TestGrowthDeadEndPruning() && TestGenerationDeadStateCache() &&
                  TestGridSolverParity() &&
                  TestForcedCandidateAlternativeParity() && TestGeneratedGridSolverParity() &&
                  TestGeneratedPuzzleUiRoundTrip();
    puts(passed ? "Placement, solver, and UI round-trip checks passed."
                : "Placement, solver, and UI round-trip checks failed.");
    return passed ? 0 : 1;
  }
  if (argc > 1 && strcmp(argv[1], "--test") == 0) {
    bool passed = TestPlacementBitboard() && TestRecursiveCandidateSearch() &&
                  TestThreeStepGeneration() && TestGridSizedCandidateSolver() &&
                  TestGridCandidateDomainBuild() && TestPuzzleLoaderPreservesCanvases() &&
                  TestGrowthDeadEndPruning() && TestGenerationDeadStateCache() &&
                  TestGridSolverParity() &&
                  TestForcedCandidateAlternativeParity() && TestGeneratedGridSolverParity() &&
                  TestGeneratedLevel();
    puts(passed ? "Placement and generated-level checks passed."
                : "Placement and generated-level checks failed.");
    return passed ? 0 : 1;
  }

  /* --puzzle file : play a single puzzle file (no menu, no progress tracking)
   * otherwise     : menu over the catalog, progress saved to the progress file */
  const char* puzzle_path = NULL;
  const char* catalog_path = "build/puzzle_catalog.csv";
  const char* progress_path = "build/puzzle_progress.txt";
  for (int argument = 1; argument < argc; argument++) {
    if (strcmp(argv[argument], "--puzzle") == 0 && argument + 1 < argc) {
      puzzle_path = argv[++argument];
      printf("Loading puzzle from %s\n", puzzle_path);
    } else if (strcmp(argv[argument], "--catalog") == 0 && argument + 1 < argc) {
      catalog_path = argv[++argument];
    } else if (strcmp(argv[argument], "--progress") == 0 && argument + 1 < argc) {
      progress_path = argv[++argument];
    } else {
      fprintf(stderr, "usage: %s [--puzzle file] [--catalog file] [--progress file]\n", argv[0]);
      return 2;
    }
  }

  Session session = {0};
  session.current_entry = -1;
  session.progress_path = progress_path;
  if (puzzle_path == NULL) {
    if (!PuzzleCatalogLoad(&session.catalog, catalog_path)) {
      fprintf(stderr, "could not load catalog: %s\n", catalog_path);
      return 1;
    }
    /* Refuse to start on an unreadable/foreign progress file rather than risk
     * appending to (and so corrupting) it. */
    if (!PuzzleProgressLoad(&session.progress, progress_path)) {
      fprintf(stderr, "could not read progress file (wrong format?): %s\n", progress_path);
      PuzzleCatalogFree(&session.catalog);
      return 1;
    }
    printf("Loaded %zu puzzles from %s; progress is saved to %s\n", session.catalog.count,
           catalog_path, progress_path);
  }

  SetTargetFPS(fps);
#if defined(PLATFORM_ANDROID)
  InitWindow(0, 0, "Color Circles");
#else
  InitWindow(800, 600, "Color Circles");
#endif
  ReCalc();

  Grid grid = {0};
  screen_canvas.size = (PixelSize){GetScreenWidth(), GetScreenHeight()};
  PositionCanvases(&grid);
  if (puzzle_path != NULL && !LoadPuzzleFile(&grid, puzzle_path)) {
    fprintf(stderr, "failed to load puzzle: %s\n", puzzle_path);
    CloseWindow();
    return 1;
  }

  AppScreen screen = puzzle_path != NULL ? SCREEN_PLAYING : SCREEN_MENU;
  GridPos last_cross_grid = {-1, -1};
  bool cross_drag_active = false;
  bool cross_drag_marked = false;
  bool show_answer = true;
  while (!WindowShouldClose()) {
    if (screen == SCREEN_MENU) {
      if (UpdateMenu(&session, &grid)) {
        screen = SCREEN_PLAYING;
        show_answer = true;
        cross_drag_active = false;
        last_cross_grid = (GridPos){-1, -1};
      }
    } else if (puzzle_path == NULL && IsKeyPressed(KEY_M)) {
      screen = SCREEN_MENU;  /* unfinished puzzle is not saved; it comes up again next time */
    } else {
      if (IsKeyPressed(KEY_R)) {
        bool reset;
        if (puzzle_path != NULL) {
          reset = LoadPuzzleFile(&grid, puzzle_path);
        } else {
          /* skip past the current puzzle, so a failed one is not served again immediately */
          uint32_t current_id = session.catalog.entries[session.current_entry].id;
          reset = StartNextPuzzle(&session, &grid, session.difficulty, current_id);
        }
        if (reset) show_answer = true;
      }
      if (grid.lives == 0 && IsKeyPressed(KEY_V)) show_answer = !show_answer;
      GridPos mouse_grid = ScreenToGrid((ScreenPos){GetMouseX(), GetMouseY()}, grid.canvas);
      if (IsMouseButtonPressed(MOUSE_RIGHT_BUTTON)) {
        cross_drag_active = mouse_grid.x >= 0 && mouse_grid.y >= 0;
        if (cross_drag_active) {
          cross_drag_marked = !grid.crosses[GRID_IDX(mouse_grid.x, mouse_grid.y)];
          ToggleCross(&grid, mouse_grid);
        }
        last_cross_grid = mouse_grid;
      } else if (IsMouseButtonDown(MOUSE_RIGHT_BUTTON)) {
        if (mouse_grid.x != last_cross_grid.x || mouse_grid.y != last_cross_grid.y) {
          if (cross_drag_active) SetCross(&grid, mouse_grid, cross_drag_marked);
          last_cross_grid = mouse_grid;
        }
      } else {
        last_cross_grid = (GridPos){-1, -1};
        cross_drag_active = false;
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) HandleCircleClick(&grid, mouse_grid);
      }

      /* autosave: record the puzzle the moment it is solved */
      if (puzzle_path == NULL && !session.recorded && IsComplete(&grid) && grid.lives > 0) {
        session.recorded = true;
        if (!PuzzleProgressMarkComplete(&session.progress, session.progress_path,
                                        &session.catalog.entries[session.current_entry])) {
          session.save_failed = true;
          fprintf(stderr, "could not save progress to %s\n", session.progress_path);
        }
      }
    }

    BeginDrawing();
    ClearBackground((Color){46, 46, 46, max_a});
    if (screen == SCREEN_MENU) {
      DrawMenu(&session);
    } else {
      DrawGameGrid(&grid, grid.lives == 0 && show_answer);
      DrawGameStatus(&grid, show_answer);
      if (puzzle_path == NULL) {
        const int note_size = square_length / 4;
        const int left = grid.lives_canvas.origin.x + note_size;
        const int top = grid.lives_canvas.origin.y + square_length * 15 / 100;
        DrawText("M: menu", left, top, note_size, GRAY);
        if (session.save_failed)
          DrawText("Progress not saved!", left, top + square_length * 4 / 10, note_size, RED);
        const char* tag = TextFormat("%s #%u%s", difficulty_names[session.difficulty],
                                     (unsigned int)session.catalog.entries[session.current_entry].id,
                                     session.replaying ? " (replay)" : "");
        DrawText(tag,
                 grid.lives_canvas.origin.x + grid.lives_canvas.size.width -
                     MeasureText(tag, note_size) - note_size,
                 top, note_size, GRAY);
      }
      if (IsComplete(&grid) && grid.lives > 0) {
        const char* message = puzzle_path != NULL ? "Puzzle complete! Press R to play again"
                                                  : "Puzzle complete! R: next puzzle   M: menu";
        int width = MeasureText(message, square_length / 2);
        DrawText(message, (GetScreenWidth() - width) / 2,
                 grid.canvas.origin.y + grid.canvas.size.height / 2, square_length / 2, RAYWHITE);
      }
    }
    EndDrawing();
  }

  CloseWindow();
  PuzzleProgressFree(&session.progress);
  PuzzleCatalogFree(&session.catalog);
  return 0;
}
#endif
