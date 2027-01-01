#include "ModRepo.hpp"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include <SDL3/SDL.h>

#include "MiniJson.hpp"
#include "Mods.hpp"
#include "Paths.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace ModRepo {

namespace {
using AbiFn = int (*)();
using CatalogueFn = int (*)(char *, int);
using ProgressFn = void (*)(void *, long long, long long);
using InstallFn = int (*)(const char *, const char *, const char *, ProgressFn, void *);
using ErrorFn = const char *(*)();

struct Client {
  bool tried = false, ok = false;
  CatalogueFn catalogue = nullptr;
  InstallFn install = nullptr;
  ErrorFn error = nullptr;
};
Client g_client;

std::mutex g_lock;
State g_state = State::Idle;
std::string g_status;
std::vector<Mod> g_mods;
std::atomic<double> g_progress{0.0};
std::atomic<long long> g_done{0}, g_total{0};
std::string g_downloading; // (under g_lock)

// modrepo.dll beside the exe, once
Client &client() {
  if (g_client.tried)
    return g_client;
  g_client.tried = true;
#ifdef _WIN32
  std::string dll = (fs::path(Paths::appDir()) / "modrepo.dll").string();
  if (!fs::exists(dll))
    return g_client;
  HMODULE h = LoadLibraryA(dll.c_str());
  if (!h) {
    SDL_Log("[ModRepo] couldn't load %s", dll.c_str());
    return g_client;
  }
  auto abi = reinterpret_cast<AbiFn>(GetProcAddress(h, "zt1mr_abi"));
  g_client.catalogue = reinterpret_cast<CatalogueFn>(GetProcAddress(h, "zt1mr_catalogue"));
  g_client.install = reinterpret_cast<InstallFn>(GetProcAddress(h, "zt1mr_install"));
  g_client.error = reinterpret_cast<ErrorFn>(GetProcAddress(h, "zt1mr_error"));
  g_client.ok = abi && abi() == 1 && g_client.catalogue && g_client.install && g_client.error;
  SDL_Log("[ModRepo] %s", g_client.ok ? "the repository's client is here" : "modrepo.dll isn't one this engine knows");
#endif
  return g_client;
}

// The catalogue as the DLL gives it: its length, or below 0
int catalogueText(std::string &text) {
  int n = client().catalogue(nullptr, 0);
  if (n < -1) {
    text.resize(static_cast<size_t>(-n));
    n = client().catalogue(text.data(), static_cast<int>(text.size()));
  }
  text.resize(n > 0 ? static_cast<size_t>(n) : 0);
  return n;
}

std::string lastError() {
  const char *e = client().error ? client().error() : nullptr;
  return e && *e ? e : "the repository couldn't be reached";
}

// Preview bytes come only from the catalogue already verified by modrepo.dll.
// Bound the encoded data and PNG dimensions before the image decoder sees it.
std::string picturePng(const std::string &encoded) {
  if (encoded.empty() || encoded.size() > 87384 || encoded.size() % 4) return {};
  const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string bytes;
  bytes.reserve(encoded.size() / 4 * 3);
  for (size_t i = 0; i < encoded.size(); i += 4) {
    unsigned v[4] = {};
    const bool pad2 = encoded[i + 2] == '=', pad3 = encoded[i + 3] == '=';
    if ((pad2 && !pad3) || ((pad2 || pad3) && i + 4 != encoded.size())) return {};
    for (int n = 0; n < 4; n++) {
      if (n >= 2 && encoded[i + n] == '=') continue;
      const auto digit = alphabet.find(encoded[i + n]);
      if (digit == std::string::npos) return {};
      v[n] = static_cast<unsigned>(digit);
    }
    bytes.push_back(static_cast<char>((v[0] << 2) | (v[1] >> 4)));
    if (!pad2) bytes.push_back(static_cast<char>((v[1] << 4) | (v[2] >> 2)));
    if (!pad3) bytes.push_back(static_cast<char>((v[2] << 6) | v[3]));
  }
  const unsigned char signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (bytes.size() < 45 || bytes.size() > 65536 ||
      bytes.compare(0, 8, reinterpret_cast<const char *>(signature), 8) ||
      bytes.compare(12, 4, "IHDR") || bytes.compare(bytes.size() - 8, 4, "IEND")) return {};
  const auto be = [&](size_t at) {
    unsigned value = 0;
    for (size_t n = 0; n < 4; n++) value = (value << 8) | static_cast<unsigned char>(bytes[at + n]);
    return value;
  };
  const unsigned w = be(16), h = be(20);
  return be(8) == 13 && w && h && w <= 184 && h <= 138 ? bytes : std::string();
}

std::vector<Mod> parse(const std::string &text) {
  std::vector<Mod> out;
  Json j = Json::parse(text);
  for (size_t i = 0; i < j["mods"].size(); i++) {
    const Json &m = j["mods"][i];
    Mod mod;
    mod.id = m["id"].str();
    mod.name = m["name"].str(mod.id);
    mod.author = m["author"].str();
    mod.about = m["about"].str();
    mod.notice = m["notice"].str();
    mod.version = m["version"].str();
    mod.folder = m["folder"].str(mod.id);
    mod.picture = picturePng(m["picture"].str());
    for (size_t k = 0; k < m["parts"].size(); k++) {
      const Json &p = m["parts"][k];
      Part part;
      part.id = p["id"].str();
      part.name = p["name"].str(part.id);
      part.size = static_cast<long long>(p["size"].num(0));
      part.files = static_cast<long long>(p["files"].num(0));
      if (!part.id.empty())
        mod.parts.push_back(part);
    }
    // (a folder name only: never a path out of the mods folder)
    if (!mod.id.empty() && !mod.folder.empty() && mod.folder.find_first_of("/\\:") == std::string::npos &&
        mod.folder != "." && mod.folder != "..")
      out.push_back(mod);
  }
  return out;
}
} // namespace

