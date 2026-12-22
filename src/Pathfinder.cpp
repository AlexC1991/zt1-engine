#include "Pathfinder.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <queue>
#include <unordered_map>

#include "Features.hpp"
#include "LabTrace.hpp"

namespace Pathfinder {

namespace {
constexpr float kDiagonal = 1.41421356f;

// Reused between searches: a search marks what it touched with its own
// generation, so nothing needs clearing
struct Scratch {
  int width = 0, height = 0;
  uint32_t generation = 0;
  std::vector<uint32_t> seen, closed;
  std::vector<float> cost;
  std::vector<int> from;
  void ready(int w, int h) {
    if (w != width || h != height) {
      width = w;
      height = h;
      size_t n = static_cast<size_t>(w) * h;
      seen.assign(n, 0);
      closed.assign(n, 0);
      cost.assign(n, 0);
      from.assign(n, -1);
      generation = 0;
    }
    if (++generation == 0) {
      std::fill(seen.begin(), seen.end(), 0);
      std::fill(closed.begin(), closed.end(), 0);
      generation = 1;
    }
  }
};
thread_local Scratch scratch;

float octile(int x, int y, int gx, int gy) {
  float dx = static_cast<float>(std::abs(x - gx)), dy = static_cast<float>(std::abs(y - gy));
  return std::max(dx, dy) + (kDiagonal - 1.0f) * std::min(dx, dy);
}
} // namespace

std::function<bool()> wantSearch;
std::function<void(const Search &)> searched;

namespace {
bool findTiles(int width, int height, int sx, int sy, int gx, int gy, const Pass &pass, const Step &step,
               std::vector<std::pair<int, int>> &out, int maxNodes, const Cost &tileCost, Search *rec);
}

// (the search, kept when the Lab's watching whoever's asking)
bool find(int width, int height, int sx, int sy, int gx, int gy, const Pass &pass,
          const Step &step, std::vector<std::pair<int, int>> &out, int maxNodes,
          const Cost &tileCost) {
  if (!LabTrace::on || !searched || (wantSearch && !wantSearch()))
    return findTiles(width, height, sx, sy, gx, gy, pass, step, out, maxNodes, tileCost, nullptr);
  ZT_FN("", "Finds a route (A*)");
  Search rec;
  rec.width = width, rec.height = height, rec.sx = sx, rec.sy = sy, rec.gx = gx, rec.gy = gy;
  rec.maxNodes = maxNodes;
  auto t0 = std::chrono::steady_clock::now();
  bool ok = findTiles(width, height, sx, sy, gx, gy, pass, step, out, maxNodes, tileCost, &rec);
  rec.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  rec.found = ok;
  rec.route = out;
  if (rec.why.empty())
    rec.why = ok ? "found" : rec.gaveUp ? "gave up: looked at its limit of tiles" : "no way there: everywhere it could reach was looked at";
  // (kept first: stopped at the step below, the search is there to see)
  searched(rec);
  ZT_STEP("", "Route search done", {"from x", sx}, {"from y", sy}, {"to x", gx}, {"to y", gy}, {"result", rec.why},
          {"tiles looked at", static_cast<int>(rec.closed.size())}, {"limit", maxNodes},
          {"route tiles", static_cast<int>(out.size())}, {"couldn't enter", static_cast<int>(rec.blocked.size())},
          {"steps refused", static_cast<int>(rec.walls.size())}, {"ms", rec.ms});
  return ok;
}

namespace {
bool findTiles(int width, int height, int sx, int sy, int gx, int gy, const Pass &pass, const Step &step,
               std::vector<std::pair<int, int>> &out, int maxNodes, const Cost &tileCost, Search *rec) {
  out.clear();
  if (sx < 0 || sy < 0 || gx < 0 || gy < 0 || sx >= width || sy >= height || gx >= width ||
      gy >= height) {
    if (rec)
      rec->why = "the start or the goal is off the map";
    return false;
  }
  if (sx == gx && sy == gy) {
    out.push_back({sx, sy});
    if (rec)
      rec->why = "already there";
    return true;
  }
  Scratch &s = scratch;
  s.ready(width, height);
  const uint32_t g = s.generation;
  struct Node {
    float f;
    int index;
    bool operator>(const Node &o) const { return f > o.f; }
  };
  std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
  int start = sy * width + sx, goal = gy * width + gx;
  s.seen[start] = g;
  s.cost[start] = 0;
  s.from[start] = -1;
  open.push({octile(sx, sy, gx, gy), start});
  auto ok = [&](int x, int y) {
    return (x == gx && y == gy) || pass(x, y);
  };
  int expanded = 0;
  while (!open.empty() && expanded < maxNodes) {
    Node n = open.top();
    open.pop();
    if (s.closed[n.index] == g)
      continue;
    s.closed[n.index] = g;
    expanded++;
    if (rec)
      rec->closed.push_back(n.index);
    if (n.index == goal)
      break;
    int x = n.index % width, y = n.index / width;
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++) {
        if (dx == 0 && dy == 0)
          continue;
        int nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= width || ny >= height)
          continue;
        int ni = ny * width + nx;
        if (s.closed[ni] == g)
          continue;
        if (!ok(nx, ny)) {
          // (a tile beside it it can't go onto: the straight ones are what
          // stop it; the diagonals' corners are covered by those)
          if (rec && (dx == 0 || dy == 0))
            rec->blocked.push_back(ni);
          continue;
        }
        float c;
        if (dx != 0 && dy != 0) {
          // Both ways round the corner must be open
          if (!pass(nx, y) || !pass(x, ny) || !step(x, y, nx, y) || !step(nx, y, nx, ny) ||
              !step(x, y, x, ny) || !step(x, ny, nx, ny))
            continue;
          c = kDiagonal;
        } else {
          if (!step(x, y, nx, ny)) {
            // (onto a tile it could stand on, but not across this edge: a
            // fence, a cliff)
            if (rec)
              rec->walls.push_back({n.index, ni});
            continue;
          }
          c = 1.0f;
        }
        if (tileCost)
          c *= tileCost(nx, ny);
        float total = s.cost[n.index] + c;
        if (s.seen[ni] == g && total >= s.cost[ni])
          continue;
        s.seen[ni] = g;
        s.cost[ni] = total;
        s.from[ni] = n.index;
        open.push({total + octile(nx, ny, gx, gy), ni});
      }
  }
  if (rec) {
    rec->gaveUp = expanded >= maxNodes && s.closed[goal] != g;
    // (still open: not yet looked at)
    while (!open.empty()) {
      if (s.closed[open.top().index] != g)
        rec->open.push_back(open.top().index);
      open.pop();
    }
    auto tidy = [](std::vector<int> &v) {
      std::sort(v.begin(), v.end());
      v.erase(std::unique(v.begin(), v.end()), v.end());
    };
    tidy(rec->open);
    tidy(rec->blocked);
    // (a tile it went onto after all, by another way, wasn't blocked)
    std::vector<int> seen(rec->closed);
    tidy(seen);
    rec->blocked.erase(std::remove_if(rec->blocked.begin(), rec->blocked.end(),
                                      [&](int i) { return std::binary_search(seen.begin(), seen.end(), i); }),
                       rec->blocked.end());
    std::sort(rec->walls.begin(), rec->walls.end());
    rec->walls.erase(std::unique(rec->walls.begin(), rec->walls.end()), rec->walls.end());
  }
  if (s.closed[goal] != g)
    return false;
  for (int at = goal; at >= 0; at = s.from[at]) {
    out.push_back({at % width, at / width});
    if (at == start)
      break;
  }
  std::reverse(out.begin(), out.end());
  return true;
}
} // namespace

