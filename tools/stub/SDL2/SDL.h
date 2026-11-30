// Tiny SDL2 stand-in used only for host-side syntax checking of src/main.cpp
// and src/font.cpp when SDL is not installed:
//   g++ -fsyntax-only -std=c++17 -I tools/stub -I src src/main.cpp src/font.cpp
// It is NOT a build path and implements nothing.
#pragma once

#include <cstdint>

typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef int16_t Sint16;
typedef int32_t Sint32;
typedef uint32_t Uint32;
typedef Sint32 SDL_Keycode;

struct SDL_Window;
struct SDL_Renderer;
struct SDL_GameController;
typedef int SDL_GameControllerButton;

struct SDL_Rect {
    int x, y, w, h;
};

typedef int SDL_Scancode;

struct SDL_Keysym {
    SDL_Scancode scancode;
    SDL_Keycode sym;
};

union SDL_Event {
    Uint32 type;
    struct {
        SDL_Keysym keysym;
    } key;
    struct {
        Uint8 button;
    } cbutton;
    struct {
        Sint32 which;
    } cdevice;
    struct {
        Uint8 axis;
        Sint16 value;
    } caxis;
};

enum {
    SDL_QUIT = 0x100,
    SDL_KEYDOWN = 0x300,
    SDL_KEYUP = 0x301,
    SDL_CONTROLLERAXISMOTION = 0x650,
    SDL_CONTROLLERBUTTONDOWN = 0x651,
    SDL_CONTROLLERBUTTONUP = 0x652,
    SDL_CONTROLLERDEVICEADDED = 0x653,
    SDL_CONTROLLERDEVICEREMOVED = 0x654,
};

enum {
    SDL_INIT_VIDEO = 0x20,
    SDL_INIT_GAMECONTROLLER = 0x2000,
};

enum {
    SDL_WINDOW_SHOWN = 0x4,
};

enum {
    SDL_WINDOWPOS_CENTERED = 0x2FFF0000,
};

enum {
    SDL_RENDERER_SOFTWARE = 1,
    SDL_RENDERER_ACCELERATED = 2,
};

enum {
    SDL_BLENDMODE_NONE = 0,
    SDL_BLENDMODE_ADD = 2,
    SDL_BLENDMODE_BLEND = 1,
};

enum {
    SDLK_BACKSPACE = 8,
    SDLK_TAB = 9,
    SDLK_RETURN = 13,
    SDLK_ESCAPE = 27,
    SDLK_SPACE = 32,
    SDLK_q = 113,
    SDLK_s = 115,
    SDLK_r = 114,
    SDLK_g = 103,
    SDLK_a = 97,
    SDLK_d = 100,
    SDLK_f = 102,
    SDLK_v = 118,
    SDLK_x = 120,
    SDLK_z = 122,
    SDLK_c = 99,
    SDLK_LSHIFT = 1073742049,
    SDLK_y = 121,
    SDLK_LEFT = 1073741904,
    SDLK_RIGHT = 1073741903,
    SDLK_b = 98,
    SDLK_B = 98,
    SDLK_UP = 1073741904,
    SDLK_DOWN = 1073741905,
};

enum {
    SDL_CONTROLLER_BUTTON_A = 0,
    SDL_CONTROLLER_BUTTON_B = 1,
    SDL_CONTROLLER_BUTTON_X = 2,
    SDL_CONTROLLER_BUTTON_Y = 3,
    SDL_CONTROLLER_BUTTON_BACK = 4,
    SDL_CONTROLLER_BUTTON_START = 6,
    SDL_CONTROLLER_BUTTON_LEFTSTICK = 7,
    SDL_CONTROLLER_BUTTON_RIGHTSTICK = 8,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER = 9,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER = 10,
    SDL_CONTROLLER_BUTTON_DPAD_UP = 11,
    SDL_CONTROLLER_BUTTON_DPAD_DOWN = 12,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT = 13,
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT = 14,
};

