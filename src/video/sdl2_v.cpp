/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file sdl2_v.cpp Implementation of the SDL2 video driver. */

#include "../stdafx.h"
#include "../openttd.h"
#include "../gfx_func.h"
#include "../blitter/factory.hpp"
#include "../thread.h"
#include "../progress.h"
#include "../core/math_func.hpp"
#include "../core/geometry_func.hpp"
#include "../core/utf8.hpp"
#include "../fileio_func.h"
#include "../framerate_type.h"
#include "../window_func.h"
#include "../viewport_func.h"
#include "sdl2_v.h"
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#ifdef __EMSCRIPTEN__
#	include <emscripten.h>
#	include <emscripten/html5.h>
#endif
#include "../safeguards.h"

void VideoDriver_SDL_Base::MakeDirty(int left, int top, int width, int height)
{
	Rect r = {left, top, left + width, top + height};
	this->dirty_rect = BoundingRect(this->dirty_rect, r);
}

void VideoDriver_SDL_Base::CheckPaletteAnim()
{
	if (!CopyPalette(this->local_palette)) return;
	this->MakeDirty(0, 0, _screen.width, _screen.height);
}

static const Dimension default_resolutions[] = {
	{  640,  480 },
	{  800,  600 },
	{ 1024,  768 },
	{ 1152,  864 },
	{ 1280,  800 },
	{ 1280,  960 },
	{ 1280, 1024 },
	{ 1400, 1050 },
	{ 1600, 1200 },
	{ 1680, 1050 },
	{ 1920, 1200 }
};

static void FindResolutions()
{
	_resolutions.clear();

	for (int display = 0; display < SDL_GetNumVideoDisplays(); display++) {
		for (int i = 0; i < SDL_GetNumDisplayModes(display); i++) {
			SDL_DisplayMode mode;
			SDL_GetDisplayMode(display, i, &mode);

			if (mode.w < 640 || mode.h < 480) continue;
			if (std::ranges::find(_resolutions, Dimension(mode.w, mode.h)) != _resolutions.end()) continue;
			_resolutions.emplace_back(mode.w, mode.h);
		}
	}

	/* We have found no resolutions, show the default list */
	if (_resolutions.empty()) {
		_resolutions.assign(std::begin(default_resolutions), std::end(default_resolutions));
	}

	SortResolutions();
}

static void GetAvailableVideoMode(uint *w, uint *h)
{
	/* All modes available? */
	if (!_fullscreen || _resolutions.empty()) return;

	/* Is the wanted mode among the available modes? */
	if (std::ranges::find(_resolutions, Dimension(*w, *h)) != _resolutions.end()) return;

	/* Use the closest possible resolution */
	uint best = 0;
	uint delta = Delta(_resolutions[0].width, *w) * Delta(_resolutions[0].height, *h);
	for (uint i = 1; i != _resolutions.size(); ++i) {
		uint newdelta = Delta(_resolutions[i].width, *w) * Delta(_resolutions[i].height, *h);
		if (newdelta < delta) {
			best = i;
			delta = newdelta;
		}
	}
	*w = _resolutions[best].width;
	*h = _resolutions[best].height;
}

static uint FindStartupDisplay(uint startup_display)
{
	int num_displays = SDL_GetNumVideoDisplays();

	/* If the user indicated a valid monitor, use that. */
	if (IsInsideBS(startup_display, 0, num_displays)) return startup_display;

	/* Mouse position decides which display to use. */
	int mx, my;
	SDL_GetGlobalMouseState(&mx, &my);
	for (int display = 0; display < num_displays; ++display) {
		SDL_Rect r;
		if (SDL_GetDisplayBounds(display, &r) == 0 && IsInsideBS(mx, r.x, r.w) && IsInsideBS(my, r.y, r.h)) {
			Debug(driver, 1, "SDL2: Mouse is at ({}, {}), use display {} ({}, {}, {}, {})", mx, my, display, r.x, r.y, r.w, r.h);
			return display;
		}
	}

	return 0;
}

void VideoDriver_SDL_Base::ClientSizeChanged(int w, int h, bool force)
{
	/* Allocate backing store of the new size. */
	if (this->AllocateBackingStore(w, h, force)) {
		CopyPalette(this->local_palette, true);

		BlitterFactory::GetCurrentBlitter()->PostResize();

		GameSizeChanged();
	}
}

bool VideoDriver_SDL_Base::CreateMainWindow(uint w, uint h, uint flags)
{
	if (this->sdl_window != nullptr) return true;

	flags |= SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;

	if (_fullscreen) {
		flags |= SDL_WINDOW_FULLSCREEN;
	}

	int x = SDL_WINDOWPOS_UNDEFINED, y = SDL_WINDOWPOS_UNDEFINED;
	SDL_Rect r;
	if (SDL_GetDisplayBounds(this->startup_display, &r) == 0) {
		x = r.x + std::max(0, r.w - static_cast<int>(w)) / 2;
		y = r.y + std::max(0, r.h - static_cast<int>(h)) / 4; // decent desktops have taskbars at the bottom
	}

	std::string caption = VideoDriver::GetCaption();
	this->sdl_window = SDL_CreateWindow(
		caption.c_str(),
		x, y,
		w, h,
		flags);

	if (this->sdl_window == nullptr) {
		Debug(driver, 0, "SDL2: Couldn't allocate a window to draw on: {}", SDL_GetError());
		return false;
	}

	std::string icon_path = FioFindFullPath(BASESET_DIR, "openttd.32.bmp");
	if (!icon_path.empty()) {
		/* Give the application an icon */
		SDL_Surface *icon = SDL_LoadBMP(icon_path.c_str());
		if (icon != nullptr) {
			/* Get the colourkey, which will be magenta */
			uint32_t rgbmap = SDL_MapRGB(icon->format, 255, 0, 255);

			SDL_SetColorKey(icon, SDL_TRUE, rgbmap);
			SDL_SetWindowIcon(this->sdl_window, icon);
			SDL_FreeSurface(icon);
		}
	}

	return true;
}