int wayOf(int dx, int dy) {
  if (dx == 0 && dy == 0)
    return -1;
  static const int ways[3][3] = {{7, 0, 1}, {6, -1, 2}, {5, 4, 3}};
  return ways[(dy > 0) - (dy < 0) + 1][(dx > 0) - (dx < 0) + 1];
}

bool arrived(float x, float y, float gx, float gy, float within) {
  if (Features::smoothRoutes)
    return std::hypot(x - gx, y - gy) < within;
  return std::floor(x) == std::floor(gx) && std::floor(y) == std::floor(gy);
}

bool findAsOriginal(int width, int height, int sx, int sy, int gx, int gy, const Unit &unit,
                    std::vector<std::pair<int, int>> &out, int maxNodes, std::vector<int> *levels, bool *nearest) {
  if (nearest)
    *nearest = false;
  constexpr int kNoWay = 20; // zoo.exe 0x635494
  out.clear();
  if (levels)
    levels->clear();
  const int gz = levels ? unit.toLevel : 0, sz = levels ? unit.fromLevel : 0;
  const int low = std::min(sz, gz), high = std::max(sz, gz);
  auto on = [&](int x, int y) { return x >= 0 && y >= 0 && x < width && y < height; };
  if (!on(sx, sy) || !on(gx, gy))
    return false;
  struct Node {
    double f = 0, g = 0, h = 0;
    int x = 0, y = 0, z = 0, from = -1, way = -1, rise = 0;
    int state = 0; // 0 new, 1 open, 2 looked at
  };
  thread_local std::vector<Node> nodes;
  thread_local std::vector<int> heap;
  thread_local std::unordered_map<int, int> known;
  nodes.clear();
  heap.clear();
  known.clear();
  auto nodeOf = [&](int x, int y, int z) {
    auto [it, fresh] = known.try_emplace((x * height + y) * (high - low + 1) + z - low, static_cast<int>(nodes.size()));
    if (fresh) {
      Node n;
      n.x = x;
      n.y = y;
      n.z = z;
      n.h = 2.0 * (std::abs(x - gx) + std::abs(y - gy) + std::abs(z - gz));
      nodes.push_back(n);
    }
    return it->second;
  };
  // A straight step's way out of a tile (0x4145da)
  auto wayOut = [&](int x, int y, int way) {
    const int nx = x + wayX[way], ny = y + wayY[way];
    if (!on(nx, ny) || !unit.step(x, y, nx, ny))
      return kNoWay;
    if (unit.facing >= 0 && x == sx && y == sy) {
      const int turn = std::abs(unit.facing - way);
      if (turn == 2 || turn == 6)
        return 2;
      if (turn > 2 && turn < 6)
        return 4;
    }
    return 1;
  };
  auto stepCost = [&](int x, int y, int way) {
    const int nx = x + wayX[way], ny = y + wayY[way];
    int cost;
    if (way % 2 == 0) {
      cost = wayOut(x, y, way);
    } else {
      const int across = wayX[way] > 0 ? 2 : 6, along = wayY[way] > 0 ? 4 : 0;
      cost = std::max({wayOut(x, y, across), wayOut(x, y, along), wayOut(nx, y, along), wayOut(x, ny, across)});
      if (unit.path(x, y) && unit.path(nx, ny) && !(unit.path(nx, y) && unit.path(x, ny)))
        cost += 13;
    }
    return std::min(kNoWay, cost >= kNoWay ? kNoWay : cost + unit.entry(nx, ny));
  };
  auto later = [&](int a, int b) { return nodes[a].f > nodes[b].f; };
  int at = nodeOf(sx, sy, sz);
  nodes[at].state = 2;
  nodes[at].way = unit.facing;
  int near = at; // (0x414eed: the least estimate of those looked at)
  while (nodes[at].x != gx || nodes[at].y != gy || nodes[at].z != gz) {
    if (static_cast<int>(nodes.size()) > maxNodes)
      return false;
    const int x = nodes[at].x, y = nodes[at].y, z = nodes[at].z;
    for (int rise = z > low ? -1 : 0; rise <= (z < high ? 1 : 0); rise++)
      for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++) {
          const int way = wayOf(dx, dy);
          if (way < 0 || !on(x + dx, y + dy))
            continue;
          const int cost = stepCost(x, y, way);
          if (cost >= kNoWay)
            continue;
          static const double lengths[4] = {0.0, 1.0, 1.414213562373, 1.732050807569}; // zoo.exe 0x635460
          double each = lengths[1 + way % 2 + std::abs(rise)];
          if (unit.swims && way != nodes[at].way)
            each += 0.1; // zoo.exe 0x6354c8
          if (unit.swims && rise != nodes[at].rise)
            each += 0.1;
          const double g = nodes[at].g + cost * each;
          const int n = nodeOf(x + dx, y + dy, z + rise);
          if (nodes[n].state != 0 && g >= nodes[n].g)
            continue;
          nodes[n].g = g;
          nodes[n].f = g + nodes[n].h;
          nodes[n].from = at;
          nodes[n].way = way;
          nodes[n].rise = rise;
          if (nodes[n].state == 1) {
            std::make_heap(heap.begin(), heap.end(), later);
          } else {
            nodes[n].state = 1;
            heap.push_back(n);
            std::push_heap(heap.begin(), heap.end(), later);
          }
        }
    if (heap.empty()) {
      if (!nearest || nodes[near].from < 0)
        return false;
      *nearest = true;
      at = near;
      break;
    }
    std::pop_heap(heap.begin(), heap.end(), later);
    at = heap.back();
    heap.pop_back();
    nodes[at].state = 2;
    if (nodes[at].h < nodes[near].h)
      near = at;
  }
  // (0x41580f lays it back from the goal: a tile bettered since may lead on
  // to one found from it, never round to itself - the costs are all over 0)
  for (; at >= 0; at = nodes[at].from) {
    out.push_back({nodes[at].x, nodes[at].y});
    if (levels)
      levels->push_back(nodes[at].z);
  }
  std::reverse(out.begin(), out.end());
  if (levels)
    std::reverse(levels->begin(), levels->end());
  return true;
}

