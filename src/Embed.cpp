#include "Embed.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>


#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "SessionVolume.hpp"

namespace {
std::atomic<bool> g_active{false}, g_quit{false}, g_hidden{true}, g_snap{false}, g_elements{false}, g_terrain{false};
int g_terrainBox[4] = {};
std::atomic<bool> g_heldKeys[SDL_SCANCODE_COUNT]{};
std::atomic<bool> g_pressed{false}; // (press / release: a drag's button held)
// (shot <file>: set by the listening thread, taken by the game's)
std::mutex g_shotLock;
std::string g_shotPath;
// (feature <name> on|off: set by the listening thread, taken by the game's)
std::string g_featureLine; // (several waiting: one a line)
// (open <file.zoo>, the same way; run auto|on|hold; state)
std::string g_openPath;
enum class Run { Auto, On, Hold };
std::atomic<Run> g_run{Run::Auto};
std::atomic<bool> g_state{false};
HWND g_child = nullptr, g_owner = nullptr;
SDL_Window *g_window = nullptr;

// A click at a point in the window (its pixels), as SDL events: the Lab
// testing menus in Play without anyone's mouse
void clickAt(int x, int y, int button) {
  Uint32 id = g_window ? SDL_GetWindowID(g_window) : 0;
  SDL_Event e{};
  e.type = SDL_EVENT_MOUSE_MOTION;
  e.motion.windowID = id;
  e.motion.x = x;
  e.motion.y = y;
  SDL_PushEvent(&e);
  SDL_Delay(60);
  for (Uint32 type : {static_cast<Uint32>(SDL_EVENT_MOUSE_BUTTON_DOWN), static_cast<Uint32>(SDL_EVENT_MOUSE_BUTTON_UP)}) {
    SDL_Event b{};
    b.type = type;
    b.button.windowID = id;
    b.button.button = static_cast<Uint8>(button);
    b.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    b.button.clicks = 1;
    b.button.x = x;
    b.button.y = y;
    SDL_PushEvent(&b);
    SDL_Delay(80);
  }
}

// The Windows dialog the game has open, if any (a visible #32770 of this
// process: Save a zoo... / Load a zoo...)
HWND openDialog() {
  struct Find {
    HWND found = nullptr;
  } f;
  EnumWindows(
      [](HWND h, LPARAM l) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        char cls[16] = {};
        GetClassNameA(h, cls, sizeof cls);
        if (pid == GetCurrentProcessId() && IsWindowVisible(h) && IsWindowEnabled(h) && !std::strcmp(cls, "#32770")) {
          reinterpret_cast<Find *>(l)->found = h;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&f));
  return f.found;
}

// "dialog text <name>" fills the open file dialog's name, "dialog ok" /
// "dialog cancel" presses its button (as the original's hook does for its
// dialogs: the Lab testing Load Game in Play without anyone's mouse)
void dialogCommand(const char *arg) {
  while (*arg == ' ')
    arg++;
  HWND d = openDialog();
  if (!d) {SDL_Log("[Lab] no open file dialog");return;}
  char title[256]={};GetWindowTextA(d,title,sizeof title);
  SDL_Log("[Lab] dialog %s",title);
  if(!std::strcmp(arg,"inspect")) {
    EnumChildWindows(d,[](HWND control,LPARAM)->BOOL {
      char cls[64]={},label[1024]={};
      GetClassNameA(control,cls,sizeof cls);GetWindowTextA(control,label,sizeof label);
      if(!std::strcmp(cls,"Edit")||!std::strcmp(cls,"ComboBox")||!std::strcmp(cls,"Button")||!std::strcmp(cls,"Static"))
        SDL_Log("[Lab] dialog control %d %s enabled=%d text=%s",GetDlgCtrlID(control),cls,int(IsWindowEnabled(control)),label);
      return TRUE;
    },0);
  } else if (!std::strncmp(arg, "text ", 5)) {
    std::string name = arg + 5;
    while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
      name.pop_back();
    // (the old-style dialog's name box is control 1152; the Explorer-style
    // one's is an Edit two down inside control 1148 - ComboBoxEx32, then
    // ComboBox - so its children are searched all the way down)
    auto firstEdit = [](HWND parent) {
      struct Want {
        HWND found = nullptr;
      } w;
      EnumChildWindows(
          parent,
          [](HWND h, LPARAM l) -> BOOL {
            char cls[16] = {};
            GetClassNameA(h, cls, sizeof cls);
            if (!std::strcmp(cls, "Edit")) {
              reinterpret_cast<Want *>(l)->found = h;
              return FALSE;
            }
            return TRUE;
          },
          reinterpret_cast<LPARAM>(&w));
      return w.found;
    };
    HWND edit = GetDlgItem(d, 1152);
    if (!edit)
      if (HWND combo = GetDlgItem(d, 1148))
        edit = firstEdit(combo);
    if (!edit)
      edit = firstEdit(d);
    if (edit)
      SendMessageA(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(name.c_str()));
  } else if (!std::strncmp(arg,"filter ",7)) {
    const int index=std::atoi(arg+7)-1;
    // Modern common dialogs nest the type combo below another window.
    struct Choice {HWND combo=nullptr;} choice;
    EnumChildWindows(d,[](HWND control,LPARAM data)->BOOL {
      char cls[64]={};GetClassNameA(control,cls,sizeof cls);
      if(std::strcmp(cls,"ComboBox"))return TRUE;
      const int count=int(SendMessageA(control,CB_GETCOUNT,0,0));
      for(int i=0;i<count;++i) {
        const int length=int(SendMessageA(control,CB_GETLBTEXTLEN,i,0));
        if(length<=0||length>=512)continue;
        char label[512]={};SendMessageA(control,CB_GETLBTEXT,i,reinterpret_cast<LPARAM>(label));
        if(std::strstr(label,"Engine-only save")) {
          reinterpret_cast<Choice *>(data)->combo=control;return FALSE;
        }
      }
      return TRUE;
    },reinterpret_cast<LPARAM>(&choice));
    HWND combo=choice.combo?choice.combo:GetDlgItem(d,1136);
    if(combo && index>=0 && index<SendMessageA(combo,CB_GETCOUNT,0,0)) {
      SendMessageA(combo,CB_SETCURSEL,index,0);
      // Explorer commits its type choice on SELENDOK, as a real dropdown
      // selection does. Changing the combo index alone is only cosmetic.
      SendMessageA(d,WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(combo),CBN_SELENDOK),reinterpret_cast<LPARAM>(combo));
      if(GetParent(combo)!=d)
        SendMessageA(GetParent(combo),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(combo),CBN_SELENDOK),reinterpret_cast<LPARAM>(combo));
      SDL_Log("[Lab] file-type choice %d",index+1);
    } else SDL_Log("[Lab] file-type choice control unavailable");
  } else if (!std::strncmp(arg, "ok", 2) || !std::strncmp(arg, "cancel", 6)) {
    HWND button = GetDlgItem(d, arg[0] == 'o' ? IDOK : IDCANCEL);
    if (!button && arg[0] == 'o') {
      // SDL's standard error dialog uses id 100 for its sole OK button.
      HWND candidate = GetDlgItem(d, 100);
      char text[32] = {};
      if (candidate) GetWindowTextA(candidate, text, sizeof text);
      if (!std::strcmp(text, "OK")) button = candidate;
    }
    if (button) PostMessageA(button, BM_CLICK, 0, 0);
  }
}

