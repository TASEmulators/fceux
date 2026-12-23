/* FCE Ultra - NES/Famicom Emulator
 *
 * Copyright notice for this file:
 *  Copyright (C) 2020 mjbudd77
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */
// GameViewer.cpp
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
//#include <unistd.h>

#include "Qt/nes_shm.h"
#include "Qt/throttle.h"
#include "Qt/fceuWrapper.h"
#include "../../profiler.h"

#include "Qt/ConsoleViewerSDL.h"
#include "Qt/ConsoleTextOverlay.h"
#include "Qt/ConsoleUtilities.h"
#include "Qt/ConsoleWindow.h"

extern unsigned int gui_draw_area_width;
extern unsigned int gui_draw_area_height;

ConsoleViewSDL_t::ConsoleViewSDL_t(QWidget *parent)
	: QWidget( parent )
{
	consoleWin_t *win = qobject_cast <consoleWin_t*>(parent);

	QPalette pal = palette();

	pal.setColor(QPalette::Window, Qt::black);
	setAutoFillBackground(true);
	setPalette(pal);

	bgColor = NULL;

	if ( win )
	{
		bgColor = win->getVideoBgColorPtr();
		bgColor->setRgb( 0, 0, 0 );
	}

	setMinimumWidth( 256 );
	setMinimumHeight( 224 );
	setFocusPolicy(Qt::StrongFocus);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

	view_width  = GL_NES_WIDTH;
	view_height = GL_NES_HEIGHT;

	sx = sy = 0;
	rw = view_width;
	rh = view_height;
	sdlRendW = 0;
	sdlRendH = 0;
	xscale = 2.0;
	yscale = 2.0;

	devPixRatio = 1.0f;
	aspectRatio = 1.0f;
	aspectX     = 1.0f;
	aspectY     = 1.0f;

	sdlWindow   = NULL;
	sdlRenderer = NULL;
	sdlTexture  = NULL;
	overlayTexture = NULL;
	overlayTexW = 0;
	overlayTexH = 0;
	sdlCursor   = NULL;

	vsyncEnabled = false;
	mouseButtonMask = 0;
	drawTimer = new QTimer(this);
	drawTimer->setInterval(14);
	drawTimer->setSingleShot(true);
	drawTimer->setTimerType(Qt::PreciseTimer);
	connect(drawTimer, &QTimer::timeout, this, &ConsoleViewSDL_t::onDrawSignal);

	localBufSize = (4 * GL_NES_WIDTH) * (4 * GL_NES_HEIGHT) * sizeof(uint32_t);

	localBuf = (uint32_t*)malloc( localBufSize );

	if ( localBuf )
	{
		memset32( localBuf, alphaMask, localBufSize );
	}

	forceAspect  = true;
	autoScaleEna = true;
	linearFilter = false;

	if ( g_config )
	{
		int opt;
		g_config->getOption("SDL.OpenGLip", &opt );
		
		linearFilter = (opt) ? true : false;

		g_config->getOption ("SDL.AutoScale", &opt);

		autoScaleEna = (opt) ? true : false;

		g_config->getOption("SDL.XScale", &xscale);
		g_config->getOption("SDL.YScale", &yscale);

		g_config->getOption ("SDL.ForceAspect", &forceAspect);

		if ( bgColor )
		{
			fceuLoadConfigColor( "SDL.VideoBgColor", bgColor );
		}
		g_config->getOption ("SDL.VideoVsync", &vsyncEnabled);
	}
}

ConsoleViewSDL_t::~ConsoleViewSDL_t(void)
{
	//printf("Destroying SDL Viewport\n");
	drawTimer->stop();
	delete drawTimer;

	if ( localBuf )
	{
		free( localBuf ); localBuf = NULL;
	}
	if ( sdlCursor )
	{
		SDL_FreeCursor(sdlCursor); sdlCursor = NULL;
	}
	cleanup();

	if ( sdlWindow )
	{
		SDL_DestroyWindow( sdlWindow );
		sdlWindow = NULL;
	}
}

