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
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <jni.h>
#include <cstdlib>
#endif

#include "../../safeguards.h"

#if defined(__ANDROID__)
extern "C" SDLMAIN_DECLSPEC int SDLCALL SDL_main(int argc, char *argv[]);

extern std::string _config_file;

/**
 * Called from MainActivity.onPause().
 *
 * OpenTTD only writes openttd.cfg when it shuts down cleanly, but Android stops
 * or kills the activity without giving the game that chance, so settings made
 * during a session were lost. At this point SDL has already paused the game
 * thread, so the configuration can be written directly.
 */
extern "C" JNIEXPORT void JNICALL Java_org_openttd_android_MainActivity_nativeSaveConfig(JNIEnv *, jclass)
{
	if (_config_file.empty()) return; // Not initialised yet; nothing to save.
	SaveToConfig();
}
#endif

int CDECL main(int argc, char *argv[])
{
#if defined(__ANDROID__)
	const char *android_home = SDL_GetAndroidInternalStoragePath();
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