// A key held down for so long, as SDL events ("hold Right 800": the map
// scrolled with the arrow keys, the Lab looking round in Play without
// anyone's keyboard)
void holdKey(const char *name, int ms) {
  SDL_Scancode sc = SDL_GetScancodeFromName(name);
  if (sc == SDL_SCANCODE_UNKNOWN)
    return;
  Uint32 id = g_window ? SDL_GetWindowID(g_window) : 0;
  for (Uint32 type : {static_cast<Uint32>(SDL_EVENT_KEY_DOWN), static_cast<Uint32>(SDL_EVENT_KEY_UP)}) {
    SDL_Event e{};
    e.type = type;
    e.key.windowID = id;
    e.key.down = type == SDL_EVENT_KEY_DOWN;
    e.key.scancode = sc;
    e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
    g_heldKeys[sc].store(type == SDL_EVENT_KEY_DOWN, std::memory_order_relaxed);
    SDL_PushEvent(&e);
    if (type == SDL_EVENT_KEY_DOWN)
      SDL_Delay(static_cast<Uint32>(ms > 0 ? ms : 1));
  }
}

// One command from the Lab app; false: quit
bool command(const char *line) {
  int x, y, w, h;
  if (std::sscanf(line, "volume %d", &x) == 1) {
    setSessionVolume(x / 100.0f);
  } else if (bool screen = std::sscanf(line, "rect %d %d %d %d", &x, &y, &w, &h) == 4;
             screen || std::sscanf(line, "place %d %d %d %d", &x, &y, &w, &h) == 4) {
    // (place: in the Lab window's client area; rect: on the screen, as an
    // older Lab says it. On top of the Lab's page, its sibling - and posted
    // to the game's thread, not waited for)
    POINT at{x, y};
    if (screen)
      ScreenToClient(g_owner, &at);
    SetWindowPos(g_child, HWND_TOP, at.x, at.y, w > 1 ? w : 1, h > 1 ? h : 1, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS);
    g_hidden = false;
  } else if (std::strncmp(line, "hide", 4) == 0) {
    ShowWindowAsync(g_child, SW_HIDE);
    g_hidden = true;
  } else if (std::strncmp(line, "show", 4) == 0) {
    ShowWindowAsync(g_child, SW_SHOWNA);
    g_hidden = false;
  } else if (std::sscanf(line, "click %d %d", &x, &y) == 2) {
    clickAt(x, y, SDL_BUTTON_LEFT);
  } else if (std::sscanf(line, "rclick %d %d", &x, &y) == 2) {
    clickAt(x, y, SDL_BUTTON_RIGHT);
  } else if (std::sscanf(line, "move %d %d", &x, &y) == 2) {
    // (the mouse there and left: hovering - a tooltip, a lit piece; with
    // the button pressed, a drag)
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
    e.motion.x = x;
    e.motion.y = y;
    e.motion.state = g_pressed ? SDL_BUTTON_LMASK : 0;
    SDL_PushEvent(&e);
  } else if (std::sscanf(line, "press %d %d", &x, &y) == 2 || std::sscanf(line, "release %d %d", &x, &y) == 2) {
    // The left button pressed or let go there: with moves between, a drag at
    // the Lab's own pace - a slider held still on a stop, a fence dragged out
    bool down = line[0] == 'p';
    g_pressed = down;
    SDL_Event b{};
    b.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    b.button.windowID = g_window ? SDL_GetWindowID(g_window) : 0;
    b.button.button = SDL_BUTTON_LEFT;
    b.button.down = down;
    b.button.clicks = 1;
    b.button.x = x;
    b.button.y = y;
    SDL_PushEvent(&b);
  } else if (std::strncmp(line, "snap", 4) == 0) {
    g_snap = true;
  } else if (std::strncmp(line, "elements", 8) == 0) {
    g_elements = true;
  } else if (std::sscanf(line, "terrain %d %d %d %d", &g_terrainBox[0], &g_terrainBox[1], &g_terrainBox[2],
                         &g_terrainBox[3]) == 4) {
    g_terrain = true;
  } else if (std::strncmp(line, "shot ", 5) == 0) {
    std::string path = line + 5;
    while (!path.empty() && (path.back() == '\n' || path.back() == '\r' || path.back() == ' '))
      path.pop_back();
    std::lock_guard<std::mutex> hold(g_shotLock);
    g_shotPath = path;
  } else if (std::strncmp(line, "open ", 5) == 0) {
    std::string path = line + 5;
    while (!path.empty() && (path.back() == '\n' || path.back() == '\r' || path.back() == ' '))
      path.pop_back();
    std::lock_guard<std::mutex> hold(g_shotLock);
    g_openPath = path;
  } else if (std::strncmp(line, "run ", 4) == 0) {
    g_run = std::strncmp(line + 4, "on", 2) == 0 ? Run::On : std::strncmp(line + 4, "hold", 4) == 0 ? Run::Hold : Run::Auto;
  } else if (std::strncmp(line, "state", 5) == 0) {
    g_state = true;
  } else if (std::strncmp(line, "dialog", 6) == 0) {
    dialogCommand(line + 6);
  } else if (std::strncmp(line, "feature ", 8) == 0) {
    // (ours: an addition switched on or off for this run only - not saved -
    // so a test in Play runs as the original whatever the player's switches)
    std::string what = line + 8;
    while (!what.empty() && (what.back() == '\n' || what.back() == '\r' || what.back() == ' '))
      what.pop_back();
    std::lock_guard<std::mutex> hold(g_shotLock);
    g_featureLine += (g_featureLine.empty() ? "" : "\n") + what;
  } else if (char key[32] = {}; std::sscanf(line, "hold %31s %d", key, &x) == 2) {
    holdKey(key, x);
  } else if (std::strncmp(line, "focus", 5) == 0) {
    // (a child can't be the window in front: the keyboard's given it with
    // this thread's input joined to the game's for the moment)
    DWORD game = GetWindowThreadProcessId(g_child, nullptr), self = GetCurrentThreadId();
    AttachThreadInput(self, game, TRUE);
    SetFocus(g_child);
    AttachThreadInput(self, game, FALSE);
  } else if (std::strncmp(line, "quit", 4) == 0) {
    return false;
  }
  return true;
}

