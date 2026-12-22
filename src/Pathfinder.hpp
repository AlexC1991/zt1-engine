#ifndef PATHFINDER_HPP
#define PATHFINDER_HPP

#include <functional>
#include <string>
#include <utility>
#include <vector>

// A* over the tile grid, for anything that walks (staff now; guests and
// animals later). Eight directions: a diagonal step only where both of the
// straight steps round its corner are allowed (no cutting past a fence end
// or a cliff). Then the route is pulled straight wherever there's a clear
// line, so walkers cross open ground on the diagonal rather than in steps.
namespace Pathfinder {
using Pass = std::function<bool(int x, int y)>;
using Step = std::function<bool(int x, int y, int nx, int ny)>;
// What entering a tile costs (1 = a path; open ground more), or none: all 1
using Cost = std::function<float(int x, int y)>;

// Tiles from start to goal (both included); the goal itself needn't pass
// (a keeper's gate tile, a fence it stands beside). False: no way there.
bool find(int width, int height, int sx, int sy, int gx, int gy, const Pass &pass,
          const Step &step, std::vector<std::pair<int, int>> &out, int maxNodes = 40000,
          const Cost &cost = nullptr);

// The original's route finder (zoo.exe 0x414d3f, settings read live 12-23):
// A* over a tile's 8 neighbours, west to east and north to south, its open
// tiles in a binary heap, its estimate 2 a tile, straight ones only. A step
// costs (its way out + the tile entered), 20 (0x635494) no way there, times
// 1 straight, 1.414 diagonal (0x4153e3): way out 1, off its first tile 2 a
// quarter turn from the way it faces and 4 further round when it walks about
// (0x4145da, +0x20f set by unitWalkAbout 0x43d948 only); a diagonal the
// dearest of the four ways round its corner, 13 more between two path tiles
// whose corner isn't all path. ours: no limit of 500 tiles looked at
struct Unit {
  std::function<int(int x, int y)> entry;  // what entering a tile costs (class slot 0x164), 20 not at all
  Step step;                               // over an edge (class slots 0x15c, 0x158)
  Pass path;                               // a path tile (+0x83 bit 3)
  int facing = -1;                         // the way it faces, walking about; else -1
  bool swims = false;                      // in a tank: 0.1 more a step for a change of way (0x493ac9)
  // In a tank a step can go up or down a level as well (0x41511e: each of the
  // 8 ways at three depths, never straight down), 1.732 for all three
  // (0x635460), 0.1 more for a change of rise or fall, and a level's 2 in the
  // estimate (0x493a19): a dive deeper than the way is long goes to and fro
  // till it's down. measured: the Lab's Play original 12-23, 132 routes read,
  // none ever turning back up. The levels it starts and ends on
  int fromLevel = 0, toLevel = 0;
};
// nearest: with no way there, the way to the tile looked at that's nearest
// the goal by the estimate (each across and down 2), the first of equals -
// the original's 4th argument (0x414ed1-0x414f42, kept by its caller
// 0x43cea4 at 0x4a17ea) - and true; none when that's its own tile. Set to
// whether the way ends short
bool findAsOriginal(int width, int height, int sx, int sy, int gx, int gy, const Unit &unit,
                    std::vector<std::pair<int, int>> &out, int maxNodes = 40000, std::vector<int> *levels = nullptr,
                    bool *nearest = nullptr);

// One of the 8 ways (0 -y, 1 +x-y, 2 +x ... 7 -x-y; -1 none) for a step
// (zoo.exe 0x4116a9), and the steps of each (0x630d44)
int wayOf(int dx, int dy);
// There yet? Smooth walking off, as the original's: a walk ends as it enters
// its goal's tile (zoo.exe 0x439cee), wherever in it; on, within so much of
// the point itself
bool arrived(float x, float y, float gx, float gy, float within);
inline constexpr int wayX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
inline constexpr int wayY[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

// A unit along its route's tiles as the original moves it (zoo.exe
// 0x439cee, 0x43a28c): in one of the 8 ways, the same step along each axis
// (a diagonal is 1.41 times as fast), its place inside the tile kept. Turned
// off a straight way it goes diagonally till it's clear of the tile's edge
// (margin / 64: 20, or 5 for a unit whose footprint is over 4), then
// straight; the tile entered, on to the next. In a tank (0x4973d9) straight
// for the next tile, no corners cut, a diagonal no faster, and a level up or
// down (16 of a tile's 64) on the same line: a leg's done at its tile and its
// level both (0x497713). measured: the
// Lab's Play original 12-23, 60 guests and 378 animals step by step.
// route: tile middles, its own tile first; at: the one it's going to; way:
// the way it last went onto a tile (+0x1d8). Goes on to end at most
struct Walk {
  float &x, &y, &fx, &fy;
  int &way;
  size_t &at;
  // (a tank animal's height over its floor, and each step's level)
  float *z = nullptr;
  const std::vector<int> *levels = nullptr;
};
void walkTiles(const Walk &unit, const std::vector<std::pair<float, float>> &route, size_t end, float distance,
               int margin, bool swims);

// A* over any graph of nodes (walkways: a ground and a deck layer):
// 'next' lists a node's neighbours with their step cost, 'guess' the
// remaining cost (never more than it really is)
using Next = std::function<void(int node, std::vector<std::pair<int, float>> &out)>;
using Guess = std::function<float(int node)>;
bool findGraph(int nodes, int start, int goal, const Next &next, const Guess &guess,
               std::vector<int> &out, int maxNodes = 80000);

// Whether a straight walk from one point to another (tiles) stays on
// passable tiles and crosses only allowed steps
bool clearLine(float x0, float y0, float x1, float y1, const Pass &pass, const Step &step);

// Drops waypoints that can be walked past in a straight line
void smooth(std::vector<std::pair<float, float>> &points, const Pass &pass, const Step &step);

// (the ZT1 Lab) A search as it went, kept to be seen: the tiles it looked
// at in the order it did, what was still open when it stopped, the tiles
// it couldn't go onto and the steps it couldn't take (a fence, a cliff
// edge), and how it ended. Tiles are y * width + x
struct Search {
  int width = 0, height = 0, sx = 0, sy = 0, gx = 0, gy = 0;
  bool found = false;
  bool gaveUp = false;      // stopped at maxNodes, still looking
  std::string why;          // how it ended, in words
  int maxNodes = 0;
  std::vector<int> closed;  // looked at, in order
  std::vector<int> open;    // still to look at
  std::vector<int> blocked; // couldn't go onto
  std::vector<std::pair<int, int>> walls; // couldn't step from a to b
  std::vector<std::pair<int, int>> route;
  double ms = 0;
};
// Set by the Lab: whether to keep this search (whoever's asking is being
// watched), and where to give it
extern std::function<bool()> wantSearch;
extern std::function<void(const Search &)> searched;
} // namespace Pathfinder

#endif // PATHFINDER_HPP