void walkTiles(const Walk &unit, const std::vector<std::pair<float, float>> &route, size_t end, float distance,
               int margin, bool swims) {
  const float m = margin / 64.0f, last = 1.0f / 64.0f; // (its place is whole 64ths: 0 to 63)
  end = std::min(end, route.size());
  if (swims && unit.z && unit.levels && unit.levels->size() == route.size()) {
    // (each leg one line, a level a quarter of a tile, from where the last
    // one ended: 0x497816)
    constexpr float grain = 1.0f / 256.0f;
    while (unit.at < end) {
      const auto [cx, cy] = std::make_pair(std::floor(unit.x), std::floor(unit.y));
      const auto [tx, ty] = route[unit.at];
      const int level = (*unit.levels)[unit.at], here = static_cast<int>(std::floor(*unit.z + 1e-4f));
      if (cx == std::floor(tx) && cy == std::floor(ty) && here == level) {
        unit.at++;
        continue;
      }
      if (distance <= 0.0f)
        return;
      float lx = std::floor(tx) - cx, ly = std::floor(ty) - cy, lz = static_cast<float>(level - here);
      if (unit.at > 0) {
        lx = std::floor(tx) - std::floor(route[unit.at - 1].first);
        ly = std::floor(ty) - std::floor(route[unit.at - 1].second);
        lz = static_cast<float>(level - (*unit.levels)[unit.at - 1]);
      }
      const float length = std::sqrt(lx * lx + ly * ly + lz * lz / 16.0f), go = std::min(distance, grain);
      if (length <= 0.0f)
        return;
      const float flat = std::hypot(lx, ly);
      if (flat > 0.0f) {
        unit.fx = lx / flat;
        unit.fy = ly / flat;
      }
      // (each way no further than its tile, or level: rounding never takes it past)
      auto toward = [&](float &v, float by, float tile) {
        v = by > 0 ? std::min(v + by, tile + 1.0f - last) : by < 0 ? std::max(v + by, tile) : v;
      };
      toward(unit.x, lx / length * go, std::floor(tx));
      toward(unit.y, ly / length * go, std::floor(ty));
      toward(*unit.z, lz / length * go, static_cast<float>(level));
      distance -= go;
      if (const int nx = static_cast<int>(std::floor(unit.x)), ny = static_cast<int>(std::floor(unit.y));
          nx != static_cast<int>(cx) || ny != static_cast<int>(cy))
        unit.way = wayOf(nx - static_cast<int>(cx), ny - static_cast<int>(cy));
    }
    return;
  }
  for (int guard = 0; guard < 256 && unit.at < end; guard++) {
    const int cx = static_cast<int>(std::floor(unit.x)), cy = static_cast<int>(std::floor(unit.y));
    const int tx = static_cast<int>(std::floor(route[unit.at].first)),
              ty = static_cast<int>(std::floor(route[unit.at].second));
    if (cx == tx && cy == ty) {
      unit.at++;
      continue;
    }
    if (distance <= 0.0f)
      return;
    const int ahead = wayOf(tx - cx, ty - cy);
    int way = ahead;
    const float u = unit.x - cx, v = unit.y - cy;
    float left = 1e9f; // to the end of the corner it's cutting
    if (swims) {
      // (the leg's way, from the tile it left)
      if (unit.at > 0)
        if (const int leg = wayOf(tx - static_cast<int>(std::floor(route[unit.at - 1].first)),
                                  ty - static_cast<int>(std::floor(route[unit.at - 1].second)));
            leg % 2 == 1 && (ahead == leg || ahead == (leg + 1) % 8 || ahead == leg - 1))
          way = leg;
    } else if (unit.way >= 0 && ahead % 2 == 0 && unit.way % 2 == 0 && ahead % 4 != unit.way % 4) {
      const float side = ahead % 4 == 0 ? u : v;
      constexpr float close = 1e-4f;
      int push = 0;
      if (side > 1.0f - m + close) {
        push = -1;
        left = side - (1.0f - m);
      } else if (side < m - close) {
        push = 1;
        left = m - side;
      }
      if (push)
        way = ahead % 4 == 0 ? wayOf(push, wayY[ahead]) : wayOf(wayX[ahead], push);
    }
    const int dx = wayX[way], dy = wayY[way];
    unit.fx = dx && dy ? dx * 0.70710678f : static_cast<float>(dx);
    unit.fy = dx && dy ? dy * 0.70710678f : static_cast<float>(dy);
    const float each = swims && dx && dy ? 0.70710678f : 1.0f;
    const float toX = dx > 0 ? 1.0f - u : dx < 0 ? u + last : 1e9f, toY = dy > 0 ? 1.0f - v : dy < 0 ? v + last : 1e9f;
    const float go = std::min({distance * each, left, toX, toY});
    unit.x = go >= toX ? (dx > 0 ? cx + 1.0f : cx - last) : unit.x + dx * go;
    unit.y = go >= toY ? (dy > 0 ? cy + 1.0f : cy - last) : unit.y + dy * go;
    distance -= go / each;
    const int nx = static_cast<int>(std::floor(unit.x)), ny = static_cast<int>(std::floor(unit.y));
    if (nx != cx || ny != cy)
      unit.way = wayOf(nx - cx, ny - cy);
  }
}