bool VideoDriver_SDL_Base::CreateMainSurface(uint w, uint h, bool resize)
{
	GetAvailableVideoMode(&w, &h);
	Debug(driver, 1, "SDL2: using mode {}x{}", w, h);

	if (!this->CreateMainWindow(w, h)) return false;
	if (resize) SDL_SetWindowSize(this->sdl_window, w, h);
	this->ClientSizeChanged(w, h, true);

	/* When in full screen, we will always have the mouse cursor
	 * within the window, even though SDL does not give us the
	 * appropriate event to know this. */
	if (_fullscreen) _cursor.in_window = true;

	return true;
}

bool VideoDriver_SDL_Base::ClaimMousePointer()
{
	/* Emscripten never claims the pointer, so we do not need to change the cursor visibility. */
#ifndef __EMSCRIPTEN__
	SDL_ShowCursor(0);
#endif
	return true;
}

/**
 * This is called to indicate that an edit box has gained focus, text input mode should be enabled.
 */
void VideoDriver_SDL_Base::EditBoxGainedFocus()
{
	if (!this->edit_box_focused) {
		SDL_StartTextInput();
		this->edit_box_focused = true;
	}
}

/**
 * This is called to indicate that an edit box has lost focus, text input mode should be disabled.
 */
void VideoDriver_SDL_Base::EditBoxLostFocus()
{
	if (this->edit_box_focused) {
		SDL_StopTextInput();
		this->edit_box_focused = false;
	}
}

std::vector<int> VideoDriver_SDL_Base::GetListOfMonitorRefreshRates()
{
	std::vector<int> rates = {};
	for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
		SDL_DisplayMode mode = {};
		if (SDL_GetDisplayMode(i, 0, &mode) != 0) continue;
		if (mode.refresh_rate != 0) rates.push_back(mode.refresh_rate);
	}
	return rates;
}


struct SDLVkMapping {
	const SDL_Keycode vk_from;
	const uint8_t vk_count;
	const uint8_t map_to;
	const bool unprintable;

	constexpr SDLVkMapping(SDL_Keycode vk_first, SDL_Keycode vk_last, uint8_t map_first, [[maybe_unused]] uint8_t map_last, bool unprintable)
		: vk_from(vk_first), vk_count(vk_last - vk_first + 1), map_to(map_first), unprintable(unprintable)
	{
		assert((vk_last - vk_first) == (map_last - map_first));
	}
};

#define AS(x, z) {x, x, z, z, false}
#define AM(x, y, z, w) {x, y, z, w, false}
#define AS_UP(x, z) {x, x, z, z, true}
#define AM_UP(x, y, z, w) {x, y, z, w, true}

static constexpr SDLVkMapping _vk_mapping[] = {
	/* Pageup stuff + up/down */
	AS_UP(SDLK_PAGEUP,   WKC_PAGEUP),
	AS_UP(SDLK_PAGEDOWN, WKC_PAGEDOWN),
	AS_UP(SDLK_UP,     WKC_UP),
	AS_UP(SDLK_DOWN,   WKC_DOWN),
	AS_UP(SDLK_LEFT,   WKC_LEFT),
	AS_UP(SDLK_RIGHT,  WKC_RIGHT),

	AS_UP(SDLK_HOME,   WKC_HOME),
	AS_UP(SDLK_END,    WKC_END),

	AS_UP(SDLK_INSERT, WKC_INSERT),
	AS_UP(SDLK_DELETE, WKC_DELETE),

	/* Map letters & digits */
	AM(SDLK_a, SDLK_z, 'A', 'Z'),
	AM(SDLK_0, SDLK_9, '0', '9'),

	AS_UP(SDLK_ESCAPE,    WKC_ESC),
#ifdef __ANDROID__
	AS_UP(SDLK_AC_BACK,   WKC_ESC),
#endif
	AS_UP(SDLK_PAUSE,     WKC_PAUSE),
	AS_UP(SDLK_BACKSPACE, WKC_BACKSPACE),

	AS(SDLK_SPACE,     WKC_SPACE),
	AS(SDLK_RETURN,    WKC_RETURN),
	AS(SDLK_TAB,       WKC_TAB),

	/* Function keys */
	AM_UP(SDLK_F1, SDLK_F12, WKC_F1, WKC_F12),

	/* Numeric part. */
	AS(SDLK_KP_1,        '1'),
	AS(SDLK_KP_2,        '2'),
	AS(SDLK_KP_3,        '3'),
	AS(SDLK_KP_4,        '4'),
	AS(SDLK_KP_5,        '5'),
	AS(SDLK_KP_6,        '6'),
	AS(SDLK_KP_7,        '7'),
	AS(SDLK_KP_8,        '8'),
	AS(SDLK_KP_9,        '9'),
	AS(SDLK_KP_0,        '0'),
	AS(SDLK_KP_DIVIDE,   WKC_NUM_DIV),
	AS(SDLK_KP_MULTIPLY, WKC_NUM_MUL),
	AS(SDLK_KP_MINUS,    WKC_NUM_MINUS),
	AS(SDLK_KP_PLUS,     WKC_NUM_PLUS),
	AS(SDLK_KP_ENTER,    WKC_NUM_ENTER),
	AS(SDLK_KP_PERIOD,   WKC_NUM_DECIMAL),

	/* Other non-letter keys */
	AS(SDLK_SLASH,        WKC_SLASH),
	AS(SDLK_SEMICOLON,    WKC_SEMICOLON),
	AS(SDLK_EQUALS,       WKC_EQUALS),
	AS(SDLK_LEFTBRACKET,  WKC_L_BRACKET),
	AS(SDLK_BACKSLASH,    WKC_BACKSLASH),
	AS(SDLK_RIGHTBRACKET, WKC_R_BRACKET),

	AS(SDLK_QUOTE,   WKC_SINGLEQUOTE),
	AS(SDLK_COMMA,   WKC_COMMA),
	AS(SDLK_MINUS,   WKC_MINUS),
	AS(SDLK_PERIOD,  WKC_PERIOD)
};