void ConsoleViewSDL_t::setBgColor( QColor &c )
{
	if ( bgColor )
	{
		*bgColor = c;
	}
}

void ConsoleViewSDL_t::setVsyncEnable( bool ena )
{
	if ( vsyncEnabled != ena )
	{
		vsyncEnabled = ena;

		reset();
	}
}

QImage ConsoleViewSDL_t::getFrameImage(void)
{
	if (!nes_shm)
		return QImage();
	return copyLocalBufferToImage(localBuf, localBufSize,
		nes_shm->video.ncol, nes_shm->video.nrow);
}

void ConsoleViewSDL_t::setLinearFilterEnable( bool ena )
{
   if ( ena != linearFilter )
   {
      linearFilter = ena;

	   reset();
   }
}

void ConsoleViewSDL_t::setScaleXY( double xs, double ys )
{
	xscale = xs;
	yscale = ys;

	if ( forceAspect )
	{
		if ( xscale < yscale )
		{
			yscale = xscale;
		}
		else 
		{
			xscale = yscale;
		}
	}
}

void ConsoleViewSDL_t::setAspectXY( double x, double y )
{
	aspectX = x;
	aspectY = y;

	aspectRatio = aspectY / aspectX;
}

void ConsoleViewSDL_t::getAspectXY( double &x, double &y )
{
	x = aspectX;
	y = aspectY;
}

double ConsoleViewSDL_t::getAspectRatio(void)
{
	return aspectRatio;
}

void ConsoleViewSDL_t::transfer2LocalBuffer(void)
{
	int i=0, hq = 0, bufIdx;
	int numPixels = nes_shm->video.ncol * nes_shm->video.nrow;
	unsigned int cpSize = numPixels * 4;
 	uint8_t *src, *dest;

	bufIdx = nes_shm->pixBufIdx-1;

	if ( bufIdx < 0 )
	{
		bufIdx = NES_VIDEO_BUFLEN-1;
	}
	if ( cpSize > localBufSize )
	{
		cpSize = localBufSize;
	}
	src  = (uint8_t*)nes_shm->pixbuf[bufIdx];
	dest = (uint8_t*)localBuf;

	hq = (nes_shm->video.preScaler == 1) || (nes_shm->video.preScaler == 4); // hq2x and hq3x

	if ( hq )
	{
		for (i=0; i<numPixels; i++)
		{
			dest[3] = 0xFF;
			dest[1] = src[1];
			dest[2] = src[2];
			dest[0] = src[0];

			src += 4; dest += 4;
		}
	}
	else
	{
		copyPixels32( dest, src, cpSize, alphaMask);
	}
}

