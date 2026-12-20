#include "IntroFilms.hpp"

#include <SDL3/SDL.h>

#include <cmath>
#include <filesystem>
#include <vector>

#include "Embed.hpp"
#include "IniReader.hpp"
#include "OriginalConstants.hpp"
#include "Window.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#endif

namespace IntroFilms {

#ifdef _WIN32
namespace {

template <class T> void release(T *&p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

// One film opened for reading: its pictures as 32-bit RGB, its sound as
// 16-bit PCM (ours: Windows' own decoders, Media Foundation - the original
// had DirectShow play them, zoo.exe 0x52c1da)
struct Film {
  IMFSourceReader *reader = nullptr;
  int w = 0, h = 0;
  LONG stride = 0;
  bool sound = false;
  SDL_AudioSpec spec{};
  ~Film() { release(reader); }
};

bool open(const std::wstring &path, Film &f) {
  IMFAttributes *attrs = nullptr;
  if (FAILED(MFCreateAttributes(&attrs, 1)))
    return false;
  attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
  HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), attrs, &f.reader);
  release(attrs);
  if (FAILED(hr))
    return false;
  f.reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
  f.reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

  IMFMediaType *type = nullptr;
  MFCreateMediaType(&type);
  type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
  hr = f.reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
  release(type);
  if (FAILED(hr))
    return false;
  IMFMediaType *got = nullptr;
  if (FAILED(f.reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &got)))
    return false;
  UINT32 w = 0, h = 0;
  MFGetAttributeSize(got, MF_MT_FRAME_SIZE, &w, &h);
  UINT32 stride = 0;
  f.stride = SUCCEEDED(got->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? static_cast<LONG>(stride)
                                                                       : static_cast<LONG>(w * 4);
  release(got);
  f.w = static_cast<int>(w);
  f.h = static_cast<int>(h);
  if (f.w <= 0 || f.h <= 0)
    return false;

  MFCreateMediaType(&type);
  type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
  type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
  if (SUCCEEDED(f.reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, type)) &&
      SUCCEEDED(f.reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &got))) {
    f.spec.format = SDL_AUDIO_S16LE;
    f.spec.channels = static_cast<int>(MFGetAttributeUINT32(got, MF_MT_AUDIO_NUM_CHANNELS, 2));
    f.spec.freq = static_cast<int>(MFGetAttributeUINT32(got, MF_MT_AUDIO_SAMPLES_PER_SECOND, 44100));
    release(got);
    f.sound = f.spec.channels > 0 && f.spec.freq > 0 &&
              SUCCEEDED(f.reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE));
  }
  release(type);
  return true;
}

// A sample's bytes, in one piece
bool sampleBytes(IMFSample *s, std::vector<BYTE> &out) {
  IMFMediaBuffer *buf = nullptr;
  if (FAILED(s->ConvertToContiguousBuffer(&buf)))
    return false;
  BYTE *data = nullptr;
  DWORD len = 0;
  bool ok = SUCCEEDED(buf->Lock(&data, nullptr, &len));
  if (ok) {
    out.assign(data, data + len);
    buf->Unlock();
  }
  release(buf);
  return ok;
}

// The film's picture on the window: the whole of it, as the original's film
// window was (zoo.exe 0x52c310: SetWindowPosition to the client rectangle),
// 4:3 like the original's screen. ours: on a window of another shape it
// keeps its shape, with black beside it
SDL_Rect place(Window *window, int w, int h) {
  int ww = 0, wh = 0;
  SDL_GetWindowSize(window->window, &ww, &wh);
  SDL_Rect r = {0, 0, ww, wh};
  if (static_cast<long long>(ww) * h > static_cast<long long>(wh) * w) {
    r.w = static_cast<int>(static_cast<long long>(wh) * w / h);
    r.x = (ww - r.w) / 2;
  } else {
    r.h = static_cast<int>(static_cast<long long>(ww) * h / w);
    r.y = (wh - r.h) / 2;
  }
  return r;
}

enum class Ended { Played, Skipped, Closed };