static uint ConvertSdlKeyIntoMy(SDL_Keysym *sym, char32_t *character)
{
	uint key = 0;
	bool unprintable = false;

	for (const auto &map : _vk_mapping) {
		if (IsInsideBS(sym->sym, map.vk_from, map.vk_count)) {
			key = sym->sym - map.vk_from + map.map_to;
			unprintable = map.unprintable;
			break;
		}
	}

	/* check scancode for BACKQUOTE key, because we want the key left of "1", not anything else (on non-US keyboards) */
	if (sym->scancode == SDL_SCANCODE_GRAVE) key = WKC_BACKQUOTE;

	/* META are the command keys on mac */
	if (sym->mod & KMOD_GUI)   key |= WKC_META;
	if (sym->mod & KMOD_SHIFT) key |= WKC_SHIFT;
	if (sym->mod & KMOD_CTRL)  key |= WKC_CTRL;
	if (sym->mod & KMOD_ALT)   key |= WKC_ALT;

	/* The mod keys have no character. Prevent '?' */
	if (sym->mod & KMOD_GUI ||
		sym->mod & KMOD_CTRL ||
		sym->mod & KMOD_ALT ||
		unprintable) {
		*character = WKC_NONE;
	} else {
		*character = sym->sym;
	}

	return key;
}

/**
 * Like ConvertSdlKeyIntoMy(), but takes an SDL_Keycode as input
 * instead of an SDL_Keysym.
 */
static uint ConvertSdlKeycodeIntoMy(SDL_Keycode kc)
{
	uint key = 0;

	for (const auto &map : _vk_mapping) {
		if (IsInsideBS(kc, map.vk_from, map.vk_count)) {
			key = kc - map.vk_from + map.map_to;
			break;
		}
	}

	/* check scancode for BACKQUOTE key, because we want the key left
	 * of "1", not anything else (on non-US keyboards) */
	SDL_Scancode sc = SDL_GetScancodeFromKey(kc);
	if (sc == SDL_SCANCODE_GRAVE) key = WKC_BACKQUOTE;

	return key;
}

#if defined(__ANDROID__)
/**
 * Android touch input is translated into the mouse events the rest of the game
 * already understands. With no physical mouse:
 *  - one finger taps: left click;
 *  - two fingers move: right-button drag, scrolling the map;
 *  - two fingers pinch: zoom.
 * Single-finger dragging and long-press/right-click emulation are deliberately
 * absent. When a physical mouse is connected, SDL's original mouse handling is
 * used unchanged and SDL touch-to-mouse synthesis is enabled again.
 */
namespace {

constexpr float TOUCH_DRAG_THRESHOLD = 12.0f; ///< Base movement in pixels at 160 dpi before a gesture starts.
constexpr float TOUCH_PINCH_STEP = 60.0f;     ///< Base pinch distance change in pixels at 160 dpi per zoom step.
constexpr Uint32 TOUCH_TAP_MAX_MS = 700;       ///< A longer hold on the map is not a tap click.
constexpr int TOUCH_MAX_FINGERS = 10;          ///< Maximum number of simultaneous contacts to track.

/** A finger that is currently on the screen. */
struct TouchFinger {
	SDL_FingerID id;
	float x; ///< Position in window coordinates.
	float y;
};

/** State of the gesture that is currently being performed. */
struct TouchGesture {
	TouchFinger fingers[TOUCH_MAX_FINGERS];
	int count = 0;

	float tap_x = 0;  ///< Position of the first finger, used for a tap click.
	float tap_y = 0;
	Uint32 tap_started = 0;
	float last_x = 0; ///< Last two-finger centroid while panning.
	float last_y = 0;

	bool button_down = false; ///< A synthetic mouse button is held.
	uint8_t button = SDL_BUTTON_LEFT; ///< The synthetic button that is held.
	bool start_on_viewport = false; ///< The first finger landed in a map viewport.
	bool multi_on_viewport = false; ///< Both fingers started a navigation gesture over a viewport.
	bool multi = false;       ///< A second finger joined; no tap may be generated.
	bool tap_cancelled = false; ///< The first finger moved too far for a tap.
	bool multi_pan = false;   ///< The two-finger gesture started panning.
	bool pinching = false;    ///< Pinch is the dominant gesture for this movement.
	float multi_x = 0;        ///< Centroid when panning started.
	float multi_y = 0;
	float pinch_start_distance = 0;
	float pinch_distance = 0;
	float pinch_remainder = 0;
	float dpi_scale = 1.0f;
};

TouchGesture _touch;
bool _android_mouse_mode = false;
Uint32 _android_mouse_ignore_before = 0;
std::atomic<int> _android_mouse_mode_pending{-1};

bool IsTouchOnViewport(float x, float y)
{
	const Window *w = FindWindowFromPt(static_cast<int>(x), static_cast<int>(y));
	return w != nullptr && IsPtInWindowViewport(w, static_cast<int>(x), static_cast<int>(y)) != nullptr;
}

float GetTouchDpiScale(SDL_Window *window)
{
	int display = SDL_GetWindowDisplayIndex(window);
	float hdpi = 0.0f;
	float vdpi = 0.0f;
	if (display >= 0 && SDL_GetDisplayDPI(display, nullptr, &hdpi, &vdpi) == 0) {
		const float dpi = std::max(hdpi, vdpi);
		if (dpi > 0.0f) return std::clamp(dpi / 160.0f, 1.0f, 3.0f);
	}
	return 1.0f;
}

} // namespace