bool findGraph(int nodes, int start, int goal, const Next &next, const Guess &guess,
               std::vector<int> &out, int maxNodes) {
  out.clear();
  if (start < 0 || goal < 0 || start >= nodes || goal >= nodes)
    return false;
  std::vector<float> cost(static_cast<size_t>(nodes), 1e30f);
  std::vector<int> from(static_cast<size_t>(nodes), -1);
  std::vector<char> closed(static_cast<size_t>(nodes), 0);
  struct Node {
    float f;
    int index;
    bool operator>(const Node &o) const { return f > o.f; }
  };
  std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
  cost[start] = 0;
  open.push({guess(start), start});
  std::vector<std::pair<int, float>> around;
  int expanded = 0;
  while (!open.empty() && expanded < maxNodes) {
    Node n = open.top();
    open.pop();
    if (closed[n.index])
      continue;
    closed[n.index] = 1;
    expanded++;
    if (n.index == goal)
      break;
    around.clear();
    next(n.index, around);
    for (auto [m, c] : around) {
      if (closed[m])
        continue;
      float total = cost[n.index] + c;
      if (total >= cost[m])
        continue;
      cost[m] = total;
      from[m] = n.index;
      open.push({total + guess(m), m});
    }
  }
  if (!closed[goal])
    return false;
  for (int at = goal; at >= 0; at = from[at]) {
    out.push_back(at);
    if (at == start)
      break;
  }
  std::reverse(out.begin(), out.end());
  return true;
}

