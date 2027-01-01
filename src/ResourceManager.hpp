#ifndef RESOURCE_MANAGER_HPP
#define RESOURCE_MANAGER_HPP

#include <atomic>
#include <cstdint>
#include <string>
#include <functional>
#include <future>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include <SDL3_ttf/SDL_ttf.h>
#include "Audio.hpp"

#include "AniFile.hpp"
#include "Animation.hpp"
#include "Config.hpp"
#include "FontManager.hpp"
#include "IniReader.hpp"
#include "Pallet.hpp"
#include "PalletManager.hpp"
#include "PeFile.hpp"
#include "ZtdFile.hpp"

class ResourceManager {
  friend class World; // [STRESS TEST] Allow access
public:
  ResourceManager(Config *config);
  ~ResourceManager();
  size_t lightingTextureBytes()const;
  // Live mod refresh discards world/HUD consumers before releasing their art.

  void load_all(std::atomic<float> *progress, std::atomic<bool> *is_done);
  // Call between frames after discarding the old world/HUD, then rebuild them.
  void reloadMods();
  // Who supplies a resource, and whether it survives without that mod.
  std::string modOf(const std::string &file) const;
  bool availableWithout(const std::string &file, const std::string &mod) const;
  // The installed game's definition, excluding every engine mod. Used by
  // shared-save projection; another enabled mod is not an original asset.
  bool availableInGame(const std::string &file) const;
  std::string gameTextWithoutMods(const std::string &file);

  void *getFileContent(const std::string &file_name, int *size);
  // magnified: art drawn scaled up (menus, HUD, the zoomed-in map), which
  // gets art upscaling and HD pack replacements; map art at 1:1 passes
  // false. factor: upscale factor (0 = the configured one). tileable: the
  // art repeats edge to edge (ground textures).
  SDL_Texture *getTexture(SDL_Renderer *renderer, const std::string &file_name,
                          bool magnified = true, int factor = 0,
                          bool tileable = false);

  // NEW: ZT1 raw preview decode (N + .pal)
  // One frame of a ZT1 sprite file (the per-frame graphics inside an
  // animation folder, e.g. "paths/path/idle/5"). The palette is the one
  // the file names. nullptr if missing or not decodable.
  // anchorX/anchorY (optional) receive the frame's anchor: the pixel in
  // the image that sits on the object's position (e.g. a tile's centre).
  // magnified: the upscaled version for the zoomed-in map (an HD pack's
  // <file_name>_0.png when there is one); still reports the art's own size
  SDL_Texture *getZt1FrameTexture(SDL_Renderer *renderer,
                                  const std::string &file_name,
                                  int *anchorX = nullptr,
                                  int *anchorY = nullptr,
                                  bool magnified = false);
  // (anchorX, anchorY: the frame's anchor, as getZt1FrameTexture's)
  SDL_Texture *getZt1Texture(SDL_Renderer *renderer,
                             const std::string &raw_name,
                             const std::string &pal_name,
                             int *anchorX = nullptr, int *anchorY = nullptr);

  // scale: each pixel that many times bigger (the Cursor size setting)
  SDL_Cursor *getCursor(uint32_t cursor_id, int hotX = 0, int hotY = 0, int scale = 1);
  Audio::Clip *getMusic(const std::string &file_name);
  IniReader *getIniReader(const std::string &file_name);
  // ours: a file the engine supplies in place of the game's, or beside it
  // (e.g. the Game Options' Extras tab: ui/gameopts.lyt with that tab on,
  // and its page); made each time it's read, from the game's own text if it
  // wants it (getGameText)
  void provide(const std::string &file_name, std::function<std::string(ResourceManager *)> make);
  // A file of the game's as text (empty when there's none)
  std::string getGameText(const std::string &file_name);
  Animation *getAnimation(const std::string &file_name);
  // ours: one the caller owns (it frees it), not this manager; and one made
  // elsewhere given to this manager to free with the rest (as getAnimation's)
  Animation *getAnimationUnowned(const std::string &file_name) { return loadAnimation(file_name); }
  Animation *adoptAnimation(Animation *a) { return own(a); }
  // ours: an animation read and its frames made on another thread, one at a
  // time (the animals' art loaded ahead): asked for (false: one's still
  // loading), then collected by its name once it's done (false: not that
  // one, or not done - wait: until it is). Owned here as getAnimation's.
  // Reading a large one (a dolphin's show) took 150 ms of a frame.
  bool loadAnimationAhead(const std::string &file_name);
  bool takeAnimationAhead(const std::string &file_name, Animation *&animation, bool wait);
  bool loadingAhead(const std::string &file_name) const { return this->ahead.valid() && this->aheadName == file_name; }
  // ours: a UI picture drawn every frame, loaded once and kept here (the
  // caller doesn't delete it): getAnimation makes a new copy each call
  Animation *sharedAnimation(const std::string &file_name);
  Pallet *getPallet(const std::string &file_name);
  SDL_Texture *getLoadTexture(SDL_Renderer *renderer);
  SDL_Texture *getStringTexture(SDL_Renderer *renderer, const int font,
                                const std::string &string, SDL_Color color,
                                int fontSize = 0, bool shadow = true);
  int getFontLineHeight(int font, int fontSize = 0);
  int getTextWidth(int font, int fontSize, const std::string &text);
  // A line's width for the word breaks (FontManager::getWrapWidth)
  int getWrapWidth(int font, int fontSize, const std::string &text) {
    return font_manager.getWrapWidth(font, fontSize, text);
  }
  // Text is rendered for this many screen pixels per layout pixel
  void setTextScale(float scale) { font_manager.setScale(scale); }
  // Size of a text texture in layout pixels
  void getTextSize(SDL_Texture *texture, int *w, int *h) {
    font_manager.querySize(texture, w, h);
  }
  // The texts kept for drawing again (FontManager::trimTexts)
  FontManager &texts() { return font_manager; }
  // How many animations are kept until the game ends (for the checks)
  size_t animationsKept() const { return ownedAnimations.size(); }
  std::string getString(uint32_t string_id);