/** Called from the platform JNI entry point; applied on the SDL thread. */
void AndroidSetMouseConnected(bool connected)
{
	_android_mouse_mode_pending.store(connected ? 1 : 0, std::memory_order_relaxed);
}

namespace {

void PushMouseMotion(float x, float y)
{
	SDL_Event ev{};
	ev.type = SDL_MOUSEMOTION;
	ev.motion.which = SDL_TOUCH_MOUSEID;
	ev.motion.x = static_cast<Sint32>(x);
	ev.motion.y = static_cast<Sint32>(y);
	SDL_PushEvent(&ev);
}

void PushMouseButton(float x, float y, uint8_t button, bool down)
{
	SDL_Event ev{};
	ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
	ev.button.which = SDL_TOUCH_MOUSEID;
	ev.button.button = button;
	ev.button.state = down ? SDL_PRESSED : SDL_RELEASED;
	ev.button.clicks = 1;
	ev.button.x = static_cast<Sint32>(x);
	ev.button.y = static_cast<Sint32>(y);
	SDL_PushEvent(&ev);
}

void PushMouseWheel(float x, float y, float steps)
{
	/* SDL2 has no wheel mouse coordinates, so move the pointer first to
	 * make the viewport zoom around the centre of the pinch gesture. */
	PushMouseMotion(x, y);

	SDL_Event ev{};
	ev.type = SDL_MOUSEWHEEL;
	ev.wheel.which = SDL_TOUCH_MOUSEID;
	ev.wheel.y = static_cast<Sint32>(steps);
#if SDL_VERSION_ATLEAST(2, 18, 0)
	ev.wheel.preciseY = steps;
#endif
	SDL_PushEvent(&ev);
}

void PushMouseClick(float x, float y, uint8_t button)
{
	PushMouseMotion(x, y);
	PushMouseButton(x, y, button, true);
	PushMouseButton(x, y, button, false);
}

void BeginWidgetDrag()
{
	if (_touch.button_down || _touch.start_on_viewport || _touch.multi) return;

	PushMouseMotion(_touch.tap_x, _touch.tap_y);
	PushMouseButton(_touch.tap_x, _touch.tap_y, SDL_BUTTON_LEFT, true);
	_touch.button_down = true;
	_touch.button = SDL_BUTTON_LEFT;
}

void ReleaseTouchButton()
{
	if (!_touch.button_down) return;

	PushMouseButton(_touch.last_x, _touch.last_y, _touch.button, false);
	_touch.button_down = false;
}

void CancelTouchGesture()
{
	ReleaseTouchButton();
	_touch = TouchGesture{};
}

void FinishTouchGesture()
{
	/* A widget already received its press and gets a matching release. Map
	 * taps are synthesized only when the last finger goes up. */
	const bool synthesize_click = !_touch.button_down && !_touch.multi && !_touch.tap_cancelled &&
			(!_touch.start_on_viewport ||
					!SDL_TICKS_PASSED(SDL_GetTicks(), _touch.tap_started + TOUCH_TAP_MAX_MS));
	ReleaseTouchButton();

	if (_touch.count == 0 && synthesize_click) {
		PushMouseClick(_touch.tap_x, _touch.tap_y, SDL_BUTTON_LEFT);
	}

	_touch = TouchGesture{};
}

void HandleTouchEvent(SDL_Window *window, const SDL_Event &ev)
{
	int width = 0;
	int height = 0;
	SDL_GetWindowSize(window, &width, &height);
	if (width <= 0 || height <= 0) return;

	const float scale_x = static_cast<float>(width);
	const float scale_y = static_cast<float>(height);

	switch (ev.type) {
		case SDL_FINGERDOWN: {
			if (_touch.count >= TOUCH_MAX_FINGERS) break;

			const float x = ev.tfinger.x * scale_x;
			const float y = ev.tfinger.y * scale_y;
			if (_touch.count == 0) {
				_touch = TouchGesture{};
				_touch.tap_x = x;
				_touch.tap_y = y;
				_touch.tap_started = SDL_GetTicks();
				_touch.last_x = x;
				_touch.last_y = y;
				_touch.dpi_scale = GetTouchDpiScale(window);
				_touch.start_on_viewport = IsTouchOnViewport(x, y);
			}

			_touch.fingers[_touch.count].id = ev.tfinger.fingerId;
			_touch.fingers[_touch.count].x = x;
			_touch.fingers[_touch.count].y = y;
			++_touch.count;

			if (_touch.count == 1) {
				/* Widgets need the press immediately for hold-to-repeat. */
				BeginWidgetDrag();
			} else if (_touch.count == 2) {
				/* Do not carry a widget drag into a two-finger map gesture. */
				ReleaseTouchButton();
				_touch.multi = true;
				const float cx = (_touch.fingers[0].x + _touch.fingers[1].x) / 2;
				const float cy = (_touch.fingers[0].y + _touch.fingers[1].y) / 2;
				_touch.multi_on_viewport = IsTouchOnViewport(cx, cy);
				_touch.multi_x = cx;
				_touch.multi_y = cy;
				_touch.last_x = cx;
				_touch.last_y = cy;
				_touch.pinch_start_distance = std::hypot(_touch.fingers[1].x - _touch.fingers[0].x, _touch.fingers[1].y - _touch.fingers[0].y);
				_touch.pinch_distance = _touch.pinch_start_distance;
				_touch.pinch_remainder = 0;
			} else {
				/* Three or more contacts cancel navigation until all fingers
				 * are lifted; none of them may become a synthetic tap. */
				ReleaseTouchButton();
				_touch.multi = true;
				_touch.multi_on_viewport = false;
				_touch.multi_pan = false;
				_touch.pinching = false;
				_touch.pinch_remainder = 0;
			}
			break;
		}

		case SDL_FINGERMOTION: {
			int index = -1;
			for (int i = 0; i < _touch.count; i++) {
				if (_touch.fingers[i].id == ev.tfinger.fingerId) {
					index = i;
					break;
				}
			}
			if (index < 0) break;

			_touch.fingers[index].x = ev.tfinger.x * scale_x;
			_touch.fingers[index].y = ev.tfinger.y * scale_y;

			const float drag_threshold = TOUCH_DRAG_THRESHOLD * _touch.dpi_scale;
			if (_touch.count == 1) {
				const float x = _touch.fingers[0].x;
				const float y = _touch.fingers[0].y;
				const float dx = x - _touch.tap_x;
				const float dy = y - _touch.tap_y;
				if (dx * dx + dy * dy >= drag_threshold * drag_threshold) {
					_touch.tap_cancelled = true;

					/* Widget presses start on finger-down; map dragging is
					 * intentionally unavailable for a single finger. */
					if (_touch.button_down) PushMouseMotion(x, y);
				}
				_touch.last_x = x;
				_touch.last_y = y;
			} else if (_touch.count >= 2) {
				const TouchFinger &a = _touch.fingers[0];
				const TouchFinger &b = _touch.fingers[1];
				const float cx = (a.x + b.x) / 2;
				const float cy = (a.y + b.y) / 2;
				const bool over_viewport = IsTouchOnViewport(cx, cy);

				/* Cancel any ongoing navigation when the gesture moves off
				 * the map, so UI taps are not dragged by stale pans. */
				if (_touch.multi_pan && !over_viewport) {
					ReleaseTouchButton();
					_touch.multi_pan = false;
					_touch.pinching = false;
					_touch.pinch_remainder = 0;
				}
				_touch.multi_on_viewport = over_viewport;

				if (_touch.multi_on_viewport) {
					const float pan_distance = std::hypot(cx - _touch.multi_x, cy - _touch.multi_y);
					const float distance = std::hypot(b.x - a.x, b.y - a.y);
					const float pinch_distance = std::abs(distance - _touch.pinch_start_distance);

					/* Choose one dominant gesture. Otherwise a right-button pan
					 * and wheel zoom compete in the same OpenTTD event dispatch. */
					if (!_touch.multi_pan && !_touch.pinching) {
						const float pinch_threshold = drag_threshold * 2.0f;
						if (pinch_distance >= pinch_threshold && pinch_distance > pan_distance) {
							_touch.pinching = true;
							_touch.pinch_distance = distance;
							_touch.pinch_remainder = 0;
						} else if (pan_distance >= drag_threshold && pan_distance >= pinch_distance * 0.75f) {
							_touch.multi_pan = true;
							_touch.button = SDL_BUTTON_RIGHT;
							PushMouseMotion(cx, cy);
							PushMouseButton(cx, cy, _touch.button, true);
							_touch.button_down = true;
						}
					}

					if (_touch.multi_pan) {
						PushMouseMotion(cx, cy);
					} else if (_touch.pinching) {
						const float pinch_step = TOUCH_PINCH_STEP * _touch.dpi_scale;
						_touch.pinch_remainder += distance - _touch.pinch_distance;
						_touch.pinch_distance = distance;
						while (_touch.pinch_remainder >= pinch_step) {
							PushMouseWheel(cx, cy, 1.0f);
							_touch.pinch_remainder -= pinch_step;
						}
						while (_touch.pinch_remainder <= -pinch_step) {
							PushMouseWheel(cx, cy, -1.0f);
							_touch.pinch_remainder += pinch_step;
						}
					}
				}
				_touch.multi_x = cx;
				_touch.multi_y = cy;
				_touch.last_x = cx;
				_touch.last_y = cy;
			}
			break;
		}

		case SDL_FINGERUP: {
			int index = -1;
			for (int i = 0; i < _touch.count; i++) {
				if (_touch.fingers[i].id == ev.tfinger.fingerId) {
					index = i;
					break;
				}
			}
			if (index < 0) break;

			for (int i = index; i + 1 < _touch.count; i++) {
				_touch.fingers[i] = _touch.fingers[i + 1];
			}
			--_touch.count;

			if (_touch.count == 0) {
				FinishTouchGesture();
			} else if (_touch.count == 1) {
				/* Keep multi set until the remaining finger is lifted, so it
				 * cannot be reinterpreted as a new single-finger tap. */
				ReleaseTouchButton();
				_touch.multi_pan = false;
				_touch.pinching = false;
				_touch.pinch_remainder = 0;
			}
			break;
		}

		default: break;
	}
}

void SetAndroidMouseMode(bool enabled)
{
	if (_android_mouse_mode == enabled) return;

	/* Discard stale motion/button events from the previous input mode first,
	 * then queue balanced releases for buttons already visible to OpenTTD. */
	SDL_FlushEvents(SDL_MOUSEMOTION, SDL_MOUSEBUTTONUP);
	SDL_FlushEvent(SDL_MOUSEWHEEL);
	const uint8_t touch_button = _touch.button_down ? _touch.button : 0;
	CancelTouchGesture();
	const int x = _cursor.pos.x;
	const int y = _cursor.pos.y;
	if (_left_button_down && touch_button != SDL_BUTTON_LEFT) PushMouseButton(x, y, SDL_BUTTON_LEFT, false);
	if (_right_button_down && touch_button != SDL_BUTTON_RIGHT) PushMouseButton(x, y, SDL_BUTTON_RIGHT, false);

	_android_mouse_mode = enabled;
	_android_mouse_ignore_before = enabled ? 0 : SDL_GetTicks() + 250;
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, enabled ? "1" : "0");
	Debug(driver, 1, "SDL2: Android physical mouse {}", enabled ? "connected" : "disconnected");
}

