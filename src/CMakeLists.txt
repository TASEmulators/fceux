include(GNUInstallDirs)

set( APP_NAME fceux)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (${PUBLIC_RELEASE})
	add_definitions( -DPUBLIC_RELEASE=1 )
endif()

if (NOT WIN32)
	if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
		option(GLVND "Prefer GLVND OpenGL libraries" ON)
	endif()

	set(FCEUX_OPENGL_PREFERENCE LEGACY)
	if (GLVND)
		set(FCEUX_OPENGL_PREFERENCE GLVND)
	endif()

	# Keep Qt's OpenGL lookup and FCEUX's later lookup on the same preference.
	if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set(OpenGL_GL_PREFERENCE "${FCEUX_OPENGL_PREFERENCE}")
	endif()
endif()

if ( ${QT6} )
	set( QT 6 )
endif()

if (NOT DEFINED QT)
	message( STATUS "Attempting to determine Qt Version...")
	find_package( Qt6 COMPONENTS Core QUIET)

	if (${Qt6Core_FOUND})
		message( STATUS "Found Qt Version: ${Qt6Core_VERSION}")
		set( QT 6 )
	else()
		find_package( Qt5 COMPONENTS Core QUIET)

	       	if (${Qt5Core_FOUND})
			message( STATUS "Found Qt Version: ${Qt5Core_VERSION}")
			set( QT 5 )
		endif()
	endif()
	if (NOT DEFINED QT)
		message( STATUS "Qt findpackage failed. Qt Version could not be determined.")
		set( QT 5 )
	endif()
endif()

option(FCEU_PROFILER_ENABLE "Enable the built-in FCEU performance profiler (near-zero cost while not capturing)" ON)
option(FCEU_TEST_SERVER "Enable the opt-in Qt GUI test server" OFF)
set(FCEUX_TEST_ROM_DIR "" CACHE PATH "Directory containing external FCEUX test ROMs")

if (FCEU_TEST_SERVER)
	if (PUBLIC_RELEASE)
		message(FATAL_ERROR "FCEU_TEST_SERVER cannot be enabled for PUBLIC_RELEASE builds")
	endif()
	add_definitions(-D__FCEU_TEST_SERVER_ENABLE__)
endif()