void listen() {
  // (stdin: one command a line, from the Lab app)
  CoInitializeEx(nullptr, COINIT_MULTITHREADED); // (for volume)
  // (the Lab's pixels as they are, on any monitor's scaling)
  using DpiFn = HANDLE(WINAPI *)(HANDLE);
  if (auto dpi = reinterpret_cast<DpiFn>(GetProcAddress(GetModuleHandleA("user32.dll"), "SetThreadDpiAwarenessContext")))
    dpi(reinterpret_cast<HANDLE>(-4)); // (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
  HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
  std::string buf;
  char chunk[512];
  DWORD n;
  bool going = true;
  while (going && in && ReadFile(in, chunk, sizeof chunk, &n, nullptr) && n) {
    buf.append(chunk, n);
    // (rect/place lines in a row - the Lab being dragged or resized - are
    // only where it ended up: the last one's done, before what comes after)
    std::string rect;
    size_t nl;
    while (going && (nl = buf.find('\n')) != std::string::npos) {
      std::string line = buf.substr(0, nl);
      buf.erase(0, nl + 1);
      if (!line.compare(0, 5, "rect ") || !line.compare(0, 6, "place ")) {
        rect = line;
        continue;
      }
      if (!rect.empty())
        command(rect.c_str()), rect.clear();
      going = command(line.c_str());
    }
    if (going && !rect.empty())
      command(rect.c_str());
  }
  // (asked to, or the Lab app gone: the game goes too)
  g_quit = true;
  SDL_Event e{};
  e.type = SDL_EVENT_QUIT;
  SDL_PushEvent(&e);
}
} // namespace

