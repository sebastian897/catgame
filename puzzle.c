#include "puzzle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PUZZLE_CELL_INDEX(x, y) ((x) * PUZZLE_GRID_SIZE + (y))

int PuzzleCountCandidateSquares(const uint16_t rows[PUZZLE_GRID_SIZE]) {
  int count = 0;
  for (int row = 0; row < PUZZLE_GRID_SIZE; row++) {
    uint16_t candidates = rows[row];
    while (candidates != 0) {
      candidates &= (uint16_t)(candidates - 1);
      count++;
    }
  }
  return count;
}

int PuzzleMinimumCandidateCount(const PuzzleCandidateDomains* domains,
                                uint16_t assigned_colors) {
  int minimum = PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE + 1;
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    if ((assigned_colors & (uint16_t)(1u << color)) != 0) continue;
    int count = PuzzleCountCandidateSquares(domains->rows[color]);
    if (count == 0) return 0;
    if (count < minimum) minimum = count;
  }
  return minimum == PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE + 1 ? 0 : minimum;
}

void PuzzleRemovePlacementConflicts(PuzzleCandidateDomains* domains, int placed_color,
                                    PuzzlePosition position, uint16_t assigned_colors) {
  uint16_t column_bit = (uint16_t)(1u << position.y);
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    if (color == placed_color || (assigned_colors & (uint16_t)(1u << color)) != 0) continue;
    for (int row = 0; row < PUZZLE_GRID_SIZE; row++) {
      if (row == position.x)
        domains->rows[color][row] = 0;
      else
        domains->rows[color][row] &= (uint16_t)~column_bit;
    }
    if (position.x > 0 && position.y > 0)
      domains->rows[color][position.x - 1] &= (uint16_t)~(1u << (position.y - 1));
    if (position.x > 0 && position.y + 1 < PUZZLE_GRID_SIZE)
      domains->rows[color][position.x - 1] &= (uint16_t)~(1u << (position.y + 1));
    if (position.x + 1 < PUZZLE_GRID_SIZE && position.y > 0)
      domains->rows[color][position.x + 1] &= (uint16_t)~(1u << (position.y - 1));
    if (position.x + 1 < PUZZLE_GRID_SIZE && position.y + 1 < PUZZLE_GRID_SIZE)
      domains->rows[color][position.x + 1] &= (uint16_t)~(1u << (position.y + 1));
  }
}

bool PuzzleBuildCandidateDomains(const PuzzleData* puzzle,
                                 const PuzzlePosition placed[PUZZLE_GRID_SIZE],
                                 PuzzleCandidateDomains* domains,
                                 uint16_t* assigned_colors) {
  if (puzzle == NULL || placed == NULL || domains == NULL || assigned_colors == NULL)
    return false;
  memset(domains, 0, sizeof(*domains));
  *assigned_colors = 0;
  for (int x = 0; x < PUZZLE_GRID_SIZE; x++) {
    for (int y = 0; y < PUZZLE_GRID_SIZE; y++) {
      uint8_t cell = puzzle->cells[PUZZLE_CELL_INDEX(x, y)];
      if (cell == 0) continue;
      if (cell > PUZZLE_GRID_SIZE) return false;
      domains->rows[cell - 1][x] |= (uint16_t)(1u << y);
    }
  }

  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    PuzzlePosition position = placed[color];
    if (position.x < 0) continue;
    if (position.x >= PUZZLE_GRID_SIZE || position.y < 0 ||
        position.y >= PUZZLE_GRID_SIZE ||
        puzzle->cells[PUZZLE_CELL_INDEX(position.x, position.y)] != color + 1)
      return false;
    for (int other_color = 0; other_color < color; other_color++) {
      PuzzlePosition other = placed[other_color];
      if (other.x < 0) continue;
      if (other.x == position.x || other.y == position.y ||
          (abs(other.x - position.x) <= 1 && abs(other.y - position.y) <= 1))
        return false;
    }
    *assigned_colors |= (uint16_t)(1u << color);
  }

  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    if ((*assigned_colors & (uint16_t)(1u << color)) == 0) continue;
    PuzzleRemovePlacementConflicts(domains, color, placed[color], *assigned_colors);
  }
  return true;
}

