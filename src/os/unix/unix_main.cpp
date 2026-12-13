/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file unix_main.cpp Main entry for Unix. */

#include "../../stdafx.h"
#include "../../openttd.h"
#include "../../crashlog.h"
#include "../../core/random_func.hpp"
#include "../../settings_func.h"
#include "../../string_func.h"

#include <time.h>
#include <signal.h>

#if defined(__ANDROID__)
#include <SDL.h>
#include <SDL_main.h>
#include <SDL_system.h>
#include <android/log.h>
#include <jni.h>
#include <cstdlib>
#endif

#include "../../safeguards.h"

#if defined(__ANDROID__)
extern "C" SDLMAIN_DECLSPEC int SDLCALL SDL_main(int argc, char *argv[]);

extern std::string _config_file;

#if defined(WITH_SDL2)
void AndroidSetMouseConnected(bool connected);
#endif

/** Called from MainActivity.onPause(); upstream normally saves only on exit. */
extern "C" JNIEXPORT void JNICALL Java_org_openttd_android_MainActivity_nativeSaveConfig(JNIEnv *, jclass)
{
	if (_config_file.empty()) return; // Not initialised yet; nothing to save.
	SaveToConfig();
}

#if defined(WITH_SDL2)
/** Called from MainActivity when the set of physical mouse devices changes. */
extern "C" JNIEXPORT void JNICALL Java_org_openttd_android_MainActivity_nativeSetMouseConnected(JNIEnv *, jclass, jboolean connected)
{
	AndroidSetMouseConnected(connected == JNI_TRUE);
}
#endif
#endif

int CDECL main(int argc, char *argv[])
{
#if defined(__ANDROID__)
	const char *android_home = SDL_AndroidGetInternalStoragePath();
	if (android_home != nullptr) {
		setenv("HOME", android_home, 1);
		__android_log_print(ANDROID_LOG_INFO, "OpenTTD", "SDL_main: HOME=%s", android_home);
	} else {
		__android_log_write(ANDROID_LOG_ERROR, "OpenTTD", "SDL_main: failed to get Android internal storage path");
	}
	__android_log_print(ANDROID_LOG_INFO, "OpenTTD", "SDL_main: argc=%d", argc);
#endif

	/* Make sure our arguments contain only valid UTF-8 characters. */
	std::vector<std::string_view> params;
	for (int i = 0; i < argc; ++i) {
		StrMakeValidInPlace(argv[i]);
		params.emplace_back(argv[i]);
	}

	CrashLog::InitialiseCrashLog();

	SetRandomSeed(time(nullptr));

	signal(SIGPIPE, SIG_IGN);

	return openttd_main(params);
}