# RetroAchievements support uses the bundled rcheevos rc_client sources.
option(RETRO_ACHIEVEMENTS "Enable RetroAchievements support" ON)
set(RCHEEVOS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/rcheevos")

set(RCHEEVOS_SOURCE "")
if (RETRO_ACHIEVEMENTS)
	if (EXISTS "${RCHEEVOS_DIR}/include/rc_client.h" AND EXISTS "${RCHEEVOS_DIR}/src/rc_client.c" AND EXISTS "${RCHEEVOS_DIR}/LICENSE")
		file(GLOB_RECURSE RCHEEVOS_SOURCE CONFIGURE_DEPENDS "${RCHEEVOS_DIR}/src/*.c")
		list(FILTER RCHEEVOS_SOURCE EXCLUDE REGEX "/libretro/|/rc_libretro\\.c$")
		message( STATUS "RetroAchievements: enabled (bundled rcheevos from ${RCHEEVOS_DIR})")
	else()
		message( FATAL_ERROR "RetroAchievements: bundled rcheevos sources are missing or incomplete in '${RCHEEVOS_DIR}'")
	endif()
else()
	message( STATUS "RetroAchievements: disabled")
endif()

find_package(Vulkan QUIET)

if ( ${FCEU_PROFILER_ENABLE} )
	message( STATUS "FCEU Profiler Enabled")
	add_definitions( -D__FCEU_PROFILER_ENABLE__ )
endif()

if ( ${QT} EQUAL 6 )
	message( STATUS "GUI Frontend: Qt6")
	set( Qt Qt6 )
	find_package( Qt6 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets)
	find_package( Qt6 REQUIRED COMPONENTS Network)
	find_package( Qt6 COMPONENTS Qml)
	find_package( Qt6 COMPONENTS UiTools)
	find_package( Qt6 COMPONENTS Multimedia QUIET)
	include_directories( ${Qt6Widgets_INCLUDE_DIRS} ${Qt6Qml_INCLUDE_DIRS} ${Qt6UiTools_INCLUDE_DIRS} ${Qt6Network_INCLUDE_DIRS} ${Qt6OpenGLWidgets_INCLUDE_DIRS} )

	if (${Qt6Network_FOUND})
		message( STATUS "Qt6 Network Module Found")
		add_definitions( -D__FCEU_QNETWORK_ENABLE__ )
	else()
		message( STATUS "Qt6 Network Module Not Found")
	endif()

	if (${Qt6Qml_FOUND})
		message( STATUS "Qt6 Qml Module Found")
		add_definitions( -D__FCEU_QSCRIPT_ENABLE__ )
	else()
		message( STATUS "Qt6 Qml Module Not Found")
	endif()

	if (${Qt6UiTools_FOUND})
		message( STATUS "Qt6 UiTools Module Found")
		add_definitions( -D__QT_UI_TOOLS__ )
	else()
		message( STATUS "Qt6 UiTools Module Not Found")
	endif()
else()
	message( STATUS "GUI Frontend: Qt5")
	set( Qt Qt5 )
	find_package( Qt5 REQUIRED COMPONENTS Widgets OpenGL)
	find_package( Qt5 COMPONENTS Network)
	find_package( Qt5 COMPONENTS Qml)
	find_package( Qt5 COMPONENTS UiTools)
	find_package( Qt5 COMPONENTS Multimedia QUIET)
	add_definitions( ${Qt5Widgets_DEFINITIONS} ${Qt5Qml_DEFINITIONS} ${Qt5UiTools_DEFINITIONS} ${Qt5Network_DEFINITIONS} )
	include_directories( ${Qt5Widgets_INCLUDE_DIRS} ${Qt5Qml_INCLUDE_DIRS} ${Qt5UiTools_INCLUDE_DIRS} ${Qt5Network_INCLUDE_DIRS} )

	if (${Qt5Network_FOUND})
		message( STATUS "Qt5 Network Module Found")
		add_definitions( -D__FCEU_QNETWORK_ENABLE__ )
	else()
		message( STATUS "Qt5 Network Module Not Found")
	endif()

	if (${Qt5Qml_FOUND})
		message( STATUS "Qt5 Qml Module Found")
		add_definitions( -D__FCEU_QSCRIPT_ENABLE__ )
	else()
		message( STATUS "Qt5 Qml Module Not Found")
	endif()

	if (${Qt5UiTools_FOUND})
		message( STATUS "Qt5 UiTools Module Found")
		add_definitions( -D__QT_UI_TOOLS__ )
	else()
		message( STATUS "Qt5 UiTools Module Not Found")
	endif()
endif()

if(WIN32)
     find_package(OpenGL REQUIRED)
     if (LIBARCHIVE_INSTALL_PREFIX)
        set(ZLIB_ROOT "${LIBARCHIVE_INSTALL_PREFIX}")
     endif()
     find_package(ZLIB REQUIRED)
     #find_package(Qt5 COMPONENTS Widgets OpenGL REQUIRED)
     #add_definitions( ${Qt5Widgets_DEFINITIONS}  )
     #include_directories( ${Qt5Widgets_INCLUDE_DIRS} )
     add_definitions( -DMSVC -D_CRT_SECURE_NO_WARNINGS )
     add_definitions( -D__SDL__  -D__QT_DRIVER__  -DQT_DEPRECATED_WARNINGS )
     add_definitions( -DFCEUDEF_DEBUGGER )
     add_definitions( -D_USE_LIBARCHIVE )
     add_definitions( /wd4267 /wd4244 )
     #add_definitions( /wd4018 ) # Integer comparison sign mismatch warnings
     include_directories( ${SDL_INSTALL_PREFIX}/include )
     include_directories( ${LIBARCHIVE_INSTALL_PREFIX}/include )
     set( OPENGL_LDFLAGS  OpenGL::GL )
     set( SDL2_LDFLAGS  ${SDL_INSTALL_PREFIX}/lib/x64/SDL2.lib )
     set( LIBARCHIVE_LDFLAGS  ${LIBARCHIVE_INSTALL_PREFIX}/lib/archive.lib )
     set( SYS_LIBS  wsock32 ws2_32 vfw32 Htmlhelp )
     set(APP_ICON_RESOURCES_WINDOWS  ${CMAKE_SOURCE_DIR}/icons/fceux.rc )

     if ( ${USE_LIBAV} )
        add_definitions( -D_USE_LIBAV ${LIBAV_CFLAGS} )
        include_directories( ${FFMPEG_INSTALL_PREFIX}/include )
        set( LIBAV_LDFLAGS  ${FFMPEG_INSTALL_PREFIX}/lib/avcodec.lib
        	                 ${FFMPEG_INSTALL_PREFIX}/lib/avformat.lib
                	         ${FFMPEG_INSTALL_PREFIX}/lib/avutil.lib
                        	 ${FFMPEG_INSTALL_PREFIX}/lib/swscale.lib
                        	 ${FFMPEG_INSTALL_PREFIX}/lib/swresample.lib )
     endif()

else(WIN32)
  # Non Windows System
  # UNIX (Linux or Mac OSX)

  set(OpenGL_GL_PREFERENCE "${FCEUX_OPENGL_PREFERENCE}")
  message(STATUS "OpenGL preference: ${OpenGL_GL_PREFERENCE}")

  # Use the built-in cmake find_package functions to find dependencies
  # Use package PkgConfig to detect headers/library what find_package cannot find.
  find_package(PkgConfig REQUIRED)
  find_package(OpenGL REQUIRED)
  find_package(ZLIB REQUIRED)

  add_definitions( -Wall  -Wno-write-strings  -Wno-parentheses  -Wno-unused-local-typedefs  -fPIC )
  #add_definitions( -Wno-sign-compare )  # Integer comparison sign mismatch warnings
  add_definitions( -DFCEUDEF_DEBUGGER )
  add_definitions( -D__QT_DRIVER__  -DQT_DEPRECATED_WARNINGS )

  if ( ${GPROF_ENABLE} )
	add_definitions( -pg )
	set( GPROF_LDFLAGS  -pg )
	message( STATUS "GNU Profiling Enabled" )
  endif()

  if ( ${ASAN_ENABLE} )
	add_definitions( -fsanitize=address -fsanitize=bounds-strict )
	add_definitions( -fsanitize=undefined -fno-sanitize=vptr )
	set( ASAN_LDFLAGS  -lasan -lubsan)
	message( STATUS "Address Sanitizer Enabled" )
  else()
	message( STATUS "Address Sanitizer Disabled" )
  endif()

  if ( ${TSAN_ENABLE} )
	add_definitions( -fsanitize=thread )
	set( TSAN_LDFLAGS  -ltsan)
	message( STATUS "Thread Sanitizer Enabled" )
  else()
	message( STATUS "Thread Sanitizer Disabled" )
  endif()

  # Check for libminizip
  pkg_check_modules( MINIZIP REQUIRED minizip)

  if ( ${MINIZIP_FOUND} )
	  message( STATUS "Using System minizip ${MINIZIP_VERSION}" )
	  add_definitions( -D_SYSTEM_MINIZIP ${MINIZIP_CFLAGS} )
  endif()

  pkg_check_modules( LIBARCHIVE libarchive)

  if ( ${LIBARCHIVE_FOUND} )
	  message( STATUS "Using System Libarchive Library ${LIBARCHIVE_VERSION}" )
	  add_definitions( -D_USE_LIBARCHIVE ${LIBARCHIVE_CFLAGS} )
  endif()

  pkg_check_modules( X264 x264)

  if ( ${X264_FOUND} )
	  message( STATUS "Using System X264 Encoder Library ${X264_VERSION}" )
	  add_definitions( -D_USE_X264 ${X264_CFLAGS} )
  endif()

  pkg_check_modules( X265 x265)

  if ( ${X265_FOUND} )
	  message( STATUS "Using System X265 Encoder Library ${X265_VERSION}" )
	  add_definitions( -D_USE_X265 ${X265_CFLAGS} )
  endif()

  pkg_check_modules( LIBAV  libavcodec  libavformat  libavutil  libswresample  libswscale)

  if ( ${LIBAV_FOUND} )
	  message( STATUS "Using System Libav Library ${LIBAV_VERSION}" )
	  add_definitions( -D_USE_LIBAV ${LIBAV_CFLAGS} )
  endif()

  #find_package(X11)
  pkg_check_modules( X11 x11)

  if ( ${X11_FOUND} )
	message( STATUS "Has X11 Library ${X11_VERSION}" )
	add_definitions( -D_HAS_X11 )
	include_directories( ${X11_INCLUDE_DIR} )
  endif()

  pkg_check_modules( XKB xkbcommon)

  if ( ${XKB_FOUND} )
	message( STATUS "Has XKB Library ${XKB_VERSION}" )
        add_definitions( -D_HAS_XKB ${XKB_CFLAGS} )
  endif()

  #pkg_check_modules( GL gl) # Use built in find package instead for OpenGL

  # Check for OpenGL
  if ( ${OPENGL_FOUND} )
	include_directories( ${OPENGL_INCLUDE_DIR} )
  endif()

  # Check for SDL2
  pkg_check_modules( SDL2 REQUIRED sdl2)

  if ( ${SDL2_FOUND} )
	  add_definitions( ${SDL2_CFLAGS} -D__SDL__ )
  endif()

  # Check for LUA
  pkg_search_module( LUA lua5.1 lua-5.1 )

  add_definitions( -DHAVE_ASPRINTF ) # What system wouldn't have this?
  add_definitions( -DLUA_USE_LINUX ) # This needs to be set when link LUA internally for linux and macosx

  if(APPLE)
	set( OPENGL_LDFLAGS  "-framework OpenGL" )
  else()
	set( OPENGL_LDFLAGS  ${OPENGL_LIBRARIES} )
	# OpenBSD  refuses  to  implement  the POSIX  realtime  interface  and
	# refuses to provide a stub library for -ldl
	if(${CMAKE_SYSTEM_NAME} STREQUAL "OpenBSD")
	  	set( SYS_LIBS  -lpthread)
        else()
          	set( SYS_LIBS  -lrt  -lpthread  -ldl)
        endif()
  endif()

endif(WIN32)

if ( ${LUA_FOUND} )
   # Use System LUA
        message( STATUS "Using System Lua ${LUA_VERSION}" )

        add_definitions( -D_S9XLUA_H  ${LUA_CFLAGS} )

        set( LUA_ENGINE_SOURCE  ${CMAKE_CURRENT_SOURCE_DIR}/lua-engine.cpp )

else ()

   # Use Internal LUA
        message( STATUS "Using Internal Lua" )

   add_definitions( -D_S9XLUA_H )
   include_directories( ${CMAKE_CURRENT_SOURCE_DIR}/lua/src )

        set( LUA_ENGINE_SOURCE  
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lapi.c 
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lauxlib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lbaselib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lcode.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ldblib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ldebug.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ldo.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ldump.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lfunc.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lgc.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/linit.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/liolib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/llex.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lmathlib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lmem.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/loadlib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lobject.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lopcodes.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/loslib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lparser.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lstate.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lstring.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lstrlib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ltable.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ltablib.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/ltm.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lundump.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lvm.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/lzio.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua/src/print.c
      ${CMAKE_CURRENT_SOURCE_DIR}/lua-engine.cpp 
   )
endif()

if ( ${ZLIB_FOUND} )

  message( STATUS "Using System zlib ${ZLIB_VERSION_STRING}" )
  include_directories( ${ZLIB_INCLUDE_DIRS} )
else()

   message( STATUS "Using Internal zlib" )

   include_directories( ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib )

   set( ZLIB_SOURCE 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/adler32.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/compress.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/crc32.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/deflate.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/gzio.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/infblock.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/infcodes.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/inffast.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/inflate.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/inftrees.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/infutil.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/trees.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/uncompr.c 
       ${CMAKE_CURRENT_SOURCE_DIR}/drivers/win/zlib/zutil.c 
   	)
endif()

include_directories( ${CMAKE_SOURCE_DIR}/src )
include_directories( ${CMAKE_SOURCE_DIR}/src/drivers )

set(SRC_CORE
	${CMAKE_CURRENT_SOURCE_DIR}/asm.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/cart.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/cheat.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/conddebug.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/config.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/debug.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/debugsymboltable.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/drawing.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/fceu.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/fds.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/file.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/emufile.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/filter.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/ines.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/ld65dbg.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/movie.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/netplay.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/nsf.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/oldmovie.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/palette.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/profiler.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/ppu.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/sound.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/state.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/unif.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/video.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/vsuni.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boardctl.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/wave.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/x6502.cpp
	${LUA_ENGINE_SOURCE}
	${ZLIB_SOURCE}
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/01-222.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/09-034a.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/103.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/106.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/108.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/112.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/116.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/117.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/120.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/121.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/12in1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/156.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/158B.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/15.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/164.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/168.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/170.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/175.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/176.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/177.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/178.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/183.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/185.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/186.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/187.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/189.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/18.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/190.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/193.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/199.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/206.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/208.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/222.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/225.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/228.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/230.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/232.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/234.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/235.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/244.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/246.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/252.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/253.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/28.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/32.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/33.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/34.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/354.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/boards/413.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/boards/471.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/boards/451.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/boards/36.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/3d-block.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/40.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/411120-c.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/41.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/42.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/43.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/46.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/50.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/51.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/57.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/603-5052.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/62.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/65.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/67.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/68.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/69.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/71.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/72.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/77.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/79.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/80013-B.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/80.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/8157.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/8237.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/82.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/830118C.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/88.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/8in1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/90.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/91.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/96.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/99.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/a9746.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ac-08.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/addrlatch.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ax5705.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bandai.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bb.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bmc13in1jy110.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bmc42in1r.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bmc64in1nr.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bmc70in1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/BMW8544.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bonza.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bs-5.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/bs4xxxr.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/cheapocabra.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/cityfighter.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/coolboy.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/coolgirl.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/dance2000.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/datalatch.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/dream.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/__dummy_mapper.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/edu2000.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/eh8813a.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/emu2413.c
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/et-100.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/et-4320.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/F-15.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/famicombox.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ffe.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/fk23c.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/fns.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ghostbusters63in1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/gs-2004.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/gs-2013.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/h2288.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/hp10xx_hp20xx.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/hp898f.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/inlnsf.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/karaoke.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/kof97.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7010.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7012.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7013.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7016.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7017.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7030.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7031.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7032.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7037.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/ks7057.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/le05.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/lh32.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/lh53.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/malee.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/mihunche.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/mmc1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/mmc2and4.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/mmc3.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/mmc5.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/n106.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/n625092.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/novel.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/onebus.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/pec-586.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/rt-01.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sa-9602b.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sachen.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sb-2000.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sc-127.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sheroes.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/sl1632.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/subor.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/super24.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/supervision.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/t-227-1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/t-262.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/tengen.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/tf-1201.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/transformer.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/unrom512.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc1.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc2and4.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc3.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc5.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc6.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc7.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/vrc7p.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/yoko.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/boards/inx007t.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/arkanoid.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/bworld.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/cursor.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/fkb.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/fns.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/ftrainer.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/hypershot.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/mahjong.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/mouse.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/oekakids.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/pec586kb.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/powerpad.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/quiz.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/shadow.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/snesmouse.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/suborkb.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/toprider.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/virtualboy.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/lcdcompzapper.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/input/zapper.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/backward.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/xstring.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/crc32.cpp     
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/endian.cpp  
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/general.cpp  
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/guid.cpp    
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/md5.cpp  
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/memory.cpp
  	${CMAKE_CURRENT_SOURCE_DIR}/utils/mutex.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/utils/timeStamp.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/utils/preciseSleep.cpp
)


if (NOT MINIZIP_FOUND)
	list(APPEND SRC_CORE
		${CMAKE_CURRENT_SOURCE_DIR}/utils/unzip.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/utils/ioapi.cpp
	)
endif()

set(SRC_DRIVERS_COMMON
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/args.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/cheat.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/configSys.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/hq2x.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/hq3x.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/scale2x.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/scale3x.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/scalebit.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/vidblit.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/os_utils.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/common/nes_ntsc.c
)

set(SRC_DRIVERS_SDL
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/main.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleWindow.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerGL.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerSDL.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerQWidget.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerInterface.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleTextOverlay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TextOverlayDisplay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/InputConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GamePadConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/BoardControl.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/FamilyKeyboard.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/HotKeyConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TimingConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/FrameTimingStats.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ProfilerCapture.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ProfilerDialog.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ProfilerCaptureFile.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ProfilerViewer.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/PaletteConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/PaletteEditor.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ColorMenu.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GuiConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/MoviePlay.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/MovieRecord.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/MovieOptions.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/LuaControl.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/LuaConsoleOutput.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/LuaSourceDebugger.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/LuaUi.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/CheatsConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GameGenie.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/HexEditor.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/MsgLogViewer.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/CodeDataLogger.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/SymbolicDebug.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleDebugger.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/WindowLayoutManager.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleUtilities.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleVideoConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleSoundConf.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/StateRecorderConf.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/StateSlotViewer.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/StateRecorderTimeline.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/iNesHeaderEditor.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/QtScriptManager.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/SplashScreen.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TraceLogger.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AboutWindow.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/fceuWrapper.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ppuViewer.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/NameTableViewer.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RamWatch.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RamSearch.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/config.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/input.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/nes_shm.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/keyscan.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AudioDriverInterface.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AudioDriverManager.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AudioDriverSDL.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/sdl-video.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/sdl-joystick.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GamePadEvents.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GamePadFileBrowser.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GamePadMenuBrowser.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/GamePadNavigator.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/sdl-throttle.cpp  
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/VsyncMonitor.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/unix-netplay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/NetPlay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AviRecord.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AviRiffViewer.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/avi/avi-utils.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/avi/fileio.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/avi/gwavi.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/TasEditorWindow.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/taseditor_project.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/taseditor_config.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/taseditor_lua.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/markers_manager.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/greenzone.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/selection.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/playback.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/recorder.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/history.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/splicer.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/inputlog.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/laglog.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/branches.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/bookmarks.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/bookmark.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/snapshot.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TasEditor/markers.cpp
)

set(SOURCES ${SRC_CORE} ${SRC_DRIVERS_COMMON} ${SRC_DRIVERS_SDL})
if (X264_FOUND)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AviX264.cpp)
endif()
if (X265_FOUND)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AviX265.cpp)
endif()
if (FCEU_TEST_SERVER)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/TestServer.cpp)
endif()