int ConsoleViewSDL_t::init(void)
{
	WId windowHandle;

	if ( linearFilter )
	{
	    SDL_SetHint( SDL_HINT_RENDER_SCALE_QUALITY, "1" );
	}
	else
	{
	    SDL_SetHint( SDL_HINT_RENDER_SCALE_QUALITY, "0" );
	}

	if ( SDL_WasInit(SDL_INIT_VIDEO) == 0 )
	{
		if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) 
		{
			printf("[SDL] Failed to initialize video subsystem.\n");
			return -1;
		}
		else
		{
			printf("Initialized SDL Video Subsystem\n");
		}
	}
	else
	{
		printf("SDL Video Subsystem is Initialized\n");
	}

	for (int i=0; i<SDL_GetNumVideoDrivers(); i++)
	{
		printf("SDL Video Driver %i: %s\n", i, SDL_GetVideoDriver(i) );
	}
	printf("Using Video Driver: %s \n", SDL_GetCurrentVideoDriver() );

	windowHandle = this->winId();

	if (sdlWindow == NULL) 
	{
		sdlWindow = SDL_CreateWindowFrom( (void*)windowHandle);
	}

	if (sdlWindow == NULL) 
	{
		printf("[SDL] Failed to create window from handle.\n");
		return -1;
	}

	SDL_ShowWindow( sdlWindow );

	//if ( vsyncEnabled )
	//{
	//	printf("Vsync Enabled\n");
	//}
	uint32_t baseFlags = vsyncEnabled ? SDL_RENDERER_PRESENTVSYNC : 0;

	sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, baseFlags | SDL_RENDERER_ACCELERATED);

	if (sdlRenderer == NULL) 
	{
		printf("[SDL] Failed to create accelerated renderer.\n");

		printf("[SDL] Attempting to create software renderer...\n");

		sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, baseFlags | SDL_RENDERER_SOFTWARE);

		if (sdlRenderer == NULL)
	  	{
			printf("[SDL] Failed to create software renderer.\n");
			return -1;
		}		
	}

	if ( SDL_GetRendererOutputSize( sdlRenderer, &sdlRendW, &sdlRendH ) != 0 )
	{
		fprintf(stderr, "[SDL] Failed to get renderer output size: %s\n", SDL_GetError());
		return -1;
	}

	printf("[SDL] Renderer Output Size: %i x %i \n", sdlRendW, sdlRendH );

	sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, nes_shm->video.ncol, nes_shm->video.nrow);

	if (sdlTexture == NULL) 
	{
		printf("[SDL] Failed to create texture: %i x %i", nes_shm->video.ncol, nes_shm->video.nrow );
		return -1;
	}

	return 0;
}

QString ConsoleViewSDL_t::driverInfo(void)
{
	SDL_version ver;
	SDL_GetVersion( &ver );

	QString info = QStringLiteral("SDL %1.%2.%3").arg( ver.major ).arg( ver.minor ).arg( ver.patch );

	SDL_RendererInfo rinfo;
	if ( sdlRenderer && (SDL_GetRendererInfo( sdlRenderer, &rinfo ) == 0) )
	{
		info += QStringLiteral(", %1 renderer").arg( QString::fromUtf8( rinfo.name ) );
	}
	const char *videoDriver = SDL_GetCurrentVideoDriver();
	if ( videoDriver )
	{
		info += QStringLiteral(", %1 video").arg( QString::fromUtf8( videoDriver ) );
	}
	return info;
}

void ConsoleViewSDL_t::cleanup(void)
{
	if (overlayTexture)
	{
		SDL_DestroyTexture(overlayTexture);
		overlayTexture = NULL;
		overlayTexW = 0;
		overlayTexH = 0;
		ConsoleTextOverlay::instance()->invalidate();
	}
	if (sdlTexture) 
	{
		SDL_DestroyTexture(sdlTexture);
		sdlTexture = NULL;		
	}
	if (sdlRenderer) 
	{
		SDL_DestroyRenderer(sdlRenderer);
		sdlRenderer = NULL;
	}
	if ( sdlWindow )
	{
		SDL_DestroyWindow( sdlWindow );
		sdlWindow = NULL;
	}
}

void ConsoleViewSDL_t::reset(void)
{
	cleanup();
	if ( init() == 0 )
  	{
	
	}
  	else 
	{
		cleanup();
	}
}

