// The round windows (ZT_ROUND_CHECKS=1 with --panel-shots <out> <map>, on the
// flat lab): each information window opened on one of everything the game's
// registry lists - every animal as male, female, young, in its crate and as an
// egg, every guest, every member of staff, the helicopter - and the picture in
// the circle compared, pixel by pixel, with the original's rule: the "idle"
// art's first frame at the button's middle (4 px above the ring's, measured
// 12-31 beside the original) and below it by half the frame's rise over the
// zoom (0x4fab40, 0x41994f). Every frame of the smaller ones is also drawn by
// itself and held to the rows and columns 0x4ee8a7 (by two) and 0x47c948 (by
// more) take from it, nothing missing and nothing over.
// <out>/round-checks.txt is the report, round-<n>.bmp the circles, 5 a row.
#include "Animation.hpp"
#include "ItemCatalog.hpp"
#include "RenderSettings.hpp"
#include "World.hpp"
#include "ui/UiButton.hpp"
#include "ui/UiGameScreen.hpp"
#include "ui/UiLayout.hpp"
#include "ui/UiListBox.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace {
// Which of a frame's own pixels the original puts i, j from the anchor
struct Taken {
  SDL_Point own; // the frame's corner, left of and above its anchor
  int rows, by;
  bool from(int i, int j, int &column, int &row) const {
    if (by == 2) {
      // (0x4ee8a7: the rise halved towards nothing, the reach down; an odd
      // rise passes over the first row, and of an even number leaves the last)
      const int first = own.y % 2 ? 1 : 0, count = rows / 2 - (first && rows % 2 == 0 ? 1 : 0);
      const int down = j + own.y / 2, across = i + (own.x >> 1);
      column = across * 2 + (own.x & 1);
      row = first + down * 2;
      return down >= 0 && down < count && across >= 0;
    }
    const int down = j + own.y / by, across = i + own.x / by; // (0x47c948)
    column = across * by;
    row = down * by;
    return down >= 0 && down < rows / by && across >= 0;
  }
};
} // namespace