// ours: a downloaded mod's picture (the catalogue's, checked by picturePng)
// written beside it, in its .modrepo folder, unless it's there already - so
// Your mods shows the picture the repository showed
void keepPicture(const Mod &m) {
  if (m.picture.empty())
    return;
  std::error_code ec;
  const fs::path dir = fs::path(Mods::folder()) / m.folder;
  if (!fs::is_directory(dir, ec))
    return;
  const fs::path file = dir / ".modrepo" / "picture.png";
  if (fs::exists(file, ec) && static_cast<size_t>(fs::file_size(file, ec)) == m.picture.size())
    return;
  fs::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary);
  out.write(m.picture.data(), static_cast<std::streamsize>(m.picture.size()));
}

bool available() { return client().ok; }

State state() {
  if (!available())
    return State::Unavailable;
  std::lock_guard<std::mutex> g(g_lock);
  return g_state;
}

std::string status() {
  if (!available())
    return "The mod repository comes with the installed game (setup.exe); this copy hasn't got it.";
  std::lock_guard<std::mutex> g(g_lock);
  return g_status;
}

std::vector<Mod> mods() {
  std::lock_guard<std::mutex> g(g_lock);
  return g_mods;
}

double progress() { return g_progress.load(); }
std::string downloading() {
  std::lock_guard<std::mutex> g(g_lock);
  return g_state == State::Installing ? g_downloading : "";
}
long long downloadedBytes() { return g_done.load(); }
long long downloadTotal() { return g_total.load(); }

void fetch() {
  if (!available())
    return;
  {
    std::lock_guard<std::mutex> g(g_lock);
    if (g_state == State::Fetching || g_state == State::Installing)
      return;
    g_state = State::Fetching;
    g_status = "Asking the mod repository what it has...";
  }
  std::thread([] {
    std::string text;
    const int n = catalogueText(text);
    std::lock_guard<std::mutex> g(g_lock);
    if (n < 0) {
      g_state = State::Failed;
      g_status = lastError();
      return;
    }
    g_mods = parse(text);
    g_state = State::Ready;
    g_status = g_mods.empty() ? "The repository has nothing yet." : "";
  }).detach();
}

void install(const std::string &mod, const std::string &part) {
  if (!available())
    return;
  {
    std::lock_guard<std::mutex> g(g_lock);
    if (g_state == State::Fetching || g_state == State::Installing)
      return;
    g_state = State::Installing;
    g_status = "Downloading...";
    g_downloading = mod + "/" + part;
  }
  g_progress = 0.0;
  g_done = 0;
  g_total = 0;
  std::string folder = Mods::folder();
  std::thread([mod, part, folder] {
    auto onProgress = [](void *, long long done, long long total) {
      if (total > 0)
        g_progress = static_cast<double>(done) / static_cast<double>(total);
      g_done = done;
      g_total = total;
    };
    int r = client().install(mod.c_str(), part.c_str(), folder.c_str(), onProgress, nullptr);
    std::lock_guard<std::mutex> g(g_lock);
    // (its picture, from the catalogue, kept with it: Your mods shows it too)
    if (r == 0)
      for (const Mod &m : g_mods)
        if (m.id == mod)
          keepPicture(m);
    g_state = r == 0 ? State::Ready : State::Failed;
    g_status = r == 0 ? "Downloaded: it's in your mods, switched off. Switch it on in Your mods." : lastError();
    g_progress = r == 0 ? 1.0 : 0.0;
  }).detach();
}