include(CheckCXXSourceCompiles)
if (Vulkan_FOUND)
	message( STATUS "Vulkan SDK found: ${Vulkan_INCLUDE_DIR}")
	set(CMAKE_REQUIRED_LIBRARIES ${Qt}::Gui Vulkan::Vulkan)
	check_cxx_source_compiles("#include <QVulkanInstance>\nint main() { QVulkanInstance instance; return instance.isValid(); }" FCEUX_QT_HAS_VULKAN)
	unset(CMAKE_REQUIRED_LIBRARIES)
	if (FCEUX_QT_HAS_VULKAN)
		message( STATUS "Qt Vulkan support found; enabling Vulkan video renderer")
	else()
		message( STATUS "Qt Vulkan support not found; disabling Vulkan video renderer (see CMakeFiles/CMakeError.log)")
	endif()
else()
	message( STATUS "Vulkan SDK not found; disabling Vulkan video renderer (on Windows, check that VULKAN_SDK is set)")
endif()

if (Vulkan_FOUND AND FCEUX_QT_HAS_VULKAN)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerVulkan.cpp)
endif()

# QRhiWidget video driver: needs Qt 6.7 or newer, the QRhi headers and Qt Shader Tools.
# Some distributions (Debian, Ubuntu) ship rhi/qrhi.h with the Qt GUI private headers.
set(FCEUX_QT_RHI_ENABLED OFF)
set(FCEUX_QT_RHI_PRIVATE OFF)
if ( ${QT} EQUAL 6 )
	if (Qt6Widgets_VERSION VERSION_LESS 6.7)
		message( STATUS "Qt ${Qt6Widgets_VERSION} has no QRhiWidget (needs 6.7); disabling QRhi video renderer")
	else()
		find_package( Qt6 COMPONENTS ShaderTools QUIET)
		set(_fceux_rhi_check_source "#include <rhi/qrhi.h>\n#include <QRhiWidget>\nint main() { QRhiNullInitParams params; return QRhi::probe(QRhi::Null, &params) ? 0 : 1; }")
		set(CMAKE_REQUIRED_LIBRARIES Qt6::Gui Qt6::Widgets)
		check_cxx_source_compiles("${_fceux_rhi_check_source}" FCEUX_QT_HAS_RHI)
		if (NOT FCEUX_QT_HAS_RHI)
			# QRhi is a semi-public API that Qt ships with the private headers on some distributions
			set(QT_NO_PRIVATE_MODULE_WARNING ON)
			find_package( Qt6 COMPONENTS GuiPrivate QUIET)
			if (TARGET Qt6::GuiPrivate)
				set(CMAKE_REQUIRED_LIBRARIES Qt6::Gui Qt6::GuiPrivate Qt6::Widgets)
				check_cxx_source_compiles("${_fceux_rhi_check_source}" FCEUX_QT_HAS_RHI_PRIVATE)
				set(FCEUX_QT_RHI_PRIVATE ${FCEUX_QT_HAS_RHI_PRIVATE})
			endif()
		endif()
		unset(CMAKE_REQUIRED_LIBRARIES)
		if (NOT (FCEUX_QT_HAS_RHI OR FCEUX_QT_RHI_PRIVATE))
			message( STATUS "Qt QRhi headers not found; disabling QRhi video renderer (on Debian/Ubuntu install qt6-base-private-dev)")
		elseif (NOT Qt6ShaderTools_FOUND)
			message( STATUS "Qt Shader Tools not found; disabling QRhi video renderer (on Debian/Ubuntu install qt6-shadertools-dev)")
		else()
			message( STATUS "Qt QRhi support found; enabling QRhi video renderer")
			set(FCEUX_QT_RHI_ENABLED ON)
			list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/ConsoleViewerRhi.cpp)
		endif()
	endif()