int runRoundPictureChecks(World &world, UiGameScreen &hud, SDL_Renderer *renderer, const std::string &outDir,
                          const std::function<void()> &draw) {
  std::ofstream report(outDir + "/round-checks.txt");
  int passed = 0, total = 0;
  auto check = [&](const std::string &name, bool ok) {
    ++total;
    passed += ok;
    report << (ok ? "PASS " : "FAIL ") << name << "\n";
  };
  auto &animals = world.getAnimals();
  auto &staff = world.getStaff();
  auto &guests = world.getGuests();

  // The circles, a page of rows at a time
  const int kCell = 120, kAcross = 5, kRows = 20;
  SDL_Surface *sheet = SDL_CreateSurface(kCell * kAcross, kCell * kRows, SDL_PIXELFORMAT_ARGB8888);
  int row = 0, page = 0;
  auto savePage = [&] {
    if (row > 0)
      SDL_SaveBMP(sheet, (outDir + "/round-" + std::to_string(++page) + ".bmp").c_str());
    SDL_FillSurfaceRect(sheet, nullptr, 0xff202020);
    row = 0;
  };
  SDL_FillSurfaceRect(sheet, nullptr, 0xff202020);

  // The frame as it is at full size, its anchor in the middle
  const int kArt = 1024, kMid = kArt / 2;
  SDL_Texture *full = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, kArt, kArt);
  auto at = [](SDL_Surface *s, int x, int y) -> Uint32 {
    return x < 0 || y < 0 || x >= s->w || y >= s->h
               ? 0
               : reinterpret_cast<const Uint32 *>(static_cast<const Uint8 *>(s->pixels) + y * s->pitch)[x];
  };
  auto alike = [](Uint32 a, Uint32 b) {
    for (int c = 0; c < 24; c += 8)
      if (std::abs(static_cast<int>(a >> c & 255) - static_cast<int>(b >> c & 255)) > 2)
        return false;
    return true;
  };
  // Every frame of a smaller picture, drawn by itself: how many pixels aren't
  // the original's, missing or over. And at a UI scale of two, one by two:
  // each screen pixel one of the art's own
  auto wrongPixels = [&](Animation *a, int by) {
    int wrong = 0;
    const int kPart = kArt / 2, kHalf = kPart / 2; // (the middle, read back)
    SDL_Surface *art = SDL_CreateSurface(kArt, kArt, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *got = SDL_CreateSurface(kPart, kPart, SDL_PIXELFORMAT_ARGB8888);
    const SDL_Rect middle = {kMid - kHalf, kMid - kHalf, kPart, kPart};
    auto shot = [&](int frame, int shrink, float scale, const SDL_Rect *part, SDL_Surface *to) {
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
      SDL_RenderClear(renderer);
      SDL_SetRenderScale(renderer, scale, scale);
      a->drawAnchored(renderer, static_cast<float>(kMid) / scale, static_cast<float>(kMid) / scale, CompassDirection::SE, nullptr, frame, shrink);
      SDL_SetRenderScale(renderer, 1.0f, 1.0f);
      ZT_RenderReadPixels(renderer, part, SDL_PIXELFORMAT_ARGB8888, to->pixels, to->pitch);
    };
    SDL_SetRenderTarget(renderer, full);
    for (int f = 0; f < std::max(1, a->frameCount()); ++f) {
      const Taken taken = {a->frameReach(CompassDirection::SE, f), a->frameRows(CompassDirection::SE, f), by};
      shot(f, 1, 1.0f, nullptr, art);
      shot(f, by, 1.0f, &middle, got);
      for (int j = -kHalf; j < kHalf; ++j)
        for (int i = -kHalf; i < kHalf; ++i) {
          int fx = 0, fy = 0;
          const Uint32 want =
              taken.from(i, j, fx, fy) ? at(art, kMid - taken.own.x + fx, kMid - taken.own.y + fy) : 0;
          const Uint32 is = at(got, kHalf + i, kHalf + j);
          if (want >> 24 == 255 ? is >> 24 != 255 || !alike(want, is) : want >> 24 == 0 && is >> 24 != 0)
            ++wrong;
        }
      if (f || by != 2)
        continue;
      shot(f, by, 2.0f, &middle, got);
      const int up = taken.own.y < 0 && taken.own.y % 2 ? 2 : 0;
      int fx = 0, last = 0;
      for (int j = -kHalf, row = 0; j < kHalf; ++j)
        if (taken.from(kHalf, j, fx, row))
          last = std::max(last, row);
      for (int y = 0; y <= last; ++y)
        for (int x = -kHalf; x < kHalf; ++x) {
          const Uint32 want = at(art, kMid + x, kMid - taken.own.y + y);
          const Uint32 is = at(got, kHalf + x, kHalf - taken.own.y + y - up);
          if (want >> 24 == 255 && !alike(want, is))
            ++wrong;
        }
    }
    SDL_SetRenderTarget(renderer, nullptr);
    SDL_DestroySurface(art);
    SDL_DestroySurface(got);
    return wrong;
  };
  std::set<std::pair<Animation *, int>> alone;
  // How many of the picture's pixels there are, and how many the window shows
  auto compare = [&](int button, Animation *a, int zoom, int column) {
    std::pair<int, int> seen{0, 0};
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
    SDL_Surface *window = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *art = SDL_CreateSurface(kArt, kArt, SDL_PIXELFORMAT_ARGB8888);
    draw();
    ZT_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, window->pixels, window->pitch);
    UiElement *b = hud.getElementById(button);
    if (a && b) {
      SDL_SetRenderTarget(renderer, full);
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
      SDL_RenderClear(renderer);
      a->drawAnchored(renderer, kMid, kMid, CompassDirection::SE, nullptr, 0);
      ZT_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, art->pixels, art->pitch);
      SDL_SetRenderTarget(renderer, nullptr);
      const int by = zoom < -1 ? -zoom : 1;
      const SDL_Rect r = b->getLastRect();
      // (the ring's art, 68 x 68, is drawn 4 px below its button: crossh.ani's
      // y0 -30, y1 38; the picture goes by the button's middle)
      const int cx = r.x + 34, cy = r.y - 4 + 34 + a->firstFrameRise(CompassDirection::SE) / 2 / by;
      const Taken taken = {a->frameReach(CompassDirection::SE, 0), a->frameRows(CompassDirection::SE, 0), by};
      for (int j = -kMid / by + 1; j < kMid / by; ++j)
        for (int i = -kMid / by + 1; i < kMid / by; ++i) {
          int fx = 0, fy = 0;
          if (!taken.from(i, j, fx, fy) || cx + i < 0 || cy + j < 0 || cx + i >= w || cy + j >= h)
            continue;
          const Uint32 want = at(art, kMid - taken.own.x + fx, kMid - taken.own.y + fy);
          if (want >> 24 != 255)
            continue;
          ++seen.first;
          seen.second += alike(want, at(window, cx + i, cy + j));
        }
      const SDL_Rect cell = {r.x + r.w / 2 - kCell / 2, r.y + r.h / 2 - kCell / 2, kCell - 2, kCell - 2};
      SDL_Rect to = {column * kCell, row * kCell, 0, 0};
      SDL_BlitSurface(window, &cell, sheet, &to);
    }
    SDL_DestroySurface(window);
    SDL_DestroySurface(art);
    SDL_RenderPresent(renderer);
    return seen;
  };
  auto line = [&](const std::string &name, int zoom, std::pair<int, int> seen) {
    check(name + " size " + std::to_string(zoom) + ", " + std::to_string(seen.second) + " of " +
              std::to_string(seen.first) + " pixels",
          seen.first > 20 && seen.second == seen.first);
  };
  auto everyFrame = [&](const std::string &name, Animation *a, int zoom) {
    if (!a || zoom > -2 || !alone.insert({a, zoom}).second)
      return;
    const int wrong = wrongPixels(a, -zoom);
    check(name + " size " + std::to_string(zoom) + ", every frame (" + std::to_string(a->frameCount()) + "), " +
              std::to_string(wrong) + " pixels wrong",
          wrong == 0);
  };
  auto nextRow = [&](const std::string &name) {
    report << "     row " << page + 1 << "/" << row + 1 << ": " << name << "\n";
    if (++row == kRows)
      savePage();
  };

  const int cx = world.getMap().getWidth() / 2, cy = world.getMap().getHeight() / 2;
  hud.setPausedMessage(true); // (each one's first frame)
  // The sizes the game's own files give, one of each rule
  struct Known {
    const char *type;
    int adult, young, crate;
  };
  const Known known[] = {{"elephant", 0, 0, 0}, {"orca", -2, -2, -2},  {"whleshrk", -3, -3, -2}, {"hbackwhl", -4, -4, -2},
                         {"trex", -2, -2, -2},  {"campto", -2, 0, -2}, {"styraco", 0, 0, -2},    {"dolphin", 0, 0, 0}};
  const int id = animals.adopt(0, false, cx + 0.5f, cy + 0.5f, world.getMap(), world.getFences(), true);
  check("an animal to show", animals.member(id) != nullptr);
  for (int t = 0; animals.member(id) && t < static_cast<int>(animals.types().size()); ++t) {
    const auto &type = animals.types()[t];
    Animals::Member &m = *animals.member(id);
    const Animals::Member was = m;
    m.type = t;
    const char *const as[] = {"male", "female", "young", "crate", "egg"};
    for (int k = 0; k < (type.laysEggs ? 5 : 4); ++k) {
      m.female = k == 1;
      m.baby = k == 2;
      m.boxed = k == 3;
      m.egg = k == 4;
      const int zoom = animals.pictureZoom(m);
      for (const Known &n : known)
        if (type.key == n.type && k < 4)
          check(type.key + " " + as[k] + ": the size in its file",
                zoom == (k == 3 ? n.crate : k == 2 ? n.young : n.adult));
      hud.showAnimal(id);
      line(type.key + " " + as[k], zoom, compare(3114, animals.picture(m), zoom, k));
      everyFrame(type.key + " " + as[k], animals.picture(m), zoom);
    }
    m = was;
    nextRow(type.key);
  }
  // (the UI's text drawn by itself, after its art was scaled up: no picture)
  if (animals.member(id)) {
    hud.showAnimal(id);
    draw();
    const UiElement *b = hud.getElementById(3114);
    int w = 0, h = 0, over = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
    SDL_Surface *window = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255);
    SDL_RenderClear(renderer);
    RenderSettings::uiPass = RenderSettings::UiPass::Text;
    SDL_Rect whole = {0, 0, w, h};
    hud.draw(renderer, &whole);
    RenderSettings::uiPass = RenderSettings::UiPass::All;
    ZT_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, window->pixels, window->pitch);
    if (b) {
      const SDL_Rect r = b->getLastRect();
      for (int y = r.y; y < r.y + r.h; ++y)
        for (int x = r.x; x < r.x + r.w; ++x)
          over += !alike(at(window, x, y), 0xffff00ff);
    }
    check("the text's pass draws no picture, " + std::to_string(over) + " pixels", b && over == 0);
    SDL_DestroySurface(window);
  }
  hud.showPanel(0, "");
  guests.setEntrance(cx, cy);
  guests.admit(0);
  const int g = guests.guests().empty() ? -1 : guests.guests().back().id;
  for (int t = 0; t < static_cast<int>(guests.types().size()) && t < kAcross; ++t) {
    Guests::Guest *one = guests.guest(g);
    if (one)
      one->type = t;
    hud.showGuest(g);
    line("guest " + std::to_string(t), 0, compare(3415, one ? guests.art(*one, "idle") : nullptr, 0, t));
  }
  nextRow("guests");
  int column = 0;
  for (int t = 0; t < static_cast<int>(staff.types().size()); ++t) {
    const auto &type = staff.types()[t];
    // (on free ground: a helicopter's base needs a good deal)
    int s = -1;
    for (int y = 4; y < world.getMap().getHeight() - 4 && s < 0; y += 2)
      for (int x = 4; x < world.getMap().getWidth() - 4 && s < 0; x += 2)
        s = staff.hire(t, x + 0.5f, y + 0.5f, world.getMap(), world.getFences());
    Staff::Member *one = staff.member(s);
    if (!one) {
      check("staff " + type.key + " hired", false);
      continue;
    }
    const bool heli = type.kind == Staff::Kind::Helicopter;
    if (heli)
      check("helicopter: the size in its file", staff.iconZoom(*one) == -2);
    for (int sex = 0; sex < 2; ++sex) {
      if (heli ? sex > 0 : !type.sexes[sex])
        continue;
      one->female = sex == 1;
      if (heli)
        hud.showDrt(s);
      else
        hud.showStaff(s);
      line("staff " + type.key + (sex ? " woman" : ""), staff.iconZoom(*one),
           compare(heli ? 1405 : 3515, staff.art(*one, "idle", true), staff.iconZoom(*one), column));
      everyFrame("staff " + type.key, staff.art(*one, "idle", true), staff.iconZoom(*one));
      if (++column == kAcross) {
        nextRow("staff");
        column = 0;
      }
    }
  }
  if (column)
    nextRow("staff, the last");
  // Track: the circle clicked on, the view keeps what's shown in its middle as
  // it moves (0x48c7ef, 0x48c5e9); clicked again, or another picked, it stops
  const std::vector<char> keys(SDL_SCANCODE_COUNT, 0);
  const bool *none = reinterpret_cast<const bool *>(keys.data());
  auto &view = world.getRenderer();
  auto off = [&](float x, float y, float z) {
    // (from where the view would be, centred on it)
    Camera &cam = view.getCamera();
    const int atX = cam.x, atY = cam.y;
    view.centreOnWorld(x, y, z);
    const int away = std::max(std::abs(cam.x - atX), std::abs(cam.y - atY));
    cam.x = atX, cam.y = atY;
    return away;
  };
  auto track = [&](const std::string &name, int button, const std::function<void()> &show, float *x, float *y,
                   const std::function<float()> &height) {
    if (!x) {
      check("track " + name + ": one to follow", false);
      return;
    }
    show();
    draw();
    world.centreOn(20, 20);
    hud.clickElement(button);
    world.update(none, 0.0f);
    const int on = off(*x, *y, height());
    *x += 3.0f, *y += 1.0f;
    world.update(none, 0.0f);
    const int moved = off(*x, *y, height());
    world.centreOn(20, 20);
    draw();
    hud.clickElement(button);
    world.centreOn(20, 20);
    world.update(none, 0.0f);
    const int let = off(*x, *y, height());
    hud.clickElement(button);
    show();
    world.centreOn(20, 20);
    world.update(none, 0.0f);
    const int again = off(*x, *y, height());
    *x -= 3.0f, *y -= 1.0f;
    check("track " + name + ": in the middle, " + std::to_string(on) + " px off, moved " + std::to_string(moved) +
              "; let go " + std::to_string(let) + ", picked again " + std::to_string(again),
          on <= 1 && moved <= 1 && let > 20 && again > 20);
  };
  world.setPaused(true);
  Animals::Member *a = animals.member(id);
  Guests::Guest *v = guests.guest(g);
  track("an animal", 3114, [&] { hud.showAnimal(id); }, a ? &a->x : nullptr, a ? &a->y : nullptr,
        [&] { return animals.heightOf(*a, world.getMap()); });
  track("a guest", 3415, [&] { hud.showGuest(g); }, v ? &v->x : nullptr, v ? &v->y : nullptr,
        [&] { return guests.heightOf(*v); });
  for (const Staff::Member &each : staff.members()) {
    Staff::Member &m = *staff.member(each.id);
    const Staff::Type &t = staff.types()[m.type];
    const int s = m.id;
    if (t.kind == Staff::Kind::Helicopter) {
      m.heliStage = Staff::HeliStage::Chase;
      m.heliX = m.x + 4, m.heliY = m.y + 2, m.heliZ = 9;
      track("the helicopter in the air", 1405, [&] { hud.showDrt(s); }, &m.heliX, &m.heliY, [&] { return m.heliZ; });
    } else if (t.kind == Staff::Kind::Keeper) {
      track("a zookeeper", 3515, [&] { hud.showStaff(s); }, &m.x, &m.y,
            [&] { return staff.heightOf(m, world.getMap()); });
    }
  }
  // Sell Animal: grey for a loose one or by a scenario (0x4677fa, 0x638856)
  if (a) {
    const bool loose = a->escaped;
    UiElement *sell = hud.getElementById(3111);
    auto grey = [&](bool out, bool allowed) {
      a->escaped = out;
      hud.allowSell(allowed);
      hud.showAnimal(id);
      hud.refreshAnimal();
      return sell && sell->isDisabled();
    };
    const bool out = grey(true, true), in = grey(false, true), barred = grey(false, false);
    check("Sell Animal: loose " + std::to_string(out) + ", in its exhibit " + std::to_string(in) + ", barred by a scenario " +
              std::to_string(barred) + " (grey 1)",
          out && !in && barred);
    a->escaped = loose;
    hud.allowSell(true);
    // The grass clicked with it followed and its Recommendations open: all let
    // go (0x4d8934, 0x5ce37c); another picked before that, they turn to it
    hud.showAnimal(id);
    hud.clickElement(3114);
    hud.showAdvice(id);
    hud.showAnimal(id);
    const bool kept = hud.isPanelOpen(28) && hud.isPanelOpen(6);
    world.centreOn(20, 20);
    int px = 0, py = 0;
    world.vertexToWindow(20, 20, px, py);
    const World::ToolResult click = world.mouseDown(px, py);
    world.mouseUp(px, py);
    if (click.nothing)
      hud.pickNothing();
    hud.refreshAnimal();
    check("the grass clicked: " + std::to_string(click.nothing) + "; Recommendations kept while picked again " +
              std::to_string(kept) + ", then its windows shut and nothing selected",
          click.nothing && kept && !hud.isPanelOpen(6) && !hud.isPanelOpen(28) && hud.shownAnimalId() < 0 &&
              animals.selected < 0);
    auto lit = [&](int button) {
      UiButton *b = dynamic_cast<UiButton *>(hud.getElementById(button));
      return b && b->isToggledOn();
    };
    // The tab left on stays for the next one picked (0x4ee77e)
    hud.showAnimal(id);
    if (UiButton *general = dynamic_cast<UiButton *>(hud.getElementById(3164)))
      general->choose();
    hud.showAnimal(id);
    const bool general = lit(3164) && !lit(3162);
    if (UiButton *status = dynamic_cast<UiButton *>(hud.getElementById(3162)))
      status->choose();
    check("another animal picked: the tab stays, General " + std::to_string(general), general);
    // Move Animal: grey in a building that hides it, not on a toy it's seen on
    const bool inside = a->inside;
    const float insideFor = a->insideFor;
    UiElement *move = hud.getElementById(3115);
    auto moveGrey = [&](float hiddenFor) {
      a->inside = true;
      a->insideFor = hiddenFor;
      hud.refreshAnimal();
      return move && move->isDisabled();
    };
    const bool house = moveGrey(5.0f), toy = moveGrey(0.0f);
    a->inside = inside;
    a->insideFor = insideFor;
    hud.refreshAnimal();
    check("Move Animal: in a shelter " + std::to_string(house) + " (grey 1), on a toy " + std::to_string(toy), house && !toy);
    // Clicked again while selected: held, its window shut (0x4edbb3, 0x46ab75)
    world.centreOn(a->x, a->y);
    world.update(none, 0.0f);
    draw();
    hud.showAnimal(id);
    int ax = 0, ay = 0;
    bool found = false, again = false;
    world.pointToWindow(a->x, a->y, animals.heightOf(*a, world.getMap()), ax, ay);
    for (int up = 2; up < 40 && !found; up += 4) {
      const World::ToolResult on = world.mouseDown(ax, ay - up);
      world.mouseUp(ax, ay - up);
      found = on.animal == id;
      again = found && on.again;
    }
    const bool held = again && hud.clickedAgain(id, -1, -1) && animals.carried == id && !hud.isPanelOpen(6) && animals.selected < 0;
    check("the animal selected clicked again (found " + std::to_string(found) + "): held, its window shut", held);
    // The right button puts it back where it was (0x46b386)
    const float fromX = a->x, fromY = a->y;
    animals.moveTo(id, fromX + 1, fromY + 1);
    const bool back = world.cancelTool();
    check("a held animal put back by the right button", back && animals.carried < 0 && a->x == fromX && a->y == fromY);
    // A loose one is held in its crate (0x46ac7d -> 0x505941)
    const Animals::Member before = *a;
    a->escaped = true;
    world.pickUpAnimal(id);
    const bool crated = a->boxed && !a->escaped && animals.carried == id;
    world.cancelTool();
    *a = before;
    check("a loose animal picked up goes in its crate", crated);
    // (a pen round it: the Exhibit List's checks need an exhibit)
    const int px0 = static_cast<int>(a->x) - 3, py0 = static_cast<int>(a->y) - 3;
    auto &pens = world.getFences();
    for (int k = 0; k < 6; k++)
      for (const Fences::Edge &e : {Fences::Edge{true, px0 + k, py0}, Fences::Edge{true, px0 + k, py0 + 6},
                                    Fences::Edge{false, px0, py0 + k}, Fences::Edge{false, px0 + 6, py0 + k}})
        pens.place(e, pens.typeIndex("chainlnk"), 990000, world.getMap());
    for (int made : pens.updateExhibits(world.getMap(), 1, 0, 1))
      pens.finishExhibit(made, "Round test", world.getMap());
    world.reindex();
    a->exhibit = pens.exhibitAt(static_cast<int>(a->x), static_cast<int>(a->y));
    const int ex = a->exhibit;
    if (ex >= 0) {
      // Exhibit Information: its exhibit picked in the list, the animal still
      // the one selected (0x618c02 -> 0x4ee7fe)
      hud.showAnimal(id);
      if (UiButton *info = dynamic_cast<UiButton *>(hud.getElementById(3197)); info && info->onClick)
        info->onClick();
      hud.refreshAnimal();
      check("Exhibit Information: the list open and the animal still selected",
            hud.isPanelOpen(30) && hud.isPanelOpen(6) && animals.selected == id && hud.selectedTankExhibit() < 0 &&
                hud.selectedGateExhibit() < 0);
      // Its gate or platform clicked on the map after that: selected
      hud.pickNothing();
      hud.showExhibit(ex);
      const bool tank = world.getFences().exhibit(ex) && world.getFences().exhibit(ex)->tank;
      check("its gate clicked on the map after that: selected", (tank ? hud.selectedTankExhibit() : hud.selectedGateExhibit()) == ex);
      hud.showAnimal(id);
      // The list's lit row clicked: the exhibit selected, the animal let go
      UiListBox *rows = dynamic_cast<UiListBox *>(hud.exhibitElement(4305));
      if (rows && rows->onPick)
        rows->onPick(hud.exhibitRow(ex));
      hud.refreshExhibits();
      hud.refreshAnimal();
      const bool first = hud.selectedTankExhibit() == ex && !hud.isPanelOpen(6);
      hud.pickNothing();
      const bool gone = hud.selectedTankExhibit() < 0;
      if (rows && rows->onPick)
        rows->onPick(hud.exhibitRow(ex));
      hud.refreshExhibits();
      check("the Exhibit List's lit row clicked: selected " + std::to_string(first) + ", the grass " + std::to_string(gone) +
                ", the row again " + std::to_string(hud.selectedTankExhibit() == ex),
            first && gone && hud.selectedTankExhibit() == ex);
      // Below its rows: no exhibit picked, its gate or platform still
      // selected on the map (0x5d5c89), let go by a click on nothing
      if (rows && rows->onEmpty) {
        rows->onEmpty();
        rows->setSelectedIndex(-1);
      }
      hud.refreshExhibits();
      const bool keptOnMap = (tank ? hud.selectedTankExhibit() : hud.selectedGateExhibit()) == ex;
      hud.pickNothing();
      check("the Exhibit List clicked below its rows: none picked, the gate still selected " + std::to_string(keptOnMap),
            keptOnMap && rows && rows->getSelectedIndex() < 0 && hud.selectedTankExhibit() < 0 && hud.selectedGateExhibit() < 0);
      hud.showPanel(0, "");
    } else {
      check("the Exhibit List: a pen round the animal", false);
    }
  }
  // Every building that can be painted shows its paint, whatever palette its
  // art names (zoo.exe 0x433f0f): drawn in its own colours and in others
  {
    auto &objects = world.objectsMutable();
    SDL_Surface *one = SDL_CreateSurface(kArt, kArt, SDL_PIXELFORMAT_ARGB8888);
    SDL_Surface *two = SDL_CreateSurface(kArt, kArt, SDL_PIXELFORMAT_ARGB8888);
    int kinds = 0;
    std::set<std::string> plain;
    for (const CatalogItem &item : ItemCatalog::get().all()) {
      const size_t a = item.file.find('/'), b = item.file.find_last_of('/'), dot = item.file.find_last_of('.');
      if (item.file.compare(0, 8, "scenery/") != 0 || a == b || dot == std::string::npos)
        continue;
      const PlacedObjects::Colouring *c = objects.colouringOf(item.file);
      if (!c)
        continue;
      PlacedObjects::Object o;
      o.className = "scenery";
      o.subClass = item.file.substr(a + 1, b - a - 1);
      o.typeName = item.file.substr(b + 1, dot - b - 1);
      if (PlacedObjects::fileOf(o) != item.file)
        continue;
      auto shot = [&](SDL_Surface *to) {
        Animation *art = objects.paintedArtOf(o, "idle");
        SDL_SetRenderTarget(renderer, full);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
        SDL_RenderClear(renderer);
        if (art)
          art->drawAnchored(renderer, static_cast<float>(kMid), static_cast<float>(kMid), CompassDirection::SE, nullptr, 0, 1);
        ZT_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, to->pixels, to->pitch);
        SDL_SetRenderTarget(renderer, nullptr);
        return art != nullptr;
      };
      if (!shot(one))
        continue;
      ++kinds;
      for (size_t p = 0; p < c->parts.size(); ++p)
        o.colours.push_back((objects.colourOf(o, static_cast<int>(p)) + 5) % std::max<int>(1, static_cast<int>(c->parts[p].pals.size())));
      shot(two);
      if (std::memcmp(one->pixels, two->pixels, static_cast<size_t>(one->pitch) * one->h) == 0)
        plain.insert(o.typeName);
    }
    std::string names;
    for (const std::string &n : plain)
      names += " " + n;
    SDL_DestroySurface(one);
    SDL_DestroySurface(two);
    check("all " + std::to_string(kinds) + " buildings that can be painted show it (0x433f0f)" + (names.empty() ? "" : ", not:" + names),
          kinds > 20 && plain.empty());
  }
  savePage();
  SDL_DestroyTexture(full);
  SDL_DestroySurface(sheet);
  report << passed << " of " << total << " passed\n";
  return passed == total ? 0 : 1;
}