// Plays one film till its end or a key or click (zoo.exe 0x52bb3e, the film
// window's messages: WM_KEYDOWN, WM_LBUTTONDOWN and WM_RBUTTONDOWN stop it;
// WM_CLOSE ends the game)
Ended playOne(Window *window, const std::string &file, int volume) {
  Film film;
  std::wstring wide = std::filesystem::path(file).wstring();
  if (!open(wide, film)) {
    SDL_Log("[films] %s: can't be played here", file.c_str());
    return Ended::Played;
  }
  SDL_Texture *tex = SDL_CreateTexture(window->renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                       film.w, film.h);
  if (!tex)
    return Ended::Played;
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
  SDL_AudioStream *sound = nullptr;
  if (film.sound) {
    sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &film.spec, nullptr, nullptr);
    if (sound) {
      // (DirectShow's volume: hundredths of a decibel, -10000 silent)
      float gain = volume <= -10000 ? 0.0f : static_cast<float>(std::pow(10.0, volume / 2000.0));
      SDL_SetAudioStreamGain(sound, gain);
    }
  }
  const int bytesPerSecond = film.spec.freq * film.spec.channels * 2;

  std::vector<BYTE> bytes, rows;
  bool videoEnd = false, soundEnd = !sound, havePicture = false, pending = false;
  LONGLONG pendingAt = 0;
  Uint64 start = 0;
  Ended how = Ended::Played;
  while (true) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT)
        how = Ended::Closed;
      else if (e.type == SDL_EVENT_KEY_DOWN)
        how = Ended::Skipped;
      else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
               (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT))
        how = Ended::Skipped;
    }
    if (Embed::quitAsked())
      how = Ended::Closed;
    if (how != Ended::Played)
      break;

    // its sound kept half a second ahead
    while (sound && !soundEnd && SDL_GetAudioStreamQueued(sound) < bytesPerSecond / 2) {
      DWORD flags = 0;
      LONGLONG at = 0;
      IMFSample *s = nullptr;
      if (FAILED(film.reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, &at, &s)) ||
          (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)))
        soundEnd = true;
      if (s) {
        if (sampleBytes(s, bytes))
          SDL_PutAudioStreamData(sound, bytes.data(), static_cast<int>(bytes.size()));
        release(s);
      }
    }
    if (!start) {
      start = SDL_GetTicksNS();
      if (sound)
        SDL_ResumeAudioStreamDevice(sound);
    }
    // the next picture, shown when its time comes (100 ns units)
    if (!pending && !videoEnd) {
      DWORD flags = 0;
      IMFSample *s = nullptr;
      if (FAILED(film.reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &pendingAt, &s)) ||
          (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)))
        videoEnd = true;
      if (s) {
        pending = sampleBytes(s, bytes);
        release(s);
      }
    }
    const LONGLONG now = static_cast<LONGLONG>((SDL_GetTicksNS() - start) / 100);
    if (pending && pendingAt <= now) {
      const int pitch = film.w * 4;
      const LONG step = film.stride ? film.stride : pitch;
      const size_t need = static_cast<size_t>(std::abs(step)) * (film.h - 1) + pitch;
      if (bytes.size() >= need) {
        rows.resize(static_cast<size_t>(pitch) * film.h);
        for (int y = 0; y < film.h; y++) {
          // (a negative stride: the rows bottom up)
          size_t from = step > 0 ? static_cast<size_t>(step) * y : static_cast<size_t>(-step) * (film.h - 1 - y);
          memcpy(rows.data() + static_cast<size_t>(pitch) * y, bytes.data() + from, pitch);
        }
        SDL_UpdateTexture(tex, nullptr, rows.data(), pitch);
        havePicture = true;
      }
      pending = false;
    }
    if (videoEnd && !pending && (soundEnd || !sound) && (!sound || SDL_GetAudioStreamQueued(sound) == 0))
      break;

    window->clear();
    if (havePicture) {
      SDL_Rect dst = place(window, film.w, film.h);
      ZT_RenderCopy(window->renderer, tex, nullptr, &dst);
    }
    window->present();
  }
  if (sound)
    SDL_DestroyAudioStream(sound);
  SDL_DestroyTexture(tex);
  return how;
}

} // namespace
#endif

// zoo.exe 0x52bcfd: before the loading screen, MSLOGO with movieVolume1 if
// [UI] playMovie is on, then BFLOGO with movieVolume2 if playSecondMovie
// is; each named "MSLOGO." plus WMV on Windows after 2000 (AVI before it)
// in the game's folder. The pointer's hidden over them (0x52c328
// HideCursor). Closing the window quits (0x52bcfd's DAT_00643e1c)
bool play(Window *window, IniReader &ini, const std::string &gameFolder) {
#ifdef _WIN32
  if (ini.getInt("UI", "playMovie", 0) == 0)
    return true;
  std::string folder = gameFolder;
  if (!folder.empty() && folder.back() != '/' && folder.back() != '\\')
    folder += '/';
  bool fresh = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
    if (fresh)
      CoUninitialize();
    return true;
  }
  SDL_HideCursor();
  bool open = true;
  struct {
    const char *name;
    const char *volumeKey;
    const char *onKey;
  } films[] = {{"MSLOGO.WMV", "movieVolume1", nullptr}, {"BFLOGO.WMV", "movieVolume2", "playSecondMovie"}};
  for (auto &f : films) {
    if (f.onKey && ini.getInt("UI", f.onKey, 0) == 0)
      continue;
    std::string path = folder + f.name;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
      continue;
    if (playOne(window, path, ini.getInt("UI", f.volumeKey, Original::movieVolumeMissing)) == Ended::Closed) {
      open = false;
      break;
    }
  }
  SDL_ShowCursor();
  MFShutdown();
  if (fresh)
    CoUninitialize();
  return open;
#else
  (void)window;
  (void)ini;
  (void)gameFolder;
  return true;
#endif
}

} // namespace IntroFilms