  bool hasResource(const std::string &resource_name_raw);
  // A file's bytes (malloc'd: free them), or null
  void *getFileBytes(const std::string &name, int *size);
  // The menus' music (sounds/mainmenu.wav, looped): started again, or
  // faded out as a game starts (the original takes about 6 s)
  void playMenuMusic() {
    if (this->intro_music && !Audio::musicPlaying())
      Audio::playMusic(this->intro_music, -1);
  }
  void fadeMenuMusic() { Audio::fadeOutMusic(6000); }

  // Every resource name (lower case, '/' separated) that starts with
  // prefix and ends with suffix
  std::vector<std::string> listResources(const std::string &prefix,
                                         const std::string &suffix);
  // Where a resource comes from in the search path (zoo.ini [resource]
  // path): 0 = the first directory (the highest priority, e.g. dlupdate);
  // bigger = later (the base game's own archives are last)
  int getResourcePriority(const std::string &name);
  // Whether a switched-on mod supplies it (a mod's folder is ahead of the
  // game's in the path: what it adds, and what it changes)
  bool fromMod(const std::string &name) { return getResourcePriority(name) < modPaths; }
  // The archive (or folder) a resource is read from: the one that wins
  std::string archiveOf(const std::string &name) { return getResourceLocation(name); }
  // Every resource and the archive it's read from, as loaded (loose files
  // on disk aside): for listing them all at once - archiveOf asks the disk
  // for loose copies first, a dozen times a name
  const std::unordered_map<std::string, std::string> &allResources() const { return resource_map; }

  // The contents of many resources at once (each archive opened once)
  std::unordered_map<std::string, std::string>
  readResources(const std::vector<std::string> &names);

  // Access to PalletManager for sprite loading
  PalletManager* getPalletManager() { return &pallet_manager; }

private:
  std::unordered_map<std::string, std::function<std::string(ResourceManager *)>> provided;
  std::mutex providedMutex; // (read by the loading-ahead thread too)
  std::future<Animation *> ahead; // (loadAnimationAhead's)
  std::string aheadName;
  Animation *loadAnimation(const std::string &file_name); // (getAnimation's, not yet owned)
  Animation *own(Animation *a);
  std::unordered_map<std::string, std::string> resource_map;
  std::unordered_map<std::string, std::vector<std::string>> resourceSources;
  std::vector<std::pair<std::string, std::string>> loadedModRoots;
  std::unordered_map<std::string, int> archive_priority; // archive -> path index
  int modPaths = 0; // the mods' folders, first in the path
  std::unordered_map<uint32_t, std::string> string_map;
  std::unordered_map<std::string, Animation *> animation_map;
  std::unordered_set<Animation *> ownedAnimations;
  std::unordered_map<std::string, Animation *> sharedAnimations; // (sharedAnimation's)
  Animation *withArtOptions(Animation *a, const std::string &name, const std::string &aniKey);
  void clearAnimations();
  std::unordered_map<std::string, Pallet *> pallet_map;

  // Cache ZT1 preview textures to avoid repeated decode/scans when switching
  // selections/menus. Ownership stays with ResourceManager.
  std::unordered_map<std::string, SDL_Texture *> zt1_preview_texture_cache;

  bool resource_map_loaded = false;

  std::string getResourceLocation(const std::string &resoure_name);

  void load_resource_map(std::atomic<float> *progress, float progress_goal);
  void load_string_map(std::atomic<float> *progress, float progress_goal);
  void load_animation_map(std::atomic<float> *progress, float progress_goal);
  void load_pallet_map(std::atomic<float> *progress, float progress_goal);

  Audio::Clip *intro_music = nullptr;

  Config *config;
  FontManager font_manager;
  PalletManager pallet_manager;

  std::string findActualResourceKey(const std::string &base_name);
  bool isDirectory(const std::string &path);
};

#endif // RESOURCE_MANAGER_HPP