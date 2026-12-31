#ifndef PALLET_MANAGER_HPP
#define PALLET_MANAGER_HPP

#include <unordered_map>
#include <string>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

#include "Pallet.hpp"


class PalletManager {
public:
  PalletManager();
  ~PalletManager();

  Pallet * getPallet(char * file_name_c);
  Pallet * getPallet(std::string &file_name);
  // A recoloured copy of a palette under its own name (staff: their hair
  // and skin swapped in)
  void addPallet(const std::string &name, const Pallet &pallet);
  // While loading art on this thread, frames naming 'from' use 'to'
  static void setOverride(const std::string &from, const std::string &to);
  static void clearOverrides();
  // While loading art on this thread, these entries of every palette its
  // frames name are changed (a building's paint); 'key' names the choice
  static void setPaint(const std::string &key, const std::vector<std::pair<int, uint32_t>> &entries);
  // Whether art loading now is in a recoloured palette (an override set)
  static bool overriding();

  void addPalletFileToMap(const std::string &pallet_file, std::string ztd_file);
  void loadPalletMap(std::atomic<float> * progress, float progress_goal);
  void reset() { std::lock_guard<std::mutex> lock(mutex); pallet_files_map.clear(); pallet_map.clear(); loaded = false; clearOverrides(); }

private:
  std::unordered_map<std::string, std::string> pallet_files_map;
  std::unordered_map<std::string, Pallet> pallet_map;

  void loadPallet(const std::string &file_name);
  // ours: art is also loaded on another thread (ResourceManager::
  // loadAnimationAhead); its palettes are read and kept under this
  std::mutex mutex;

  bool loaded = false;
};

#endif // PALLET_MANAGER_HPP