void ConsoleViewSDL_t::setCursor(const QCursor &c)
{
	QImage pm;
	SDL_Surface *s;

	pm = c.pixmap().toImage();

	if (pm.format() != QImage::Format_ARGB32)
	{
		//printf("Coverting Image to ARGB32\n");
		pm = pm.convertToFormat(QImage::Format_ARGB32);
	}

	// QImage stores each pixel in ARGB format
	// Mask appropriately for the endianness
	#if SDL_BYTEORDER == SDL_BIG_ENDIAN
	    Uint32 amask = 0x000000ff;
	    Uint32 rmask = 0x0000ff00;
	    Uint32 gmask = 0x00ff0000;
	    Uint32 bmask = 0xff000000;
	#else
	    Uint32 amask = 0xff000000;
	    Uint32 rmask = 0x00ff0000;
	    Uint32 gmask = 0x0000ff00;
	    Uint32 bmask = 0x000000ff;
	#endif

	s = SDL_CreateRGBSurfaceFrom((void*)pm.constBits(),
		pm.width(), pm.height(), pm.depth(), pm.bytesPerLine(),
			rmask, gmask, bmask, amask);

	if ( s == NULL )
	{
		printf("Error: Failed to create SDL Surface for Icon\n");
		return;
	}

	if ( sdlCursor )
	{
		SDL_FreeCursor(sdlCursor); sdlCursor = NULL;
	}

	sdlCursor = SDL_CreateColorCursor( s, c.hotSpot().x(), c.hotSpot().y() );

	if ( sdlCursor == NULL )
	{
		printf("SDL Cursor Failed: %s\n", SDL_GetError() );
	}
	else
	{
		//printf("SDL Cursor Initialized at (%i,%i)\n", c.hotSpot().x(), c.hotSpot().y() );
		SDL_SetCursor(sdlCursor);
		SDL_ShowCursor( SDL_ENABLE );
	}

	QWidget::setCursor(c);
}

void ConsoleViewSDL_t::setCursor( Qt::CursorShape s )
{
	SDL_SystemCursor sdlSysCursor;

	switch ( s )
	{
		default:
		case Qt::ArrowCursor:
			sdlSysCursor = SDL_SYSTEM_CURSOR_ARROW;
		break;
		case Qt::BlankCursor:
			sdlSysCursor = SDL_SYSTEM_CURSOR_ARROW;
		break;
		case Qt::CrossCursor:
			sdlSysCursor = SDL_SYSTEM_CURSOR_CROSSHAIR;
		break;
	}

	if ( sdlCursor )
	{
		SDL_FreeCursor(sdlCursor); sdlCursor = NULL;
	}

	sdlCursor = SDL_CreateSystemCursor( sdlSysCursor );

	if ( sdlCursor == NULL )
	{
		printf("SDL Cursor Failed: %s\n", SDL_GetError() );
	}
	else
	{
		//printf("SDL System Cursor Initialized\n");
		SDL_SetCursor(sdlCursor);
	}

	SDL_ShowCursor( (s == Qt::BlankCursor) ? SDL_DISABLE : SDL_ENABLE );

	QWidget::setCursor(s);
}

void ConsoleViewSDL_t::showEvent(QShowEvent *event)
{
	//printf("SDL Show: %i x %i \n", width(), height() );

	//view_width  = width();
	//view_height = height();

	//gui_draw_area_width = view_width;
	//gui_draw_area_height = view_height;

	//reset();
}

void ConsoleViewSDL_t::resizeEvent(QResizeEvent *event)
{
	FCEU_PROFILE_FUNC("Viewer SDL resizeEvent");
	QSize s;

	s = event->size();
	view_width  = s.width();
	view_height = s.height();
	printf("SDL Resize: %i x %i \n", view_width, view_height);

	gui_draw_area_width = view_width;
	gui_draw_area_height = view_height;

	reset();
}

void ConsoleViewSDL_t::mousePressEvent(QMouseEvent * event)
{
	//printf("Mouse Button Press: (%i,%i) %x  %x\n", 
	//		event->pos().x(), event->pos().y(), event->button(), event->buttons() );

	mouseButtonMask = event->buttons();
}

void ConsoleViewSDL_t::mouseReleaseEvent(QMouseEvent * event)
{
	//printf("Mouse Button Release: (%i,%i) %x  %x\n", 
	//		event->pos().x(), event->pos().y(), event->button(), event->buttons() );

	mouseButtonMask = event->buttons();
}