endif()

if (${Qt}Multimedia_FOUND)
	message( STATUS "${Qt} Multimedia Module Found; enabling Qt audio driver")
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/AudioDriverQt.cpp)
else()
	message( STATUS "${Qt} Multimedia Module Not Found; disabling Qt audio driver")
endif()

if (RETRO_ACHIEVEMENTS)
	list(APPEND SOURCES ${RCHEEVOS_SOURCE}
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievements.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievementsConf.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievementsImages.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievementsList.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievementsOverlay.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/RetroAchievementsToast.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/RetroAchievements/retroachievements.qrc)
endif()

# Translations: every src/translations/fceux_<locale>.ts is compiled to a .qm file
# and embedded into the executable under the ":/i18n" resource prefix.
# See scripts/updateTranslations.sh for creating and updating the .ts files.
file(GLOB FCEUX_TS_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/translations/fceux_*.ts)

if (FCEUX_TS_FILES)
	find_package( ${Qt} COMPONENTS LinguistTools QUIET)

	if (${${Qt}LinguistTools_FOUND})
		message( STATUS "${Qt} LinguistTools Found; embedding translations")
		if (${QT} EQUAL 6)
			qt6_add_translation( FCEUX_QM_FILES ${FCEUX_TS_FILES} )
		else()
			qt5_add_translation( FCEUX_QM_FILES ${FCEUX_TS_FILES} )
		endif()

		set(FCEUX_QM_QRC ${CMAKE_CURRENT_BINARY_DIR}/translations.qrc)
		set(FCEUX_QM_QRC_CONTENT "<RCC>\n  <qresource prefix=\"/i18n\">\n")
		foreach(qm_file ${FCEUX_QM_FILES})
			get_filename_component(qm_name ${qm_file} NAME)
			string(APPEND FCEUX_QM_QRC_CONTENT "    <file alias=\"${qm_name}\">${qm_file}</file>\n")
		endforeach()
		string(APPEND FCEUX_QM_QRC_CONTENT "  </qresource>\n</RCC>\n")
		file(WRITE ${FCEUX_QM_QRC} "${FCEUX_QM_QRC_CONTENT}")
		# AUTORCC can't be used here because the .qm files are build outputs
		set_source_files_properties(${FCEUX_QM_QRC} PROPERTIES SKIP_AUTORCC ON)
		if (${QT} EQUAL 6)
			qt6_add_resources( FCEUX_QM_RCC_SOURCES ${FCEUX_QM_QRC} )
		else()
			qt5_add_resources( FCEUX_QM_RCC_SOURCES ${FCEUX_QM_QRC} )
		endif()
		list(APPEND SOURCES ${FCEUX_QM_RCC_SOURCES})
	else()
		message( STATUS "${Qt} LinguistTools Not Found; translations disabled")
	endif()