void PollAndroidMouseMode()
{
	const int pending = _android_mouse_mode_pending.exchange(-1, std::memory_order_relaxed);
	if (pending >= 0) SetAndroidMouseMode(pending != 0);
}

bool HandlePhysicalMouseMode(const SDL_Event &ev)
{
	if (_android_mouse_mode || ev.motion.which == SDL_TOUCH_MOUSEID) return false;

	/* A release alone cannot establish that a physical mouse is in use. */
	if (ev.type == SDL_MOUSEBUTTONUP) return true;

	/* SDL timestamps events when they are queued. Ignore the tail of a
	 * disconnected device's queue briefly, but keep auto-detection for
	 * mice that Android's device scan does not report. */
	if (_android_mouse_ignore_before != 0 &&
			!SDL_TICKS_PASSED(ev.motion.timestamp, _android_mouse_ignore_before - 1)) {
		return true;
	}
	_android_mouse_ignore_before = 0;

	SetAndroidMouseMode(true);
	return false;
}

} // namespace
#endif /* __ANDROID__ */

bool VideoDriver_SDL_Base::PollEvent()
{
#if defined(__ANDROID__)
	PollAndroidMouseMode();
#endif

	SDL_Event ev;

	if (!SDL_PollEvent(&ev)) return false;

#if defined(__ANDROID__)
	if (ev.type == SDL_APP_WILLENTERBACKGROUND || ev.type == SDL_WINDOWEVENT_FOCUS_LOST ||
			ev.type == SDL_WINDOWEVENT_HIDDEN) {
		CancelTouchGesture();
	}

	/* In touch mode, translate fingers ourselves. With a physical mouse,
	 * leave finger events and SDL's original mouse synthesis untouched. */
	if (!_android_mouse_mode &&
			(ev.type == SDL_FINGERDOWN || ev.type == SDL_FINGERMOTION || ev.type == SDL_FINGERUP)) {
		HandleTouchEvent(this->sdl_window, ev);
		return true;
	}

	if ((ev.type == SDL_MOUSEMOTION || ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP ||
			ev.type == SDL_MOUSEWHEEL) && HandlePhysicalMouseMode(ev)) {
		return true;
	}
#endif

	switch (ev.type) {
		case SDL_MOUSEMOTION: {
			int32_t x = ev.motion.x;
			int32_t y = ev.motion.y;

			if (_cursor.fix_at) {
				/* Get all queued mouse events now in case we have to warp the cursor. In the
				 * end, we only care about the current mouse position and not bygone events. */
				while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEMOTION)) {
					x = ev.motion.x;
					y = ev.motion.y;
				}
			}

			if (_cursor.UpdateCursorPosition(x, y)) {
				SDL_WarpMouseInWindow(this->sdl_window, _cursor.pos.x, _cursor.pos.y);
			}
			HandleMouseEvents();
			break;
		}

		case SDL_MOUSEWHEEL: {
			if (ev.wheel.y > 0) {
				_cursor.wheel--;
			} else if (ev.wheel.y < 0) {
				_cursor.wheel++;
			}

			/* Handle 2D scrolling. */
			const float SCROLL_BUILTIN_MULTIPLIER = 14.0f;
#if SDL_VERSION_ATLEAST(2, 18, 0)
			_cursor.v_wheel -= ev.wheel.preciseY * SCROLL_BUILTIN_MULTIPLIER * _settings_client.gui.scrollwheel_multiplier;
			_cursor.h_wheel += ev.wheel.preciseX * SCROLL_BUILTIN_MULTIPLIER * _settings_client.gui.scrollwheel_multiplier;
#else
			_cursor.v_wheel -= static_cast<float>(ev.wheel.y * SCROLL_BUILTIN_MULTIPLIER * _settings_client.gui.scrollwheel_multiplier);
			_cursor.h_wheel += static_cast<float>(ev.wheel.x * SCROLL_BUILTIN_MULTIPLIER * _settings_client.gui.scrollwheel_multiplier);
#endif
			_cursor.wheel_moved = true;
			break;
		}

		case SDL_MOUSEBUTTONDOWN:
			if (_rightclick_emulate && SDL_GetModState() & KMOD_CTRL) {
				ev.button.button = SDL_BUTTON_RIGHT;
			}

			switch (ev.button.button) {
				case SDL_BUTTON_LEFT:
					_left_button_down = true;
					break;

				case SDL_BUTTON_RIGHT:
					_right_button_down = true;
					_right_button_clicked = true;
					break;

				default: break;
			}
			HandleMouseEvents();
			break;

		case SDL_MOUSEBUTTONUP:
			if (_rightclick_emulate) {
				_right_button_down = false;
				_left_button_down = false;
				_left_button_clicked = false;
			} else if (ev.button.button == SDL_BUTTON_LEFT) {
				_left_button_down = false;
				_left_button_clicked = false;
			} else if (ev.button.button == SDL_BUTTON_RIGHT) {
				_right_button_down = false;
			}
			HandleMouseEvents();
			break;

		case SDL_QUIT:
			HandleExitGameRequest();
			break;

		case SDL_KEYDOWN: // Toggle full-screen on ALT + ENTER/F
			if ((ev.key.keysym.mod & (KMOD_ALT | KMOD_GUI)) &&
					(ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_f)) {
				if (ev.key.repeat == 0) ToggleFullScreen(!_fullscreen);
			} else {
				char32_t character;

				uint keycode = ConvertSdlKeyIntoMy(&ev.key.keysym, &character);
				/* Only handle non-text keys here. Text is handled in
				 * SDL_TEXTINPUT below. */
				if (!this->edit_box_focused ||
					keycode == WKC_DELETE ||
					keycode == WKC_NUM_ENTER ||
					keycode == WKC_LEFT ||
					keycode == WKC_RIGHT ||
					keycode == WKC_UP ||
					keycode == WKC_DOWN ||
					keycode == WKC_HOME ||
					keycode == WKC_END ||
					keycode & WKC_META ||
					keycode & WKC_CTRL ||
					keycode & WKC_ALT ||
					(keycode >= WKC_F1 && keycode <= WKC_F12) ||
					!IsValidChar(character, CS_ALPHANUMERAL)) {
					HandleKeypress(keycode, character);
				}
			}
			break;

		case SDL_TEXTINPUT: {
			if (!this->edit_box_focused) break;
			SDL_Keycode kc = SDL_GetKeyFromName(ev.text.text);
			uint keycode = ConvertSdlKeycodeIntoMy(kc);

			if (keycode == WKC_BACKQUOTE && FocusedWindowIsConsole()) {
				auto [len, c] = DecodeUtf8(ev.text.text);
				if (len > 0) HandleKeypress(keycode, c);
			} else {
				HandleTextInput(ev.text.text);
			}
			break;
		}
		case SDL_WINDOWEVENT: {
			if (ev.window.event == SDL_WINDOWEVENT_EXPOSED) {
				/* Force a redraw of the entire screen. */
				this->MakeDirty(0, 0, _screen.width, _screen.height);
			} else if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
#if defined(__ANDROID__)
				CancelTouchGesture();
#endif
				int w = std::max(ev.window.data1, 64);
				int h = std::max(ev.window.data2, 64);
				CreateMainSurface(w, h, w != ev.window.data1 || h != ev.window.data2);
			} else if (ev.window.event == SDL_WINDOWEVENT_ENTER) {
				/* mouse entered the window, enable cursor */
				_cursor.in_window = true;
				/* Ensure pointer lock will not occur. */
				SDL_SetRelativeMouseMode(SDL_FALSE);
			} else if (ev.window.event == SDL_WINDOWEVENT_LEAVE) {
				/* mouse left the window, undraw cursor */
				UndrawMouseCursor();
				_cursor.in_window = false;
			}
			break;
		}
	}

	return true;
}

