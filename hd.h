/*
 * hd.h, part of the Heroes3D Renderer
 *
 * Copyright (c) 2026 flamacore
 * License: MIT, see the file LICENSE
 */
// Common definitions of the standalone 3D renderer for the adventure map and battles. It does not depend on VCMI:
// it renders a World (scene.h) with OpenGL 4.1 or OpenGL ES 3.2; the program that uses it fills the World.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
namespace hd
{

void hdlog(const char * fmt, ...);
extern void (*g_log)(const char * line); ///< Receives the hdlog output; stderr if null
/// hdlog for the first 3 calls at this place only
#define LOGONCE(...)            \
	do                          \
	{                           \
		static int n_ = 0;      \
		if(n_++ < 3)            \
			hdlog(__VA_ARGS__); \
	} while(0)

/// Phone or tablet: expensive effects are disabled
extern bool g_mobile;
}