bool ConsoleViewSDL_t::getMouseButtonState( unsigned int btn )
{
	bool isPressed = false;

	if ( mouseButtonMask & btn )
	{
		isPressed = true;
	}
	else
	{	// Check SDL mouse state just in case SDL is intercepting 
		// mouse events from window system causing Qt not to see them.
		int x, y;
        	uint32_t b;
		b = SDL_GetMouseState( &x, &y);
		
		if ( btn & Qt::LeftButton )
		{
			if ( b & SDL_BUTTON(SDL_BUTTON_LEFT) )
			{
				isPressed = true;
			}
		}

		if ( btn & Qt::RightButton )
		{
			if ( b & SDL_BUTTON(SDL_BUTTON_RIGHT) )
			{
				isPressed = true;
			}
		}

		if ( btn & Qt::MiddleButton )
		{
			if ( b & SDL_BUTTON(SDL_BUTTON_MIDDLE) )
			{
				isPressed = true;
			}
		}
	}
	return isPressed;
}

void  ConsoleViewSDL_t::getNormalizedCursorPos( double &x, double &y )
{
	QPoint cursor;

	cursor = QCursor::pos();

	//printf("Global Cursor (%i,%i) \n", cursor.x(), cursor.y() );

	cursor = mapFromGlobal( cursor );

	//printf("Window Cursor (%i,%i) \n", cursor.x(), cursor.y() );

	x = (double)(cursor.x() - sx) / (double)rw;
	y = (double)(cursor.y() - sy) / (double)rh;

	if ( x < 0.0 )
	{
		x = 0.0;
	}
	else if ( x > 1.0 )
	{
		x = 1.0;
	}
	if ( y < 0.0 )
	{
		y = 0.0;
	}
	else if ( y > 1.0 )
	{
		y = 1.0;
	}
	//printf("Normalized Cursor (%f,%f) \n", x, y );
}

void ConsoleViewSDL_t::queueRedraw(void)
{
	if (!drawTimer->isActive())
	{
		render();
	}
}

void ConsoleViewSDL_t::onDrawSignal(void)
{
	render();
}