int cli(const std::string &what, const std::string &mod, const std::string &part) {
  auto failed = [](const std::string &why) {
    std::string o;
    for (char c : why)
      o += c == '"' || c == '\\' ? std::string("\\") + c : static_cast<unsigned char>(c) < 32 ? std::string(" ") : std::string(1, c);
    std::printf("{\"ok\": false, \"message\": \"%s\"}\n", o.c_str());
    std::fflush(stdout);
    return 1;
  };
  if (!available())
    return failed("This copy of the game has no online list.");
  // (asked for first either way: the DLL installs only what its own list has)
  std::string text;
  if (catalogueText(text) < 0)
    return failed(lastError());
  if (what == "list") {
    for (char &c : text) // (one line: a line break in JSON is only between things)
      if (c == '\r' || c == '\n')
        c = ' ';
    std::printf("{\"ok\": true, \"catalogue\": %s}\n", text.empty() ? "{}" : text.c_str());
    std::fflush(stdout);
    return 0;
  }
  if (what != "install")
    return failed("Not something it can do.");
  static Uint64 said = 0;
  auto onProgress = [](void *, long long done, long long total) {
    if (const Uint64 now = SDL_GetTicks(); now - said >= 200 || done == total) {
      said = now;
      std::printf("{\"done\": %lld, \"total\": %lld}\n", done, total);
      std::fflush(stdout);
    }
  };
  if (client().install(mod.c_str(), part.c_str(), Mods::folder().c_str(), onProgress, nullptr) != 0)
    return failed(lastError());
  for (const Mod &m : parse(text))
    if (m.id == mod)
      keepPicture(m);
  std::printf("{\"ok\": true}\n");
  std::fflush(stdout);
  return 0;
}

namespace {
// ours: a copy of a repository mod that didn't come through the repository
// (made on this PC, or copied in by hand) counts as yours when its own
// mod.json is the same mod (same id) and every file of that part is there -
// otherwise the repository offers to download what's already in your mods.
// mod.json read once per change of it (the list asks for every row)
struct LocalCopy {
  fs::file_time_type stamp{};
  std::string id, version;
  std::map<std::string, std::vector<std::string>> parts;
};
std::string localVersion(const fs::path &dir, const Mod &mod, const Part &part) {
  static std::map<std::string, LocalCopy> cache;
  std::error_code ec;
  const fs::path json = dir / "mod.json";
  const fs::file_time_type stamp = fs::last_write_time(json, ec);
  if (ec)
    return "";
  LocalCopy &c = cache[json.string()];
  if (c.stamp != stamp) {
    c = LocalCopy{};
    c.stamp = stamp;
    std::ifstream in(json);
    std::stringstream ss;
    ss << in.rdbuf();
    const Json j = Json::parse(ss.str());
    c.id = j["id"].str();
    c.version = j["version"].str("?");
    const Json &ps = j["parts"];
    for (size_t i = 0; i < ps.size(); i++) {
      std::vector<std::string> &files = c.parts[ps[i]["id"].str()];
      for (size_t f = 0; f < ps[i]["files"].size(); f++)
        files.push_back(ps[i]["files"][f].str());
    }
  }
  if (c.id != mod.id)
    return "";
  auto it = c.parts.find(part.id);
  if (it == c.parts.end() || it->second.empty())
    return "";
  for (const std::string &f : it->second)
    if (f.empty() || !fs::exists(dir / f, ec))
      return "";
  return c.version;
}
} // namespace

std::string installedVersion(const Mod &mod, const Part &part) {
  std::error_code ec;
  const fs::path dir = fs::path(Mods::folder()) / mod.folder;
  fs::path marker = dir / ".modrepo" / (part.id + ".json");
  if (!fs::exists(marker, ec))
    return localVersion(dir, mod, part);
  std::ifstream in(marker);
  std::stringstream ss;
  ss << in.rdbuf();
  return Json::parse(ss.str())["version"].str("?");
}

} // namespace ModRepo
