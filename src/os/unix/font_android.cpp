/*
 * This file is part of OpenTTD.
 * OpenTTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenTTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenTTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/** @file font_android.cpp Locate a usable system font without Fontconfig. */

#include "../../stdafx.h"

#include "../../debug.h"
#include "../../fontcache.h"
#include "../../strings_func.h"
#include "font_unix.h"

#include <algorithm>
#include <dirent.h>
#include <string>
#include <vector>

#include "../../safeguards.h"

namespace {
static constexpr const char *FONT_DIRECTORIES[] = {
	"/system/fonts",
	"/product/fonts",
	"/system/product/fonts",
};

bool HasFontExtension(const std::string &name)
{
	auto dot = name.find_last_of('.');
	if (dot == std::string::npos) return false;
	std::string ext = name.substr(dot + 1);
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return ext == "ttf" || ext == "ttc" || ext == "otf";
}

int FontPriority(const std::string &name)
{
	std::string lower = name;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

	/* CJK collections are the most likely to contain Chinese glyphs. */
	if (lower.find("cjk") != std::string::npos) return 0;
	if (lower.find("droidsansfallback") != std::string::npos) return 1;
	if (lower.find("notosanssc") != std::string::npos) return 2;
	if (lower.find("notoserifsc") != std::string::npos) return 3;
	if (lower.find("fallback") != std::string::npos) return 4;
	return 10;
}
}

/**
 * Search Android's read-only font directories for a face covering all missing glyphs.
 * FreeType can open TTC collections; index 0 is sufficient for the common CJK fonts.
 */
bool AndroidFindFallbackFont(const std::string &language_isocode, MissingGlyphSearcher *callback)
{
	std::vector<std::string> fonts;

	for (const char *directory : FONT_DIRECTORIES) {
		DIR *dir = opendir(directory);
		if (dir == nullptr) continue;

		while (dirent *entry = readdir(dir)) {
			std::string name = entry->d_name;
			if (HasFontExtension(name)) fonts.emplace_back(std::string(directory) + "/" + name);
		}
		closedir(dir);
	}

	std::stable_sort(fonts.begin(), fonts.end(), [](const std::string &a, const std::string &b) {
		return FontPriority(a.substr(a.find_last_of('/') + 1)) < FontPriority(b.substr(b.find_last_of('/') + 1));
	});

	Debug(Facility::Fontcache, Severity::Info, "Android font fallback: {} candidate(s) for {}", fonts.size(), language_isocode);

	for (const std::string &path : fonts) {
		if (!FontCache::TryFallback(callback->missing_fontsizes, callback->required_glyphs, path)) continue;

		Debug(Facility::Fontcache, Severity::Warning, "Using Android fallback font: {}", path);
		FontCache::AddFallback(callback->missing_fontsizes, path);
		return true;
	}

	return false;
}
