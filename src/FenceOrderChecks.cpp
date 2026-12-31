// Which side of a fence things show on (ZT_FENCE_CHECKS=1 with --panel-shots
// <out> <map>, on the flat lab): a pen of 20 x 20 tiles, an animal stood
// against the middle of each of its four sides facing all eight ways, and the
// picture compared, pixel by pixel, with the original's rule (measured
// 2026-12-31 in the Lab's Play original, zoo.exe 0x491210: Fences.cpp
// sideOfFences): over the ground and the fences behind it, under the ones in
// front, and nothing of it on the grass past a front fence's foot. The rule's
// picture is put together from three: the pen without the animal, the animal
// without the pen, and the bare grass. Every land animal by one fence; a few
// by every kind of fence; and with the view turned each way.
// <out>/fence-checks.txt is the report, fence-<n>.bmp the first wrong ones.
#include "Features.hpp"
#include "RenderSettings.hpp"
#include "World.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

int runFenceOrderChecks(World &world, SDL_Renderer *renderer, const std::string &outDir,
                        const std::function<void(float, float)> &draw) {
  std::ofstream report(outDir + "/fence-checks.txt");
  int passed = 0, total = 0, saved = 0;
  Features::dayNightLighting = false; // (its shadows fall outside the fence)
  auto &fences = world.getFences();
  auto &animals = world.getAnimals();
  WorldMap &map = world.getMap();
  const int kPen = 20, x0 = map.getWidth() / 2 - kPen / 2, y0 = map.getHeight() / 2 - kPen / 2;
  const float midX = x0 + kPen * 0.5f, midY = y0 + kPen * 0.5f;
  for (int id : [&] { std::vector<int> all; for (const auto &m : animals.members()) all.push_back(m.id); return all; }())
    animals.remove(id);
  world.setPaused(true);

  int drag = 990000;
  auto pen = [&](int type) { // (-1: taken down)
    for (int k = 0; k < kPen; k++)
      for (const Fences::Edge &e : {Fences::Edge{true, x0 + k, y0}, Fences::Edge{true, x0 + k, y0 + kPen},
                                    Fences::Edge{false, x0, y0 + k}, Fences::Edge{false, x0 + kPen, y0 + k}}) {
        if (type >= 0)
          fences.place(e, type, drag, map);
        else
          fences.remove(e, map);
      }
    drag++;
    for (int id : fences.updateExhibits(map, 1, 0, 1))
      fences.finishExhibit(id, "Fence test", map);
    world.reindex();
  };
  int w = 0, h = 0;
  SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
  using Picture = std::vector<Uint32>;
  auto shot = [&] {
    Picture p(static_cast<size_t>(w) * h);
    draw(midX, midY);
    ZT_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, p.data(), w * 4);
    return p;
  };
  auto differ = [](Uint32 a, Uint32 b) {
    for (int c = 0; c < 24; c += 8)
      if (std::abs(static_cast<int>(a >> c & 255) - static_cast<int>(b >> c & 255)) > 2)
        return true;
    return false;
  };
  auto save = [&](const Picture &is, const Picture &want) {
    if (saved >= 12)
      return;
    SDL_Surface *s = SDL_CreateSurface(w, h * 2, SDL_PIXELFORMAT_ARGB8888);
    for (int y = 0; y < h; y++) {
      std::copy_n(is.data() + static_cast<size_t>(y) * w, w, reinterpret_cast<Uint32 *>(static_cast<Uint8 *>(s->pixels) + y * s->pitch));
      std::copy_n(want.data() + static_cast<size_t>(y) * w, w, reinterpret_cast<Uint32 *>(static_cast<Uint8 *>(s->pixels) + (y + h) * s->pitch));
    }
    SDL_SaveBMP(s, (outDir + "/fence-" + std::to_string(++saved) + ".bmp").c_str());
    SDL_DestroySurface(s);
  };

  const float kOff = 0.3125f; // (20/64 of a tile: the original's lane)
  const SDL_FPoint places[4] = {{x0 + kOff, midY + 0.5f}, {midX + 0.5f, y0 + kPen - kOff},
                                {midX + 0.5f, y0 + kOff}, {x0 + kPen - kOff, midY + 0.5f}};
  const char *names[4] = {"low x", "high y", "low y", "high x"};
  auto stand = [&](int id, int side, int way) {
    Animals::Member &m = *animals.member(id);
    const float a = way * 3.14159265f / 4.0f;
    m.x = places[side].x, m.y = places[side].y;
    m.fx = std::sin(a), m.fy = -std::cos(a);
  };
  auto run = [&](int fence, const std::vector<int> &species) {
    // (the pen's corners as the view's turned: left, top, right, bottom)
    pen(fence);
    const Picture fenced = shot();
    const float level = static_cast<float>(map.getTile(x0, y0)->cornerHeight[0]);
    SDL_Point c[4];
    for (int k = 0; k < 4; k++)
      world.pointToWindow(static_cast<float>(x0 + (k == 1 || k == 2 ? kPen : 0)), static_cast<float>(y0 + (k >= 2 ? kPen : 0)), level,
                          c[k].x, c[k].y);
    const SDL_Point left = *std::min_element(c, c + 4, [](SDL_Point a, SDL_Point b) { return a.x < b.x; });
    const SDL_Point right = *std::max_element(c, c + 4, [](SDL_Point a, SDL_Point b) { return a.x < b.x; });
    const SDL_Point top = *std::min_element(c, c + 4, [](SDL_Point a, SDL_Point b) { return a.y < b.y; });
    const SDL_Point bottom = *std::max_element(c, c + 4, [](SDL_Point a, SDL_Point b) { return a.y < b.y; });
    pen(-1);
    const Picture bare = shot();
    auto between = [](SDL_Point a, SDL_Point b, float x) { return a.y + (b.y - a.y) * (x - a.x) / static_cast<float>(b.x - a.x); };
    for (int t : species) {
      const int id = animals.adopt(t, false, midX, midY, map, fences, true);
      if (!animals.member(id))
        continue;
      std::vector<Picture> alone;
      for (int side = 0; side < 4; side++)
        for (int way = 0; way < 8; way++) {
          stand(id, side, way);
          alone.push_back(shot());
        }
      pen(fence);
      for (int side = 0; side < 4; side++) {
        int most = 0, at = -1, shown = 0;
        for (int way = 0; way < 8; way++) {
          stand(id, side, way);
          const Picture is = shot(), &animal = alone[side * 8 + way];
          Picture want = is;
          int wrong = 0;
          for (int x = std::max(0, left.x + 1); x < std::min(w, right.x); x++) {
            const float mid = x + 0.5f;
            const float front = mid < bottom.x ? between(left, bottom, mid) : between(bottom, right, mid);
            const float back = mid < top.x ? between(left, top, mid) : between(top, right, mid);
            if (front - back < 190)
              continue; // (near a corner the two rows of fence overlap)
            for (int y = std::max(0, static_cast<int>(back) - 130); y < std::min(h, static_cast<int>(front) + 200); y++) {
              const size_t k = static_cast<size_t>(y) * w + x;
              const bool isFence = differ(fenced[k], bare[k]), isAnimal = differ(animal[k], bare[k]);
              shown += isAnimal;
              if (std::fabs(y + 0.5f - front) <= 1.5f)
                continue; // (the line itself, to a pixel)
              if (y > front)
                want[k] = fenced[k];
              else if (y > (front + back) * 0.5f)
                want[k] = isFence ? fenced[k] : animal[k];
              else
                want[k] = isAnimal ? animal[k] : fenced[k];
              wrong += differ(is[k], want[k]);
            }
          }
          if (wrong > most)
            most = wrong, at = way;
          if (wrong > 0)
            save(is, want);
        }
        ++total;
        passed += most == 0 && shown > 100;
        report << (most == 0 && shown > 100 ? "PASS " : "FAIL ") << animals.types()[t].displayName << " by " << fences.types()[fence].key
               << ", " << names[side] << " side, view " << world.getRenderer().getRotation()
               << ": " << most << " pixels wrong" << (at >= 0 ? " facing " + std::to_string(at) : "") << "\n";
      }
      report.flush();
      animals.remove(id);
      pen(-1);
    }
  };
  std::vector<int> land, few;
  for (int t = 0; t < static_cast<int>(animals.types().size()); t++) {
    const auto &type = animals.types()[t];
    if (type.onlyUnderwater)
      continue;
    land.push_back(t);
    for (const char *n : {"elephant", "hippo", "lion", "trex"})
      if (type.key == n)
        few.push_back(t);
  }
  const int chain = fences.typeIndex("chainlnk");
  run(chain, land);
  for (int f = 0; f < static_cast<int>(fences.types().size()); f++)
    if (f != chain && !fences.types()[f].tank)
      run(f, few);
  for (int turn = 0; turn < 3; turn++) {
    world.rotateView(1);
    run(chain, few);
  }
  world.rotateView(1);
  report << passed << " of " << total << " passed\n";
  return passed == total ? 0 : 1;
}