int SDL_Init(Uint32 flags);
void SDL_Quit(void);
const char* SDL_GetError(void);
int SDL_NumJoysticks(void);
int SDL_IsGameController(int index);
SDL_GameController* SDL_GameControllerOpen(int index);
void SDL_GameControllerClose(SDL_GameController* pad);
SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags);
void SDL_DestroyWindow(SDL_Window* w);
SDL_Renderer* SDL_CreateRenderer(SDL_Window* w, int index, Uint32 flags);
void SDL_DestroyRenderer(SDL_Renderer* r);
int SDL_SetRenderDrawColor(SDL_Renderer* r, Uint8 rr, Uint8 gg, Uint8 bb, Uint8 aa);
int SDL_SetRenderDrawBlendMode(SDL_Renderer* r, int mode);
int SDL_RenderClear(SDL_Renderer* r);
int SDL_RenderFillRect(SDL_Renderer* r, const SDL_Rect* rect);
void SDL_RenderPresent(SDL_Renderer* r);
int SDL_PollEvent(SDL_Event* e);
void SDL_Delay(Uint32 ms);
int SDL_SetHint(const char* name, const char* value);
struct SDL_Texture;

enum {
    SDL_PIXELFORMAT_RGBA32 = 0
    ,SDL_PIXELFORMAT_ARGB8888 = 0x16362004,
    SDL_TEXTUREACCESS_STATIC = 0,
    SDL_TEXTUREACCESS_STREAMING = 1,
};

SDL_Texture* SDL_CreateTexture(SDL_Renderer* r, Uint32 format, int access, int w, int h);
void SDL_DestroyTexture(SDL_Texture* t);
int SDL_UpdateTexture(SDL_Texture* t, const SDL_Rect* rect, const void* pixels, int pitch);
int SDL_SetTextureBlendMode(SDL_Texture* t, int mode);
int SDL_SetTextureColorMod(SDL_Texture* t, Uint8 rr, Uint8 gg, Uint8 bb);
int SDL_SetTextureAlphaMod(SDL_Texture* t, Uint8 aa);
int SDL_RenderCopy(SDL_Renderer* r, SDL_Texture* t, const SDL_Rect* src, const SDL_Rect* dst);
int SDL_RenderDrawRect(SDL_Renderer* r, const SDL_Rect* rect);

typedef Uint32 SDL_AudioDeviceID;
typedef void (*SDL_AudioCallback)(void* userdata, Uint8* stream, int len);

struct SDL_AudioSpec {
    int freq;
    Uint16 format;
    Uint8 channels;
    Uint8 silence;
    Uint16 samples;
    Uint16 padding;
    Uint32 size;
    SDL_AudioCallback callback;
    void* userdata;
};

enum {
    AUDIO_S16SYS = 0x8010,
    SDL_INIT_AUDIO = 0x10,
};

SDL_AudioDeviceID SDL_OpenAudioDevice(const char* device, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes);
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev);
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on);

typedef int SDL_ScancodeInt;
const char* SDL_GetScancodeName(SDL_Scancode scancode);
const char* SDL_GameControllerGetStringForButton(SDL_GameControllerButton button);

enum { SDL_CONTROLLER_BUTTON_MAX = 21 };
int SDL_QueryTexture(SDL_Texture* t, Uint32* format, int* access, int* w, int* h);
typedef struct SDL_ControllerAxisEvent {
    Uint32 type;
    Uint32 which;
    Uint8 axis;
    Sint16 value;
} SDL_ControllerAxisEvent;

Uint32 SDL_GetTicks(void);

int SDL_RenderSetClipRect(SDL_Renderer* r, const SDL_Rect* rect);

enum { SDL_FLIP_NONE = 0, SDL_FLIP_HORIZONTAL = 1, SDL_FLIP_VERTICAL = 2 };
int SDL_RenderCopyEx(SDL_Renderer* r, SDL_Texture* t, const SDL_Rect* src, const SDL_Rect* dst,
                     double angle, const void* center, int flip);

#define SDL_VERSION_ATLEAST(x, y, z) ((SDL_MAJOR_VERSION > (x)) || (SDL_MAJOR_VERSION == (x) && SDL_MINOR_VERSION > (y)) || (SDL_MAJOR_VERSION == (x) && SDL_MINOR_VERSION == (y) && SDL_PATCHLEVEL >= (z)))
#define SDL_MAJOR_VERSION 2
#define SDL_MINOR_VERSION 0
#define SDL_PATCHLEVEL 20
enum SDL_ScaleMode { SDL_ScaleModeNearest, SDL_ScaleModeLinear, SDL_ScaleModeBest };
int SDL_SetTextureScaleMode(SDL_Texture* t, int mode);
