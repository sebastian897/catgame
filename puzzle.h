#ifndef CATGAME_PUZZLE_H
#define CATGAME_PUZZLE_H

#include <stdbool.h>
#include <stdint.h>

enum {
  PUZZLE_GRID_SIZE = 9
};

typedef struct PuzzleData {
  uint8_t cells[PUZZLE_GRID_SIZE * PUZZLE_GRID_SIZE];
  uint8_t solution_x[PUZZLE_GRID_SIZE];
  uint8_t solution_y[PUZZLE_GRID_SIZE];
} PuzzleData;

typedef struct PuzzlePosition {
  int x;
  int y;
} PuzzlePosition;

typedef struct PuzzleCandidateDomains {
  uint16_t rows[PUZZLE_GRID_SIZE][PUZZLE_GRID_SIZE];
} PuzzleCandidateDomains;

typedef struct PuzzleSolverStats {
  unsigned long nodes;
  unsigned long rejected_branches;
  int deepest_level;
} PuzzleSolverStats;

bool PuzzleSaveFile(const PuzzleData* puzzle, const char* path);
bool PuzzleLoadFile(PuzzleData* puzzle, const char* path);
bool PuzzleBuildCandidateDomains(const PuzzleData* puzzle,
                                 const PuzzlePosition placed[PUZZLE_GRID_SIZE],
                                 PuzzleCandidateDomains* domains,
                                 uint16_t* assigned_colors);
int PuzzleCountCandidateSquares(const uint16_t rows[PUZZLE_GRID_SIZE]);
int PuzzleMinimumCandidateCount(const PuzzleCandidateDomains* domains,
                                uint16_t assigned_colors);
void PuzzleRemovePlacementConflicts(PuzzleCandidateDomains* domains, int placed_color,
                                    PuzzlePosition position, uint16_t assigned_colors);
int PuzzleCountCandidateSolutions(const PuzzleCandidateDomains* domains,
                                  uint16_t assigned_colors, int limit, int depth,
                                  PuzzleSolverStats* stats);

#endif
