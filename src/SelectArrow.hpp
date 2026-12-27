#ifndef SELECT_ARROW_HPP
#define SELECT_ARROW_HPP

#include <utility>

#include "CompassDirection.hpp"

class Animation;
class ResourceManager;

// The selection arrow over what's picked, the same for everything on the map
// (zoo.exe 0x4ed85d, class slot 0x5c of every kind of thing): selsmall over
// one no more than 1 each way (its footprint, half tiles, slot 0x94),
// sellarge over one more than 4 either way, selmed over the rest. Its middle
// a quarter of the picture's x offset left of the thing, its tip 5 px over
// the picture's top (the frame's own offsets, 0x4329f0; the background's
// where it has one, 0x488081). measured 2026-12-27, the Lab's Play original:
// a restroom, a gift shop, two gates and two tanks, all to the pixel
struct SelectArrow {
  Animation *sizes[3] = {}; // small, medium, large
  explicit operator bool() const { return this->sizes[0] != nullptr; }
  void load(ResourceManager *rm);
  // Which arrow, and where it goes (x, y: the thing's place in, the arrow's out)
  Animation *over(Animation *art, CompassDirection side, int frame, std::pair<int, int> footprint, float &x,
                  float &y) const;
};

#endif // SELECT_ARROW_HPP