static std::optional<std::string_view> InitializeSDL()
{
	/* Check if the video-driver is already initialized. */
	if (SDL_WasInit(SDL_INIT_VIDEO) != 0) return std::nullopt;

#ifdef SDL_HINT_APP_NAME
	SDL_SetHint(SDL_HINT_APP_NAME, "OpenTTD");
#endif
#if defined(__ANDROID__)
	/* Start in finger-gesture mode unless MainActivity reports a connected
	 * physical mouse. SDL synthesis is enabled by SetAndroidMouseMode(). */
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif

	if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) return SDL_GetError();
	return std::nullopt;
}

std::optional<std::string_view> VideoDriver_SDL_Base::Initialize()
{
	this->UpdateAutoResolution();

	auto error = InitializeSDL();
	if (error) return error;

	FindResolutions();
	Debug(driver, 2, "Resolution for display: {}x{}", _cur_resolution.width, _cur_resolution.height);

	return std::nullopt;
}

std::optional<std::string_view> VideoDriver_SDL_Base::Start(const StringList &param)
{
	if (BlitterFactory::GetCurrentBlitter()->GetScreenDepth() == 0) return "Only real blitters supported";

	auto error = this->Initialize();
	if (error) return error;

#ifdef SDL_HINT_MOUSE_AUTO_CAPTURE
	if (GetDriverParamBool(param, "no_mouse_capture")) {
		/* By default SDL captures the mouse, while a button is pressed.
		 * This is annoying during debugging, when OpenTTD is suspended while the button was pressed.
		 */
		if (!SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "0")) return SDL_GetError();
	}
