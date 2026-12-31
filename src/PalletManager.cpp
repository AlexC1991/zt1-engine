#include "PalletManager.hpp"
#include "Utils.hpp"

#include <SDL3/SDL.h>

#include "ZtdFile.hpp"

PalletManager::PalletManager() {}

PalletManager::~PalletManager() {}

Pallet *PalletManager::getPallet(char *file_name_c) {
  std::string file_name = std::string(file_name_c);
  return this->getPallet(file_name);
}

static thread_local std::unordered_map<std::string, std::string> g_overrides;

void PalletManager::setOverride(const std::string &from, const std::string &to) {
  g_overrides[Utils::string_to_lower(from)] = Utils::string_to_lower(to);
}

static thread_local std::string g_paintKey;
static thread_local std::vector<std::pair<int, uint32_t>> g_paint;

void PalletManager::setPaint(const std::string &key, const std::vector<std::pair<int, uint32_t>> &entries) {
  g_paintKey = key;
  g_paint = entries;
}

void PalletManager::clearOverrides() {
  g_overrides.clear();
  g_paintKey.clear();
  g_paint.clear();
}

bool PalletManager::overriding() { return !g_overrides.empty() || !g_paintKey.empty(); }

void PalletManager::addPallet(const std::string &name, const Pallet &pallet) {
  std::lock_guard<std::mutex> lock(this->mutex);
  this->pallet_map[Utils::string_to_lower(name)] = pallet;
}

Pallet *PalletManager::getPallet(std::string &file_name_raw) {
  // Resource names are indexed lower case; frames name their palette in
  // any case (e.g. fences/castiron/SE/SE.pal)
  std::string file_name = Utils::string_to_lower(file_name_raw);
  if (!g_overrides.empty()) {
    auto o = g_overrides.find(file_name);
    if (o != g_overrides.end())
      file_name = o->second;
  }
  std::lock_guard<std::mutex> lock(this->mutex);
  if (!g_paintKey.empty()) {
    const std::string painted = file_name + "#" + g_paintKey;
    if (this->pallet_map.contains(painted))
      return &this->pallet_map[painted];
    if (!this->pallet_map.contains(file_name) && this->pallet_files_map.contains(file_name))
      this->loadPallet(file_name);
    if (this->pallet_map.contains(file_name)) {
      Pallet variant = this->pallet_map[file_name];
      for (const auto &[at, colour] : g_paint)
        if (at >= 0 && static_cast<uint32_t>(at) < variant.color_count && at < 256)
          variant.colors[at] = colour;
      return &(this->pallet_map[painted] = variant);
    }
  }
  if (this->pallet_map.contains(file_name)) {
    return &this->pallet_map[file_name];
  }

  if (this->pallet_files_map.contains(file_name)) {
    this->loadPallet(file_name);
    return &this->pallet_map[file_name];
  }

  SDL_Log(
    "Could not find pallet file %s, returning nullptr",
    file_name.c_str()
  );
  return nullptr;
}

void PalletManager::addPalletFileToMap(
  const std::string &pallet_file,
  std::string ztd_file
) {
  this->pallet_files_map[pallet_file] = ztd_file;
}

void PalletManager::loadPalletMap(
  std::atomic<float> *progress,
  float progress_goal
) {
  if (this->loaded) {
    *progress = progress_goal;
    return;
  }

  // Palettes are read when a frame first needs one (getPallet): reading
  // every one here (thousands, each from its archive) took most of the
  // start-up time
  *progress = progress_goal;
  this->loaded = true;
}

void PalletManager::loadPallet(const std::string &file_name) {
  Pallet pallet;
  int pallet_file_size = 0;

  void *pallet_file_content = ZtdFile::getFileContent(
    this->pallet_files_map[file_name],
    file_name,
    &pallet_file_size
  );

  if (pallet_file_content == nullptr) {
    SDL_Log(
      "Could not load pallet %s from %s, returning",
      file_name.c_str(),
      this->pallet_files_map[file_name].c_str()
    );
    return;
  }

  SDL_IOStream *pallet_rw = SDL_IOFromMem(pallet_file_content, pallet_file_size);

  pallet.color_count = ZT_ReadLE32(pallet_rw);
  ZT_RWread(pallet_rw, pallet.colors, sizeof(uint32_t), (size_t)pallet.color_count
  );
  SDL_CloseIO(pallet_rw);

  this->pallet_map[file_name] = pallet;
}