// Through the tiles a segment crosses (in order), each crossing checked
bool clearLine(float x0, float y0, float x1, float y1, const Pass &pass, const Step &step) {
  int x = static_cast<int>(std::floor(x0)), y = static_cast<int>(std::floor(y0));
  int ex = static_cast<int>(std::floor(x1)), ey = static_cast<int>(std::floor(y1));
  float dx = x1 - x0, dy = y1 - y0;
  int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
  float tdx = dx != 0 ? std::fabs(1.0f / dx) : 1e30f;
  float tdy = dy != 0 ? std::fabs(1.0f / dy) : 1e30f;
  float tx = dx != 0 ? ((sx > 0 ? (x + 1 - x0) : (x0 - x)) * tdx) : 1e30f;
  float ty = dy != 0 ? ((sy > 0 ? (y + 1 - y0) : (y0 - y)) * tdy) : 1e30f;
  for (int guard = 0; guard < 1000 && (x != ex || y != ey); guard++) {
    if (std::fabs(tx - ty) < 1e-5f) {
      // Through a corner: both ways round it must be open
      if (!pass(x + sx, y) || !pass(x, y + sy) || !step(x, y, x + sx, y) ||
          !step(x, y, x, y + sy) || !step(x + sx, y, x + sx, y + sy) ||
          !step(x, y + sy, x + sx, y + sy))
        return false;
      x += sx;
      y += sy;
      tx += tdx;
      ty += tdy;
    } else if (tx < ty) {
      if (!step(x, y, x + sx, y))
        return false;
      x += sx;
      tx += tdx;
    } else {
      if (!step(x, y, x, y + sy))
        return false;
      y += sy;
      ty += tdy;
    }
    if ((x != ex || y != ey) && !pass(x, y))
      return false;
  }
  return true;
}

void smooth(std::vector<std::pair<float, float>> &points, const Pass &pass, const Step &step) {
  if (points.size() < 3)
    return;
  std::vector<std::pair<float, float>> out{points.front()};
  size_t at = 0;
  while (at + 1 < points.size()) {
    // The farthest point it can see from here
    size_t next = at + 1;
    for (size_t j = points.size() - 1; j > at + 1; j--)
      if (clearLine(points[at].first, points[at].second, points[j].first, points[j].second, pass,
                    step)) {
        next = j;
        break;
      }
    out.push_back(points[next]);
    at = next;
  }
  points = out;
}

} // namespace Pathfinder