endif()

# Put build timestamp into BUILD_TS environment variable and from there into
# the FCEUX_BUILD_TIMESTAMP preprocessor definition.
# Note: with CMake >= 3.8.0, this will respect SOURCE_DATE_EPOCH. For more info,
#       see <https://reproducible-builds.org/docs/source-date-epoch/>.
string(TIMESTAMP BUILD_TS "%H:%M:%S  %b %d %Y" UTC)
add_definitions( -DFCEUX_BUILD_TIMESTAMP=\"${BUILD_TS}\" )

if (WIN32)
add_custom_command( 
	OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp  
	COMMAND  ${CMAKE_SOURCE_DIR}/scripts/genGitHdr.bat  ${CMAKE_CURRENT_BINARY_DIR} 
	VERBATIM )
else()
add_custom_command( 
	OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp  
	COMMAND  ${CMAKE_SOURCE_DIR}/scripts/genGitHdr.sh  ${CMAKE_CURRENT_BINARY_DIR} 
	VERBATIM )
endif()

set_property(SOURCE ${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp PROPERTY SKIP_AUTOGEN ON)

if (APPLE)

set(MACOSX_BUNDLE_ICON_FILE fceux.icns)
set(APP_ICON  ${CMAKE_SOURCE_DIR}/fceux.icns )
set_source_files_properties( ${APP_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources" )

add_executable(  ${APP_NAME}  MACOSX_BUNDLE ${APP_ICON} ${SOURCES} ../resources.qrc 
	${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp)
target_compile_definitions(${APP_NAME} PRIVATE GL_SILENCE_DEPRECATION)
elseif (WIN32)

add_executable(  ${APP_NAME}  ${SOURCES} ../resources.qrc 
	${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp
	${APP_ICON_RESOURCES_WINDOWS} )
else()
add_executable(  ${APP_NAME}  ${SOURCES} ../resources.qrc 
	${CMAKE_CURRENT_BINARY_DIR}/fceux_git_info.cpp)
endif()

target_compile_features(${APP_NAME} PRIVATE cxx_std_17)

target_link_libraries( ${APP_NAME}
   ${ASAN_LDFLAGS} ${TSAN_LDFLAGS} ${GPROF_LDFLAGS}
   ${${Qt}Widgets_LIBRARIES}
   ${${Qt}Qml_LIBRARIES}
   ${${Qt}UiTools_LIBRARIES}
   ${${Qt}Network_LIBRARIES}
   ${${Qt}OpenGL_LIBRARIES}
   ${${Qt}OpenGLWidgets_LIBRARIES}
   ${OPENGL_LDFLAGS}  
 	${SDL2_LDFLAGS}
	${MINIZIP_LDFLAGS} ${ZLIB_LIBRARIES} ${LIBARCHIVE_LDFLAGS}
	${LUA_LDFLAGS} ${X264_LDFLAGS} ${X265_LDFLAGS} ${LIBAV_LDFLAGS}
 	${SYS_LIBS}
)

if (FCEU_TEST_SERVER)
	target_compile_definitions(${APP_NAME} PRIVATE
		FCEUX_BUILD_CONFIG="$<CONFIG>"
		FCEUX_BUILD_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
	)
	if (BUILD_TESTING)
		find_package(Python3 REQUIRED COMPONENTS Interpreter)
		add_test(
			NAME presentation_analyzer
			COMMAND ${Python3_EXECUTABLE} -m unittest discover
				-s ${CMAKE_SOURCE_DIR}/tests/gui -p test_presentation.py
		)
		option(FCEUX_PRESENTATION_TEST "Register the visible desktop presentation matrix (uses the user's most recent ROM)" OFF)
		if (FCEUX_PRESENTATION_TEST)
			if (NOT FCEU_PROFILER_ENABLE)
				message(FATAL_ERROR "FCEUX_PRESENTATION_TEST requires FCEU_PROFILER_ENABLE")
			endif()
			add_test(
				NAME gui_frame_presentation
				COMMAND ${Python3_EXECUTABLE}
					${CMAKE_SOURCE_DIR}/tests/gui/run_presentation.py
					--fceux $<TARGET_FILE:${APP_NAME}>
					--build-config $<CONFIG>
			)
			set_tests_properties(gui_frame_presentation PROPERTIES
				TIMEOUT 3600 RUN_SERIAL TRUE LABELS "desktop;presentation"
			)
		endif()
		add_test(
			NAME gui_blargg_instr_test_v5
			COMMAND ${Python3_EXECUTABLE}
				${CMAKE_SOURCE_DIR}/tests/gui/run_scenario.py
				--fceux $<TARGET_FILE:${APP_NAME}>
				--scenario ${CMAKE_SOURCE_DIR}/tests/gui/scenarios/instr_test_v5.json
		)
		set(_fceux_gui_test_environment "QT_QPA_PLATFORM=offscreen")
		if (FCEUX_TEST_ROM_DIR)
			list(APPEND _fceux_gui_test_environment "FCEUX_TEST_ROM_DIR=${FCEUX_TEST_ROM_DIR}")
		endif()
		set_tests_properties(gui_blargg_instr_test_v5 PROPERTIES
			SKIP_RETURN_CODE 77
			TIMEOUT 300
			ENVIRONMENT "${_fceux_gui_test_environment}"
		)
		add_test(
			NAME gui_blargg_rom_suite
			COMMAND ${Python3_EXECUTABLE}
				${CMAKE_SOURCE_DIR}/tests/gui/run_rom_suite.py
				--fceux $<TARGET_FILE:${APP_NAME}>
				--manifest ${CMAKE_SOURCE_DIR}/tests/gui/rom_suite.json
		)
		set_tests_properties(gui_blargg_rom_suite PROPERTIES
			SKIP_RETURN_CODE 77
			TIMEOUT 1800
			ENVIRONMENT "${_fceux_gui_test_environment}"
		)
		add_test(
			NAME gui_lua_ui
			COMMAND ${Python3_EXECUTABLE}
				${CMAKE_SOURCE_DIR}/tests/gui/test_lua_ui.py
				--fceux $<TARGET_FILE:${APP_NAME}>
		)
		set_tests_properties(gui_lua_ui PROPERTIES
			SKIP_RETURN_CODE 77
			TIMEOUT 300
			ENVIRONMENT "${_fceux_gui_test_environment}"
		)
	endif()
endif()

if (Vulkan_FOUND AND FCEUX_QT_HAS_VULKAN)
	target_compile_definitions(${APP_NAME} PRIVATE FCEUX_HAS_QT_VULKAN)
	target_link_libraries(${APP_NAME} Vulkan::Vulkan)
endif()

if (FCEUX_QT_RHI_ENABLED)
	target_compile_definitions(${APP_NAME} PRIVATE FCEUX_HAS_QT_RHI)
	target_link_libraries(${APP_NAME} Qt6::Gui)
	if (FCEUX_QT_RHI_PRIVATE)
		target_link_libraries(${APP_NAME} Qt6::GuiPrivate)
	endif()
	qt_add_shaders(${APP_NAME} "fceux_rhi_shaders"
		PREFIX "/shaders"
		BASE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/shaders
		FILES
			${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/shaders/rhiquad.vert
			${CMAKE_CURRENT_SOURCE_DIR}/drivers/Qt/shaders/rhiquad.frag
	)
endif()

if (${Qt}Multimedia_FOUND)
	target_compile_definitions(${APP_NAME} PRIVATE FCEUX_HAS_QT_AUDIO)
	target_link_libraries(${APP_NAME} ${Qt}::Multimedia)
endif()

if (RETRO_ACHIEVEMENTS)
	target_compile_definitions(${APP_NAME} PRIVATE FCEUX_HAS_RETRO_ACHIEVEMENTS=1 RC_CLIENT_SUPPORTS_HASH=1)
	target_include_directories(${APP_NAME} PRIVATE ${RCHEEVOS_DIR}/include)
endif()

if(NOT MSVC)
	# Add minizip subdirectory so #include<unzip.h> works without the "minizip" subdirectory in the directive
	target_include_directories(${APP_NAME} PRIVATE ${MINIZIP_INCLUDE_DIRS}/minizip)
endif()

# Qt GUI guide (HTML): build a version-stamped copy when Python 3 is available, otherwise
# use the pages committed in web/qt-guide.
find_package(Python3 QUIET COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
	set(FCEUX_QT_GUIDE_DIR ${CMAKE_BINARY_DIR}/qt-guide)
	get_property(_fceux_python_override_set CACHE Python3_EXECUTABLE PROPERTY TYPE SET)
	if (_fceux_python_override_set)
		get_property(_fceux_python_override CACHE Python3_EXECUTABLE PROPERTY VALUE)
	else()
		set(_fceux_python_override "")
	endif()
	add_custom_target(qt_guide ALL
		COMMAND ${CMAKE_COMMAND}
			"-DFCEUX_PYTHON3_EXECUTABLE=${_fceux_python_override}"
			"-DPython3_ROOT_DIR=${Python3_ROOT_DIR}"
			"-DFCEUX_QT_GUIDE_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
			"-DFCEUX_QT_GUIDE_OUTPUT_DIR=${FCEUX_QT_GUIDE_DIR}"
			-P "${CMAKE_SOURCE_DIR}/scripts/BuildQtGuide.cmake"
		COMMENT "Building Qt GUI guide"
		VERBATIM)
else()
	message(STATUS "Python 3 not found, installing the pre-built Qt GUI guide from web/qt-guide")
	set(FCEUX_QT_GUIDE_DIR ${CMAKE_SOURCE_DIR}/web/qt-guide)
endif()

# Lets Help > Documentation > Local find the guide installed by the Unix install rule below.
if (UNIX AND NOT APPLE)
	target_compile_definitions( ${APP_NAME} PRIVATE
		FCEUX_QT_GUIDE_REL_DIR="${CMAKE_INSTALL_DOCDIR}/qt-guide"
		FCEUX_QT_GUIDE_FULL_DIR="${CMAKE_INSTALL_FULL_DOCDIR}/qt-guide" )
endif()

if (WIN32)
	#   target_link_libraries( ${APP_NAME} wsock32 ws2_32 )

   set_target_properties(${APP_NAME} PROPERTIES WIN32_EXECUTABLE TRUE)
   option(FCEUX_QT_DEVELOPER_SETUP "Deploy Windows Qt dependencies for local Visual Studio development" OFF)
   if(FCEUX_QT_DEVELOPER_SETUP)
      include("${CMAKE_SOURCE_DIR}/scripts/WindowsQtDeveloper.cmake")
   endif()
endif()

if (APPLE)

install( TARGETS  ${APP_NAME}  
	BUNDLE  DESTINATION  . COMPONENT Runtime 
	RUNTIME  DESTINATION  bin COMPONENT Runtime )

# Use \$ to defer expansion until install script is called; CPack will call it with its own CMAKE_INSTALL_PREFIX
set(APP \${CMAKE_INSTALL_PREFIX}/${APP_NAME}.app)

install( DIRECTORY ${CMAKE_SOURCE_DIR}/output/.
	DESTINATION ${APP_NAME}.app/Contents/Resources COMPONENT Extra )
install( DIRECTORY ${FCEUX_QT_GUIDE_DIR}/
	DESTINATION ${APP_NAME}.app/Contents/Resources/qt-guide COMPONENT Extra )

if (RETRO_ACHIEVEMENTS)
	install( FILES ${RCHEEVOS_DIR}/LICENSE
		DESTINATION ${APP_NAME}.app/Contents/Resources/licenses
		RENAME rcheevos-LICENSE COMPONENT Runtime )
endif()

set(CPACK_PACKAGE_ICON ${CMAKE_SOURCE_DIR}/fceux.icns )
set(CPACK_GENERATOR "DragNDrop")
include(CPack)

# macdeployqt tool that comes with Qt: https://doc.qt.io/qt-5/macos-deployment.html#macdeploy
# Compared to fixup_bundle, correctly finds and installs Qt-specific resources as well as non-Qt dependencies
find_program(MACDEPLOYQT macdeployqt)
if(NOT MACDEPLOYQT)
	message(FATAL_ERROR "Could not find macdeployqt executable")
endif()

find_package(Perl REQUIRED)

install( CODE "
	message(STATUS \"Deploying and fixing up dependencies in app: ${APP}\")
	set(_deploy_verbosity 1)
	set(_deploy_output)
	if(DEFINED ENV{FCEUX_MACDEPLOYQT_LOG})
		set(_deploy_verbosity 3)
		set(_deploy_output OUTPUT_FILE \"\$ENV{FCEUX_MACDEPLOYQT_LOG}\"
		                   ERROR_FILE \"\$ENV{FCEUX_MACDEPLOYQT_LOG}\")
	endif()
	execute_process(COMMAND \"${MACDEPLOYQT}\" \"${APP}\" -verbose=\${_deploy_verbosity}
	                \${_deploy_output}
	                RESULT_VARIABLE MACDEPLOYQT_RESULT)
	if(NOT \"\${MACDEPLOYQT_RESULT}\" STREQUAL \"0\")
		message(FATAL_ERROR \"macdeployqt failed: \${MACDEPLOYQT_RESULT}\")
	endif()
	execute_process(COMMAND \"${PERL_EXECUTABLE}\"
	                        \"${CMAKE_SOURCE_DIR}/scripts/macOSX_BundleFix.pl\"
	                        \"${APP}\"
	                RESULT_VARIABLE BUNDLE_FIX_RESULT)
	if(NOT \"\${BUNDLE_FIX_RESULT}\" STREQUAL \"0\")
		message(FATAL_ERROR \"macOS bundle fix failed: \${BUNDLE_FIX_RESULT}\")
	endif()
		"
	COMPONENT Runtime
	)

else(APPLE)

configure_file(${CMAKE_SOURCE_DIR}/fceux.desktop.in ${CMAKE_BINARY_DIR}/fceux.desktop)

install( TARGETS  ${APP_NAME}  
	RUNTIME  DESTINATION  bin )

install( FILES     ${CMAKE_CURRENT_SOURCE_DIR}/auxlib.lua                DESTINATION share/fceux/luaScripts  )
install( DIRECTORY ${CMAKE_SOURCE_DIR}/output/.                          DESTINATION share/fceux  )
install( DIRECTORY ${FCEUX_QT_GUIDE_DIR}/                                DESTINATION ${CMAKE_INSTALL_DOCDIR}/qt-guide  )
install( FILES     ${CMAKE_SOURCE_DIR}/fceux1.png                        DESTINATION share/pixmaps  )
install( FILES     ${CMAKE_BINARY_DIR}/fceux.desktop                     DESTINATION share/applications  )
install( FILES     ${CMAKE_SOURCE_DIR}/documentation/fceux.6             DESTINATION ${CMAKE_INSTALL_MANDIR}/man6  )
install( FILES     ${CMAKE_SOURCE_DIR}/documentation/fceux-net-server.6  DESTINATION ${CMAKE_INSTALL_MANDIR}/man6  )

if (RETRO_ACHIEVEMENTS)
	install( FILES ${RCHEEVOS_DIR}/LICENSE
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/fceux
		RENAME rcheevos-LICENSE )
endif()

endif(APPLE)