namespace Embed {
bool into(SDL_Window *window, const char *ownerHandle) {
  // (SDL3: the window's HWND is one of its properties)
  g_child = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
  if (!g_child)
    return false;
  g_window = window;
  g_owner = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::strtoull(ownerHandle, nullptr, 0)));
  if (!g_child || !g_owner || !IsWindow(g_owner))
    return false;
  // A borderless child of the Lab's window, over its Play view: Windows
  // moves it with the Lab's, in the same step (a window of its own, moved
  // after, trailed behind a fast drag). The Lab draws its page without
  // DirectComposition, or the page would cover it
  LONG style = GetWindowLong(g_child, GWL_STYLE);
  style &= ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_POPUP);
  style |= WS_CHILD | WS_CLIPSIBLINGS;
  SetWindowLong(g_child, GWL_STYLE, style);
  LONG ex = GetWindowLong(g_child, GWL_EXSTYLE);
  // (its clicks aren't told to the Lab's page: it takes the keyboard back)
  SetWindowLong(g_child, GWL_EXSTYLE, (ex | WS_EX_NOPARENTNOTIFY) & ~WS_EX_APPWINDOW);
  SetParent(g_child, g_owner);
  SetWindowPos(g_child, HWND_TOP, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_HIDEWINDOW);
  // (clicked: the keyboard to it, as a window of its own got it by being
  // activated)
  SDL_AddEventWatch(
      [](void *, SDL_Event *e) -> bool {
        if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && GetWindowThreadProcessId(g_child, nullptr) == GetCurrentThreadId() && GetFocus() != g_child)
          SetFocus(g_child);
        return true;
      },
      nullptr);
  g_active = true;
  std::thread(listen).detach();
  // (the Lab places the window once it reads this: its own timers could
  // all pass before a slow start made the window, which then stayed hidden)
  std::printf("[Embed] ready\n");
  std::fflush(stdout);
  return true;
}
bool active() { return g_active; }
bool quitAsked() { return g_quit; }
bool hidden() {
  const Run run = g_run;
  return g_active && (run == Run::Hold || (run == Run::Auto && g_hidden));
}
bool stateAsked() { return g_state.exchange(false); }
std::string openAsked() {
  std::lock_guard<std::mutex> hold(g_shotLock);
  std::string path;
  path.swap(g_openPath);
  return path;
}
const bool *keyboardState() {
  const bool *physical = SDL_GetKeyboardState(nullptr);
  if (!g_active) return physical;
  static bool combined[SDL_SCANCODE_COUNT]{};
  for (int key = 0; key < SDL_SCANCODE_COUNT; ++key)
    combined[key] = physical[key] || g_heldKeys[key].load(std::memory_order_relaxed);
  return combined;
}
bool snapAsked() { return g_snap.exchange(false); }
bool elementsAsked() { return g_elements.exchange(false); }
bool terrainAsked(int &x0, int &y0, int &x1, int &y1) {
  if (!g_terrain.exchange(false))
    return false;
  x0 = g_terrainBox[0], y0 = g_terrainBox[1], x1 = g_terrainBox[2], y1 = g_terrainBox[3];
  return true;
}
std::string featureAsked() {
  std::lock_guard<std::mutex> hold(g_shotLock);
  std::string line;
  const size_t nl = g_featureLine.find('\n');
  line = g_featureLine.substr(0, nl);
  g_featureLine = nl == std::string::npos ? std::string() : g_featureLine.substr(nl + 1);
  return line;
}
std::string shotAsked() {
  std::lock_guard<std::mutex> hold(g_shotLock);
  std::string path;
  path.swap(g_shotPath);
  return path;
}
} // namespace Embed