#endif

	this->startup_display = FindStartupDisplay(GetDriverParamInt(param, "display", -1));

	if (!CreateMainSurface(_cur_resolution.width, _cur_resolution.height, false)) {
		return SDL_GetError();
	}

	const char *dname = SDL_GetCurrentVideoDriver();
	Debug(driver, 1, "SDL2: using driver '{}'", dname);

	this->driver_info = this->GetName();
	this->driver_info += " (";
	this->driver_info += dname;
	this->driver_info += ")";

	MarkWholeScreenDirty();

	SDL_StopTextInput();
	this->edit_box_focused = false;

#ifdef __EMSCRIPTEN__
	this->is_game_threaded = false;
#else
	this->is_game_threaded = !GetDriverParamBool(param, "no_threads") && !GetDriverParamBool(param, "no_thread");
#endif

	return std::nullopt;
}

void VideoDriver_SDL_Base::Stop()
{
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	if (SDL_WasInit(SDL_INIT_EVERYTHING) == 0) {
		SDL_Quit(); // If there's nothing left, quit SDL
	}
}

void VideoDriver_SDL_Base::InputLoop()
{
	uint32_t mod = SDL_GetModState();
	const Uint8 *keys = SDL_GetKeyboardState(nullptr);

	bool old_ctrl_pressed = _ctrl_pressed;

	_ctrl_pressed  = !!(mod & KMOD_CTRL);
	_shift_pressed = !!(mod & KMOD_SHIFT);

	/* Speedup when pressing tab, except when using ALT+TAB
	 * to switch to another application. */
	this->fast_forward_key_pressed = keys[SDL_SCANCODE_TAB] && (mod & KMOD_ALT) == 0;

	/* Determine which directional keys are down. */
	_dirkeys =
		(keys[SDL_SCANCODE_LEFT]  ? 1 : 0) |
		(keys[SDL_SCANCODE_UP]    ? 2 : 0) |
		(keys[SDL_SCANCODE_RIGHT] ? 4 : 0) |
		(keys[SDL_SCANCODE_DOWN]  ? 8 : 0);

	if (old_ctrl_pressed != _ctrl_pressed) HandleCtrlChanged();
}