void ConsoleViewSDL_t::render(void)
{
	FCEU_PROFILE_FUNC("Viewer SDL render");
	int nesWidth  = GL_NES_WIDTH;
	int nesHeight = GL_NES_HEIGHT;
	float ixScale = 1.0;
	float iyScale = 1.0;

	if ( nes_shm != NULL )
	{
		nesWidth  = nes_shm->video.ncol;
		nesHeight = nes_shm->video.nrow;
		ixScale   = (float)nes_shm->video.xscale;
		iyScale   = (float)nes_shm->video.yscale;
	}
	//printf(" %i x %i \n", nesWidth, nesHeight );
	float xscaleTmp = (float)view_width  / (float)nesWidth;
	float yscaleTmp = (float)view_height / (float)nesHeight;

	xscaleTmp *= ixScale;
	yscaleTmp *= iyScale;

	if ( forceAspect )
	{
		if ( xscaleTmp < yscaleTmp )
		{
			yscaleTmp = xscaleTmp;
		}
		else 
		{
			xscaleTmp = yscaleTmp;
		}
	}

	if ( autoScaleEna )
	{
		xscale = xscaleTmp;
		yscale = yscaleTmp;
	}
	else
	{
		if ( xscaleTmp > xscale )
		{
			xscaleTmp = xscale;
		}
		if ( yscaleTmp > yscale )
		{
			yscaleTmp = yscale;
		}
	}

	rw=(int)(nesWidth*xscaleTmp/ixScale);
	rh=(int)(nesHeight*yscaleTmp/iyScale);

	if ( forceAspect )
	{
		int iw, ih, ax, ay;

		ax = (int)(aspectX+0.50);
		ay = (int)(aspectY+0.50);

		iw = rw * ay;
		ih = rh * ax;
		
		if ( iw > ih )
		{
			rh = (rw * ay) / ax;
		}
		else
		{
			rw = (rh * ax) / ay;
		}

		if ( rw > view_width )
		{
			rw = view_width;
			rh = (rw * ay) / ax;
		}

		if ( rh > view_height )
		{
			rh = view_height;
			rw = (rh * ax) / ay;
		}
	}

	if ( rw > view_width ) rw = view_width;
	if ( rh > view_height) rh = view_height;

	sx=(view_width-rw)/2;   
	sy=(view_height-rh)/2;

	if ( (sdlRenderer == NULL) || (sdlTexture == NULL) )
  	{
		return;
	}

	// Qt geometry and mouse coordinates are logical pixels; SDL renders to the
	// output in physical pixels, which can change when the window moves screens.
	if ( SDL_GetRendererOutputSize( sdlRenderer, &sdlRendW, &sdlRendH ) != 0 )
	{
		fprintf(stderr, "[SDL] Failed to get renderer output size: %s\n", SDL_GetError());
		return;
	}
	if ( view_width <= 0 || view_height <= 0 || sdlRendW <= 0 || sdlRendH <= 0 )
	{
		return;
	}
	if ( SDL_RenderSetScale( sdlRenderer, (float)sdlRendW / view_width,
		(float)sdlRendH / view_height ) != 0 )
	{
		fprintf(stderr, "[SDL] Failed to set renderer scale: %s\n", SDL_GetError());
		return;
	}

	if ( bgColor )
	{
		SDL_SetRenderDrawColor( sdlRenderer, bgColor->red(), bgColor->green(), bgColor->blue(), 255 );
	}
	else
	{
		SDL_SetRenderDrawColor( sdlRenderer, 0, 0, 0, 255 );
	}
	SDL_RenderClear(sdlRenderer);

	uint8_t *textureBuffer;
	int rowPitch;
	SDL_LockTexture( sdlTexture, nullptr, (void**)&textureBuffer, &rowPitch);
	{
		memcpy( textureBuffer, localBuf, nesWidth*nesHeight*sizeof(uint32_t) );
	}
	SDL_UnlockTexture(sdlTexture);

	SDL_Rect source = {0, 0, nesWidth, nesHeight };
	SDL_Rect dest = { sx, sy, rw, rh };
	SDL_RenderCopy(sdlRenderer, sdlTexture, &source, &dest);

	// Text overlay is laid out over the whole surface, including outside of the image
	{
		FCEU_PROFILE_FUNC("Viewer SDL text overlay");

		const ConsoleTextOverlay::Layer &layer = ConsoleTextOverlay::instance()->render(
			QSize(view_width, view_height), 1.0, QRect(sx, sy, rw, rh));

		if ( layer.pixels && (layer.width > 0) && (layer.height > 0) )
		{
			bool fullUpload = false;

			if ( !overlayTexture || (overlayTexW != layer.width) || (overlayTexH != layer.height) )
			{
				if ( overlayTexture )
				{
					SDL_DestroyTexture(overlayTexture);
				}
				overlayTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888,
					SDL_TEXTUREACCESS_STATIC, layer.width, layer.height);
				overlayTexW = layer.width;
				overlayTexH = layer.height;

				if ( overlayTexture )
				{
					SDL_SetTextureBlendMode(overlayTexture, SDL_BLENDMODE_BLEND);
				}
				fullUpload = true;
			}

			// Only the text rectangles are ever drawn, so only those need to be uploaded
			if ( overlayTexture && (fullUpload || layer.changed) )
			{
				for ( const QRect &r : layer.textRects )
				{
					const SDL_Rect sr = { r.x(), r.y(), r.width(), r.height() };

					SDL_UpdateTexture(overlayTexture, &sr,
						layer.pixels + ((size_t)r.y() * layer.width) + r.x(), layer.width * (int)sizeof(uint32_t));
				}
			}

			if ( overlayTexture )
			{
				for ( const QRect &r : layer.textRects )
				{
					const SDL_Rect sr = { r.x(), r.y(), r.width(), r.height() };

					SDL_RenderCopy(sdlRenderer, overlayTexture, &sr, &sr);
				}
			}
		}
	}

	SDL_RenderPresent(sdlRenderer);

	videoBufferSwapMark();

	// Schedule draw timing inline with vsync
	drawTimer->start();

	nes_shm->render_count++;
	videoFramePresentMark();
}
