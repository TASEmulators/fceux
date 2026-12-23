/// \file
/// \brief Contains methods related to the build configuration

#include "types.h"
#include "version.h"
#include "fceu.h"
#include "driver.h"
#include "utils/memory.h"

#include <cstring>
#include <cstdio>
#include <cstdlib>

static std::string aboutString;

#ifndef FCEUX_BUILD_TIMESTAMP
#define FCEUX_BUILD_TIMESTAMP  __TIME__ " " __DATE__
#endif

//#pragma message( "Compiling using C++ Std: " __FCEU_STRINGIZE(__cplusplus) )

// __has_feature is supported by Clang and GCC 14+; the __SANITIZE_*__
// macros cover older GCC versions (which have no UBSAN equivalent).
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define FCEU_ASAN_ACTIVE 1
#endif
#if __has_feature(thread_sanitizer)
#define FCEU_TSAN_ACTIVE 1
#endif
#if __has_feature(undefined_behavior_sanitizer)
#define FCEU_UBSAN_ACTIVE 1
#endif
#endif

#if defined(__SANITIZE_ADDRESS__) && !defined(FCEU_ASAN_ACTIVE)
#define FCEU_ASAN_ACTIVE 1
#endif
#if defined(__SANITIZE_THREAD__) && !defined(FCEU_TSAN_ACTIVE)
#define FCEU_TSAN_ACTIVE 1
#endif

// returns a string suitable for use in an aboutbox
const char *FCEUI_GetAboutString(void) 
{
	const char *aboutTemplate =
		FCEU_NAME_AND_VERSION "\n\n"
		"Administrators:\n"
		"zeromus, feos\n"
		"\n"
		"Current Contributors:\n"
		"CaH4e3, rainwarrior, owomomo, punkrockguy318, Cluster\n"
		"\n"
		"Past Contributors:\n"
		"xhainingx, gocha, AnS, mjbudd77\n"
		"\n"
		"FCEUX 2.0:\n"
		"mz, nitsujrehtona, SP, Ugly Joe,\n"
		"Plombo, qeed, QFox, Shinydoofy\n"
		"ugetab, Acmlm, DWEdit\n"
		"\n"
		"Previous versions:\n"
		"FCE - Bero\n"
		"FCEU - Xodnizel\n"
		"FCEU XD - Bbitmaster & Parasyte\n"
		"FCEU XD SP - Sebastian Porst\n"
		"FCEU MM - CaH4e3\n"
		"FCEU TAS - blip & nitsuja\n"
		"FCEU TAS+ - Luke Gustafson\n"
		"\n"
		"Logo/icon:\n"
		"Terwilf\n"
		"\n"
		"FCEUX is dedicated to the fallen heroes\n"
		"of NES emulation. In Memoriam --\n"
		"ugetab\n"
		"\n"
		"Build Information:\n"
#ifdef NDEBUG
		"\tBuild type: Release\n"
#else
		"\tBuild type: Debug\n"
#endif
#ifdef FCEU_ASAN_ACTIVE
		"\tAddressSanitizer (ASAN): enabled\n"
#endif
#ifdef FCEU_UBSAN_ACTIVE
		"\tUndefinedBehaviorSanitizer (UBSAN): enabled\n"
#endif
#ifdef FCEU_TSAN_ACTIVE
		"\tThreadSanitizer (TSAN): enabled\n"
#endif
		"\tBuild date: %s\n"
		"\tCompiler: %s\n"
		"\tC++ Language Standard: %li\n";

	if (aboutString.size() > 0) return aboutString.c_str();

	const char *buildDate = FCEUX_BUILD_TIMESTAMP;
	const char *compilerString = FCEUD_GetCompilerString();
	long cppStandard = __cplusplus;

	int len = snprintf( nullptr, 0, aboutTemplate, buildDate, compilerString, cppStandard );

	if (len > 0)
	{
		aboutString.resize( len + 1 );
		snprintf( &aboutString[0], aboutString.size(), aboutTemplate, buildDate, compilerString, cppStandard );
		aboutString.resize( len );
	}

	return aboutString.c_str();
}