void VideoDriver_SDL_Base::LoopOnce()
{
	if (_exit_game) {
#ifdef __EMSCRIPTEN__
		/* Emscripten is event-driven, and as such the main loop is inside
		 * the browser. So if _exit_game goes true, the main loop ends (the
		 * cancel call), but we still have to call the cleanup that is
		 * normally done at the end of the main loop for non-Emscripten.
		 * After that, Emscripten just halts, and the HTML shows a nice
		 * "bye, see you next time" message. */
		extern void PostMainLoop();
		PostMainLoop();

		emscripten_cancel_main_loop();
		emscripten_exit_pointerlock();
		/* In effect, the game ends here. As emscripten_set_main_loop() caused
		 * the stack to be unwound, the code after MainLoop() in
		 * openttd_main() is never executed. */
		if (_game_mode == GM_BOOTSTRAP) {
			EM_ASM(if (window["openttd_bootstrap_reload"]) openttd_bootstrap_reload());
		} else {
			EM_ASM(if (window["openttd_exit"]) openttd_exit());
		}
#endif
		return;
	}

	this->Tick();

/* Emscripten is running an event-based mainloop; there is already some
 * downtime between each iteration, so no need to sleep. */
#ifndef __EMSCRIPTEN__
	this->SleepTillNextTick();
#endif
}

void VideoDriver_SDL_Base::MainLoop()
{
#ifdef __EMSCRIPTEN__
	/* Run the main loop event-driven, based on RequestAnimationFrame. */
	emscripten_set_main_loop_arg(&this->EmscriptenLoop, this, 0, 1);
#else
	this->StartGameThread();

	while (!_exit_game) {
		LoopOnce();
	}

	this->StopGameThread();
#endif
}

bool VideoDriver_SDL_Base::ChangeResolution(int w, int h)
{
	return CreateMainSurface(w, h, true);
}

bool VideoDriver_SDL_Base::ToggleFullscreen(bool fullscreen)
{
	/* Remember current window size */
	int w, h;
	SDL_GetWindowSize(this->sdl_window, &w, &h);

	if (fullscreen) {
		/* Find fullscreen window size */
		SDL_DisplayMode dm;
		if (SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(this->sdl_window), &dm) < 0) {
			Debug(driver, 0, "SDL_GetCurrentDisplayMode() failed: {}", SDL_GetError());
		} else {
			SDL_SetWindowSize(this->sdl_window, dm.w, dm.h);
		}
	}

	Debug(driver, 1, "SDL2: Setting {}", fullscreen ? "fullscreen" : "windowed");
	int ret = SDL_SetWindowFullscreen(this->sdl_window, fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
	if (ret == 0) {
		/* Switching resolution succeeded, set fullscreen value of window. */
		_fullscreen = fullscreen;
		if (!fullscreen) SDL_SetWindowSize(this->sdl_window, w, h);
	} else {
		Debug(driver, 0, "SDL_SetWindowFullscreen() failed: {}", SDL_GetError());
	}

	InvalidateWindowClassesData(WC_GAME_OPTIONS, 3);
	return ret == 0;
}

bool VideoDriver_SDL_Base::AfterBlitterChange()
{
	assert(BlitterFactory::GetCurrentBlitter()->GetScreenDepth() != 0);
	int w, h;
	SDL_GetWindowSize(this->sdl_window, &w, &h);
	return CreateMainSurface(w, h, false);
}

Dimension VideoDriver_SDL_Base::GetScreenSize() const
{
	SDL_DisplayMode mode;
	if (SDL_GetCurrentDisplayMode(this->startup_display, &mode) != 0) return VideoDriver::GetScreenSize();

	return { static_cast<uint>(mode.w), static_cast<uint>(mode.h) };
}

bool VideoDriver_SDL_Base::LockVideoBuffer()
{
	if (this->buffer_locked) return false;
	this->buffer_locked = true;

	_screen.dst_ptr = this->GetVideoPointer();
	assert(_screen.dst_ptr != nullptr);

	return true;
}

void VideoDriver_SDL_Base::UnlockVideoBuffer()
{
	if (_screen.dst_ptr != nullptr) {
		/* Hand video buffer back to the drawing backend. */
		this->ReleaseVideoPointer();
		_screen.dst_ptr = nullptr;
	}

	this->buffer_locked = false;
}