int PuzzleCountCandidateSolutions(const PuzzleCandidateDomains* domains,
                                  uint16_t assigned_colors, int limit, int depth,
                                  PuzzleSolverStats* stats) {
  if (domains == NULL || stats == NULL || limit <= 0) return 0;
  stats->nodes++;
  if (depth > stats->deepest_level) stats->deepest_level = depth;

  int best_color = -1;
  int best_count = PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE + 1;
  for (int color = 0; color < PUZZLE_GRID_SIZE; color++) {
    if ((assigned_colors & (uint16_t)(1u << color)) != 0) continue;
    int count = PuzzleCountCandidateSquares(domains->rows[color]);
    if (count == 0) return 0;
    if (count < best_count) {
      best_color = color;
      best_count = count;
    }
  }
  if (best_color < 0) return 1;

  int solutions = 0;
  for (int row = 0; row < PUZZLE_GRID_SIZE && solutions < limit; row++) {
    for (int column = 0; column < PUZZLE_GRID_SIZE && solutions < limit; column++) {
      uint16_t column_bit = (uint16_t)(1u << column);
      if ((domains->rows[best_color][row] & column_bit) == 0) continue;
      PuzzleCandidateDomains next_domains = *domains;
      PuzzlePosition position = {row, column};
      uint16_t next_assigned = assigned_colors | (uint16_t)(1u << best_color);
      PuzzleRemovePlacementConflicts(&next_domains, best_color, position, next_assigned);
      int found = PuzzleCountCandidateSolutions(&next_domains, next_assigned,
                                                limit - solutions, depth + 1, stats);
      if (found == 0) stats->rejected_branches++;
      solutions += found;
    }
  }
  return solutions;
}

bool PuzzleSaveFile(const PuzzleData* puzzle, const char* path) {
  if (puzzle == NULL || path == NULL) return false;
  FILE* file = fopen(path, "w");
  if (file == NULL) return false;

  bool success = fprintf(file, "CATGAME_PUZZLE_V1\n") >= 0;
  for (int row = 0; row < PUZZLE_GRID_SIZE && success; row++) {
    for (int column = 0; column < PUZZLE_GRID_SIZE; column++) {
      uint8_t value = puzzle->cells[PUZZLE_CELL_INDEX(row, column)];
      if (value == 0 || value > PUZZLE_GRID_SIZE ||
          fprintf(file, "%s%u", column == 0 ? "" : ",", (unsigned int)value) < 0) {
        success = false;
        break;
      }
    }
    if (success && fputc('\n', file) == EOF) success = false;
  }
  for (int color = 0; color < PUZZLE_GRID_SIZE && success; color++) {
    if (puzzle->solution_x[color] >= PUZZLE_GRID_SIZE ||
        puzzle->solution_y[color] >= PUZZLE_GRID_SIZE ||
        puzzle->cells[PUZZLE_CELL_INDEX(puzzle->solution_x[color],
                                        puzzle->solution_y[color])] != color + 1 ||
        fprintf(file, "%u,%u\n", (unsigned int)puzzle->solution_x[color],
                (unsigned int)puzzle->solution_y[color]) < 0)
      success = false;
  }
  if (fclose(file) != 0) success = false;
  return success;
}

bool PuzzleLoadFile(PuzzleData* puzzle, const char* path) {
  if (puzzle == NULL || path == NULL) return false;
  FILE* file = fopen(path, "r");
  if (file == NULL) return false;

  PuzzleData loaded = {0};
  char line[256];
  bool valid = fgets(line, sizeof(line), file) != NULL &&
               strcmp(line, "CATGAME_PUZZLE_V1\n") == 0;
  for (int row = 0; row < PUZZLE_GRID_SIZE && valid; row++) {
    if (fgets(line, sizeof(line), file) == NULL) {
      valid = false;
      printf("1\n");
      break;
    }
    char* cursor = line;
    for (int column = 0; column < PUZZLE_GRID_SIZE; column++) {
      char* end = NULL;
      long value = strtol(cursor, &end, 10);
      if (end == cursor || value < 1 || value > PUZZLE_GRID_SIZE ||
          (column < PUZZLE_GRID_SIZE - 1 ? *end != ','
                                         : (*end != '\n' && *end != '\0'))) {
        valid = false;
        printf("2\n");
        break;
      }
      loaded.cells[PUZZLE_CELL_INDEX(row, column)] = (uint8_t)value;
      cursor = column < PUZZLE_GRID_SIZE - 1 ? end + 1 : end;
    }
  }
  for (int color = 0; color < PUZZLE_GRID_SIZE && valid; color++) {
    if (fgets(line, sizeof(line), file) == NULL) {
      valid = false;
      printf("3\n");
      break;
    }
    char* end = NULL;
    long row = strtol(line, &end, 10);
    if (end == line || *end != ',') {
      valid = false;
      printf("4\n");
      break;
    }
    char* column_end = NULL;
    long column = strtol(end + 1, &column_end, 10);
    if (column_end == end + 1 || (*column_end != '\n' && *column_end != '\0') ||
        row < 0 || row >= PUZZLE_GRID_SIZE || column < 0 || column >= PUZZLE_GRID_SIZE ||
        loaded.cells[PUZZLE_CELL_INDEX((int)row, (int)column)] != color + 1) {
      valid = false;
      printf("5\n");
      break;
    }
    loaded.solution_x[color] = (uint8_t)row;
    loaded.solution_y[color] = (uint8_t)column;
  }
  // printf("here\n");
  fclose(file);
  if (!valid) return false;
  *puzzle = loaded;
  return true;
}
