/* FCE Ultra - NES/Famicom Emulator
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
// ConsoleViewerRhi.cpp
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include <QByteArray>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QPlatformSurfaceEvent>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindow>

#include <rhi/qrhi.h>

#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#define FCEUX_RHI_VULKAN 1
#include <QVulkanInstance>
#endif

#include "../../profiler.h"

#include "Qt/nes_shm.h"
#include "Qt/throttle.h"
#include "Qt/VsyncMonitor.h"
#include "Qt/fceuWrapper.h"
#include "Qt/ConsoleViewerRhi.h"
#include "Qt/GLRedrawPacing.h"
#include "Qt/ConsoleTextOverlay.h"
#include "Qt/ConsoleUtilities.h"
#include "Qt/ConsoleWindow.h"

extern unsigned int gui_draw_area_width;
extern unsigned int gui_draw_area_height;

// Each vertex is a position in normalized device coordinates (y up) and a texture coordinate
static const int VERTEX_FLOATS = 4;

// Triangle strip over the whole viewport, the top row of the image is at y = 1
static const float frameQuad[] =
{
	-1.0f, -1.0f,   0.0f, 1.0f,
	 1.0f, -1.0f,   1.0f, 1.0f,
	-1.0f,  1.0f,   0.0f, 0.0f,
	 1.0f,  1.0f,   1.0f, 0.0f,
};

static QShader loadShader(const QString &name)
{
	QFile f(name);

	if ( f.open(QIODevice::ReadOnly) )
	{
		return QShader::fromSerialized(f.readAll());
	}
	return QShader();
}
//----------------------------------------------------------------------------
QString ConsoleViewRhi_t::backendName(int backend)
{
	switch (backend)
	{
		case BACKEND_AUTO:   return tr("Auto");
		case BACKEND_OPENGL: return QStringLiteral("OpenGL");
		case BACKEND_VULKAN: return QStringLiteral("Vulkan");
		case BACKEND_D3D11:  return QStringLiteral("Direct3D 11");
		case BACKEND_D3D12:  return QStringLiteral("Direct3D 12");
		case BACKEND_METAL:  return QStringLiteral("Metal");
		case BACKEND_NULL:   return tr("Null (no output)");
		default: break;
	}
	return QString();
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::backendSupported(int backend)
{
	switch (backend)
	{
		case BACKEND_AUTO:
		case BACKEND_NULL:
			return true;
		case BACKEND_OPENGL:
			return QT_CONFIG(opengl);
		case BACKEND_VULKAN:
#ifdef FCEUX_RHI_VULKAN
			return true;
#else
			return false;
#endif
		case BACKEND_D3D11:
		case BACKEND_D3D12:
#ifdef Q_OS_WIN
			return true;
#else
			return false;
#endif
		case BACKEND_METAL:
			return QT_CONFIG(metal);
		default:
			break;
	}
	return false;
}
//----------------------------------------------------------------------------
int ConsoleViewRhi_t::resolveBackend(int backend)
{
	if ( backend != BACKEND_AUTO )
	{
		return backend;
	}
#if defined(Q_OS_DARWIN)
	return BACKEND_METAL;
#elif defined(Q_OS_WIN)
	return BACKEND_D3D11;
#else
	return BACKEND_OPENGL;
#endif
}
//----------------------------------------------------------------------------
#ifdef FCEUX_RHI_VULKAN
// Shared by every viewer instance and kept for the lifetime of the program
static QVulkanInstance *rhiVulkanInstance(void)
{
	static QVulkanInstance inst;
	static const bool created = []()
	{
		inst.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
		return inst.create();
	}();

	return created ? &inst : nullptr;
}
//----------------------------------------------------------------------------
#endif
static bool probeBackend(int backend)
{
	switch (backend)
	{
		case ConsoleViewRhi_t::BACKEND_NULL:
		{
			QRhiNullInitParams params;
			return QRhi::probe(QRhi::Null, &params);
		}
#if QT_CONFIG(opengl)
		case ConsoleViewRhi_t::BACKEND_OPENGL:
		{
			QRhiGles2InitParams params;
			params.fallbackSurface = QRhiGles2InitParams::newFallbackSurface();
			const bool ok = QRhi::probe(QRhi::OpenGLES2, &params);
			delete params.fallbackSurface;
			return ok;
		}
#endif
#ifdef FCEUX_RHI_VULKAN
		case ConsoleViewRhi_t::BACKEND_VULKAN:
		{
			QRhiVulkanInitParams params;
			params.inst = rhiVulkanInstance();
			return (params.inst != nullptr) && QRhi::probe(QRhi::Vulkan, &params);
		}
#endif
#ifdef Q_OS_WIN
		case ConsoleViewRhi_t::BACKEND_D3D11:
		{
			QRhiD3D11InitParams params;
			return QRhi::probe(QRhi::D3D11, &params);
		}
		case ConsoleViewRhi_t::BACKEND_D3D12:
		{
			QRhiD3D12InitParams params;
			return QRhi::probe(QRhi::D3D12, &params);
		}
#endif
#if QT_CONFIG(metal)
		case ConsoleViewRhi_t::BACKEND_METAL:
		{
			QRhiMetalInitParams params;
			return QRhi::probe(QRhi::Metal, &params);
		}
#endif
		default:
			break;
	}
	return false;
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::backendAvailable(int backend)
{
	static int probed[BACKEND_COUNT] = { -1, -1, -1, -1, -1, -1, -1 };

	if ( !backendSupported(backend) )
	{
		return false;
	}
	backend = resolveBackend(backend);

	if ( probed[backend] < 0 )
	{
		probed[backend] = probeBackend(backend) ? 1 : 0;

		printf("QRhi %s backend probe: %s\n", qPrintable(backendName(backend)),
			probed[backend] ? "available" : "not available");
	}
	return probed[backend] != 0;
}
//----------------------------------------------------------------------------
// Native child window that the swap chain presents to. Input is handed to the
// widget tree, since the console window handles keys and the context menu.
class ConsoleRhiWindow_t : public QWindow
{
	public:
		ConsoleRhiWindow_t(ConsoleViewRhi_t *v) : view(v)
		{
			setFlag(Qt::WindowDoesNotAcceptFocus);
		}

		ConsoleViewRhi_t *view;

	protected:
		void exposeEvent(QExposeEvent *event) override
		{
			QWindow::exposeEvent(event);

			if ( view && isExposed() )
			{
				view->windowExposed();
			}
		}

		void resizeEvent(QResizeEvent *event) override
		{
			QWindow::resizeEvent(event);

			if ( view && isExposed() )
			{
				view->windowExposed();
			}
		}

		bool event(QEvent *e) override
		{
			if ( (e->type() == QEvent::PlatformSurface) && view &&
				(static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
					QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) )
			{
				view->releaseSwapChain();
			}
			return QWindow::event(e);
		}

		void mousePressEvent(QMouseEvent *event) override
		{
			if ( view == nullptr )
			{
				return;
			}
			view->mouseButtonMask = event->buttons();

			if ( event->button() == Qt::RightButton )
			{
				const QPoint global = event->globalPosition().toPoint();
				QContextMenuEvent menuEvent( QContextMenuEvent::Mouse, view->mapFromGlobal(global),
					global, event->modifiers() );

				QCoreApplication::sendEvent( view, &menuEvent );
			}
			event->accept();
		}

		void mouseReleaseEvent(QMouseEvent *event) override
		{
			if ( view )
			{
				view->mouseButtonMask = event->buttons();
			}
			event->accept();
		}

		void keyPressEvent(QKeyEvent *event) override
		{
			if ( view )
			{
				QCoreApplication::sendEvent( view, event );
			}
		}

		void keyReleaseEvent(QKeyEvent *event) override
		{
			if ( view )
			{
				QCoreApplication::sendEvent( view, event );
			}
		}
};
//----------------------------------------------------------------------------
ConsoleViewRhi_t::ConsoleViewRhi_t(QWidget *parent)
	: QWidget( parent )
{
	consoleWin_t *win = qobject_cast <consoleWin_t*>(parent);

	backendId    = BACKEND_AUTO;
	vsyncEnabled = true;
	devPixRatio  = 1.0;
	aspectRatio  = 1.0;
	aspectX      = 1.0;
	aspectY      = 1.0;
	xscale       = 2.0;
	yscale       = 2.0;
	linearFilter = false;
	forceAspect  = true;
	autoScaleEna = true;
	mouseButtonMask = 0;
	bgColor = nullptr;

	if ( win )
	{
		bgColor = win->getVideoBgColorPtr();
		bgColor->setRgb( 0, 0, 0 );
	}
	setMinimumWidth( 256 );
	setMinimumHeight( 224 );
	setFocusPolicy(Qt::StrongFocus);

	drawTimer = new QTimer(this);
	drawTimer->setInterval(14);
	drawTimer->setSingleShot(true);
	drawTimer->setTimerType(Qt::PreciseTimer);
	connect(drawTimer, &QTimer::timeout, this, &ConsoleViewRhi_t::onDrawSignal);

	localBufSize = (4 * GL_NES_WIDTH) * (4 * GL_NES_HEIGHT) * sizeof(uint32_t);

	localBuf = (uint32_t*)malloc( localBufSize );

	if ( localBuf )
	{
		memset32( localBuf, alphaMask, localBufSize );
	}

	if ( g_config )
	{
		int opt = 0;
		g_config->getOption("SDL.OpenGLip", &opt );

		linearFilter = (opt) ? true : false;

		opt = 1;
		g_config->getOption ("SDL.AutoScale", &opt);

		autoScaleEna = (opt) ? true : false;

		g_config->getOption("SDL.XScale", &xscale);
		g_config->getOption("SDL.YScale", &yscale);

		g_config->getOption ("SDL.ForceAspect", &forceAspect);

		g_config->getOption ("SDL.VideoVsync", &vsyncEnabled);

		if ( bgColor )
		{
			fceuLoadConfigColor( "SDL.VideoBgColor", bgColor );
		}
		opt = BACKEND_AUTO;
		g_config->getOption ("SDL.RhiBackend", &opt);

		backendId = opt;
	}
	if ( !backendSupported(backendId) )
	{
		backendId = BACKEND_AUTO;
	}
	backendId = resolveBackend(backendId);

	QVBoxLayout *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);

	createSurface();
}
//----------------------------------------------------------------------------
ConsoleViewRhi_t::~ConsoleViewRhi_t(void)
{
	drawTimer->stop();

	destroySurface();

	if ( localBuf )
	{
		free( localBuf ); localBuf = nullptr;
	}
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::createSurface(void)
{
	rhiWindow = new ConsoleRhiWindow_t(this);

	switch (backendId)
	{
		case BACKEND_OPENGL:
		{
			// The swap interval is part of the window format, so changing vsync
			// recreates the window
			QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();

			fmt.setSwapInterval( vsyncEnabled ? 1 : 0 );

			rhiWindow->setSurfaceType(QSurface::OpenGLSurface);
			rhiWindow->setFormat(fmt);
		}
		break;
#ifdef FCEUX_RHI_VULKAN
		case BACKEND_VULKAN:
			rhiWindow->setSurfaceType(QSurface::VulkanSurface);
			rhiWindow->setVulkanInstance(rhiVulkanInstance());
		break;
#endif
		case BACKEND_D3D11:
		case BACKEND_D3D12:
			rhiWindow->setSurfaceType(QSurface::Direct3DSurface);
		break;
		case BACKEND_METAL:
			rhiWindow->setSurfaceType(QSurface::MetalSurface);
		break;
		default:
			rhiWindow->setSurfaceType(QSurface::RasterSurface);
		break;
	}
	windowContainer = QWidget::createWindowContainer(rhiWindow, this);
	windowContainer->setFocusPolicy(Qt::NoFocus);
	windowContainer->setCursor(QWidget::cursor());

	layout()->addWidget(windowContainer);
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::destroySurface(void)
{
	// The swap chain has to go before the native window it presents to
	releaseRhi();

	if ( rhiWindow )
	{
		rhiWindow->view = nullptr;
	}
	delete windowContainer;

	windowContainer = nullptr;
	rhiWindow = nullptr;
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::initRhi(void)
{
	if ( rhi )
	{
		return true;
	}
	QRhi *r = nullptr;

	switch (backendId)
	{
		case BACKEND_NULL:
		{
			QRhiNullInitParams params;
			r = QRhi::create(QRhi::Null, &params);
		}
		break;
#if QT_CONFIG(opengl)
		case BACKEND_OPENGL:
		{
			QRhiGles2InitParams params;

			params.format = rhiWindow->format();
			fallbackSurface.reset( QRhiGles2InitParams::newFallbackSurface(params.format) );
			params.fallbackSurface = fallbackSurface.get();
			r = QRhi::create(QRhi::OpenGLES2, &params);
		}
		break;
#endif
#ifdef FCEUX_RHI_VULKAN
		case BACKEND_VULKAN:
		{
			QRhiVulkanInitParams params;

			params.inst = rhiVulkanInstance();

			if ( params.inst )
			{
				r = QRhi::create(QRhi::Vulkan, &params);
			}
		}
		break;
#endif
#ifdef Q_OS_WIN
		case BACKEND_D3D11:
		{
			QRhiD3D11InitParams params;
			r = QRhi::create(QRhi::D3D11, &params);
		}
		break;
		case BACKEND_D3D12:
		{
			QRhiD3D12InitParams params;
			r = QRhi::create(QRhi::D3D12, &params);
		}
		break;
#endif
#if QT_CONFIG(metal)
		case BACKEND_METAL:
		{
			QRhiMetalInitParams params;
			r = QRhi::create(QRhi::Metal, &params);
		}
		break;
#endif
		default:
		break;
	}

	if ( r == nullptr )
	{
		fallbackSurface.reset();
		return false;
	}
	rhi.reset(r);

	const QRhiDriverInfo info = rhi->driverInfo();

	rhiInfo = QStringLiteral("QRhi %1").arg( QString::fromLatin1( rhi->backendName() ) );

	if ( !info.deviceName.isEmpty() )
	{
		rhiInfo += QStringLiteral(" (%1)").arg( QString::fromUtf8( info.deviceName ) );
	}
	printf("Video Driver: %s\n", qPrintable(rhiInfo) );

	// The surface is presented to once the native window exists (first expose)
	swapChain.reset( rhi->newSwapChain() );
	swapChain->setWindow( rhiWindow );

	if ( !vsyncEnabled )
	{
		swapChain->setFlags( QRhiSwapChain::NoVSync );
	}
	swapChainReady = false;

	return true;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::releaseRhi(void)
{
	releaseResources();

	if ( swapChain )
	{
		swapChain->destroy();
	}
	renderPass.reset();
	swapChain.reset();
	rhi.reset();
	fallbackSurface.reset();

	swapChainReady = false;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::releaseSwapChain(void)
{
	if ( swapChain )
	{
		swapChain->destroy();
	}
	swapChainReady = false;
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::ensureSwapChain(void)
{
	if ( !swapChain || rhiFailed )
	{
		return false;
	}
	const QSize surface = swapChain->surfacePixelSize();

	if ( surface.isEmpty() )
	{
		return false;
	}

	if ( !renderPass )
	{
		renderPass.reset( swapChain->newCompatibleRenderPassDescriptor() );
		swapChain->setRenderPassDescriptor( renderPass.get() );
	}

	if ( !swapChainReady || (swapChain->currentPixelSize() != surface) )
	{
		swapChainReady = swapChain->createOrResize();

		if ( !swapChainReady )
		{
			renderFailed("swap chain creation");
			return false;
		}
	}

	if ( !framePipeline )
	{
		if ( !createResources() )
		{
			releaseResources();
			renderFailed("resource creation");
			return false;
		}
		quadUploadPending = true;
	}
	return true;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::renderFailed(const char *what)
{
	if ( rhiFailed )
	{
		return;
	}
	rhiFailed = true;

	fprintf(stderr, "FCEUX: QRhi %s failed\n", what);

	if ( consoleWindow )
	{
		QMetaObject::invokeMethod( consoleWindow, "rhiRenderFailed", Qt::QueuedConnection );
	}
}
//----------------------------------------------------------------------------
int ConsoleViewRhi_t::init(void)
{
	if ( !initRhi() )
	{
		fprintf(stderr, "FCEUX: QRhi %s initialization failed\n", qPrintable(backendName(backendId)));
		return -1;
	}
	return 0;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::reset(void)
{
	queueRedraw();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::screenChanged( QScreen *screen )
{
	(void)screen;

	// The refresh period is measured per screen
	videoVsyncResetRefresh();

	queueRedraw();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::windowExposed(void)
{
	// Show the current frame right away; a scheduled draw keeps its own timing
	if ( drawTimer->isActive() )
	{
		redrawPending = true;
	}
	else
	{
		renderNow();
	}
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::createResources(void)
{
	QRhi *r = rhi.get();

	const QShader vs = loadShader(QStringLiteral(":/shaders/rhiquad.vert.qsb"));
	const QShader fs = loadShader(QStringLiteral(":/shaders/rhiquad.frag.qsb"));

	if ( !vs.isValid() || !fs.isValid() )
	{
		fprintf(stderr, "FCEUX: QRhi video shaders could not be loaded\n");
		return false;
	}

	uniformBuf.reset( r->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64) );

	if ( !uniformBuf->create() )
	{
		return false;
	}

	quadVertexBuf.reset( r->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(frameQuad)) );

	if ( !quadVertexBuf->create() )
	{
		return false;
	}

	nearestSampler.reset( r->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
		QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge) );
	linearSampler.reset( r->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
		QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge) );

	if ( !nearestSampler->create() || !linearSampler->create() )
	{
		return false;
	}

	// Sized to the emulator frame on the first render
	frameTexture.reset( r->newTexture(QRhiTexture::RGBA8, QSize(GL_NES_WIDTH, GL_NES_HEIGHT)) );
	overlayTexture.reset( r->newTexture(QRhiTexture::RGBA8, QSize(1, 1)) );

	if ( !frameTexture->create() || !overlayTexture->create() )
	{
		return false;
	}

	frameBindings.reset( r->newShaderResourceBindings() );
	overlayBindings.reset( r->newShaderResourceBindings() );
	rebuildFrameBindings();

	overlayBindings->setBindings({
		QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, uniformBuf.get()),
		QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
			overlayTexture.get(), nearestSampler.get())
	});

	if ( !frameBindings->create() || !overlayBindings->create() )
	{
		return false;
	}

	QRhiVertexInputLayout inputLayout;
	inputLayout.setBindings({ { VERTEX_FLOATS * sizeof(float) } });
	inputLayout.setAttributes({ { 0, 0, QRhiVertexInputAttribute::Float4, 0 } });

	framePipeline.reset( r->newGraphicsPipeline() );
	framePipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
	framePipeline->setShaderStages({ { QRhiShaderStage::Vertex, vs }, { QRhiShaderStage::Fragment, fs } });
	framePipeline->setVertexInputLayout(inputLayout);
	framePipeline->setShaderResourceBindings(frameBindings.get());
	framePipeline->setRenderPassDescriptor(renderPass.get());

	// Glyph pixels are either fully opaque or fully transparent
	QRhiGraphicsPipeline::TargetBlend blend;
	blend.enable = true;
	blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
	blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
	blend.srcAlpha = QRhiGraphicsPipeline::One;
	blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;

	overlayPipeline.reset( r->newGraphicsPipeline() );
	overlayPipeline->setTopology(QRhiGraphicsPipeline::Triangles);
	overlayPipeline->setShaderStages({ { QRhiShaderStage::Vertex, vs }, { QRhiShaderStage::Fragment, fs } });
	overlayPipeline->setVertexInputLayout(inputLayout);
	overlayPipeline->setShaderResourceBindings(overlayBindings.get());
	overlayPipeline->setRenderPassDescriptor(renderPass.get());
	overlayPipeline->setTargetBlends({ blend });

	if ( !framePipeline->create() || !overlayPipeline->create() )
	{
		return false;
	}
	return true;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::rebuildFrameBindings(void)
{
	frameBindings->setBindings({
		QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, uniformBuf.get()),
		QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
			frameTexture.get(), linearFilter ? linearSampler.get() : nearestSampler.get())
	});
	frameBindingsDirty = false;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::releaseResources(void)
{
	overlayPipeline.reset();
	framePipeline.reset();
	overlayBindings.reset();
	frameBindings.reset();
	overlayVertexBuf.reset();
	overlayTexture.reset();
	frameTexture.reset();
	linearSampler.reset();
	nearestSampler.reset();
	quadVertexBuf.reset();
	uniformBuf.reset();

	overlayVertexCapacity = 0;
	overlayVertexCount = 0;

	// The text has to be uploaded again into the next overlay texture
	ConsoleTextOverlay::instance()->invalidate();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::updateFrameTexture(QRhiResourceUpdateBatch *u)
{
	int w = GL_NES_WIDTH;
	int h = GL_NES_HEIGHT;

	if ( nes_shm && (nes_shm->video.ncol > 0) && (nes_shm->video.nrow > 0) )
	{
		w = nes_shm->video.ncol;
		h = nes_shm->video.nrow;
	}
	const quint32 bytes = (quint32)w * (quint32)h * 4;

	if ( !localBuf || (bytes > localBufSize) )
	{
		return;
	}

	if ( frameTexture->pixelSize() != QSize(w, h) )
	{
		frameTexture->setPixelSize( QSize(w, h) );

		if ( !frameTexture->create() )
		{
			return;
		}
		frameBindingsDirty = true;
	}
	QRhiTextureSubresourceUploadDescription desc( localBuf, bytes );

	u->uploadTexture( frameTexture.get(), QRhiTextureUploadDescription( { 0, 0, desc } ) );
}
//----------------------------------------------------------------------------
// Draws the shared text overlay over the whole surface, including the area outside
// of the emulator image.
void ConsoleViewRhi_t::updateOverlay(QRhiResourceUpdateBatch *u, const QSize &surface, const QRect &image)
{
	FCEU_PROFILE_FUNC("Viewer RHI text overlay");

	const ConsoleTextOverlay::Layer &layer = ConsoleTextOverlay::instance()->render( surface, devPixRatio, image );

	if ( (layer.pixels == nullptr) || (layer.width <= 0) || (layer.height <= 0) )
	{
		overlayVertexCount = 0;
		return;
	}
	const QSize layerSize( layer.width, layer.height );
	bool fullUpload = false;

	if ( overlayTexture->pixelSize() != layerSize )
	{
		overlayTexture->setPixelSize( layerSize );

		if ( !overlayTexture->create() )
		{
			overlayVertexCount = 0;
			return;
		}
		overlayBindings->create();
		fullUpload = true;
	}

	// Only the text rectangles are ever sampled, so only those need to be uploaded
	if ( !fullUpload && !layer.changed )
	{
		return;
	}
	const QRect bounds( QPoint(0, 0), layerSize );
	const quint32 stride = (quint32)layer.width * 4;
	const float sw = (float)layer.width;
	const float sh = (float)layer.height;
	std::vector<QRhiTextureUploadEntry> entries;
	std::vector<float> vertices;

	entries.reserve( layer.textRects.size() );
	vertices.reserve( layer.textRects.size() * 6 * VERTEX_FLOATS );

	for ( const QRect &textRect : layer.textRects )
	{
		const QRect r = textRect.intersected( bounds );

		if ( r.isEmpty() )
		{
			continue;
		}
		const uint32_t *src = layer.pixels + ((size_t)r.y() * layer.width) + r.x();
		const quint32 rowBytes = (quint32)r.width() * 4;
		QByteArray pixels( (qsizetype)rowBytes * r.height(), Qt::Uninitialized );

		// D3D12 copies a full source stride per row, including the last one.
		for (int y = 0; y < r.height(); ++y)
		{
			memcpy( pixels.data() + ((qsizetype)y * rowBytes),
				reinterpret_cast<const char*>(src) + ((size_t)y * stride), rowBytes );
		}
		QRhiTextureSubresourceUploadDescription desc( pixels );
		desc.setSourceSize( r.size() );
		desc.setDestinationTopLeft( r.topLeft() );

		entries.emplace_back( 0, 0, desc );

		const float u1 = (float)r.left() / sw;
		const float v1 = (float)r.top()  / sh;
		const float u2 = (float)(r.right()  + 1) / sw;
		const float v2 = (float)(r.bottom() + 1) / sh;
		const float x1 = (u1 * 2.0f) - 1.0f;
		const float x2 = (u2 * 2.0f) - 1.0f;
		const float y1 = 1.0f - (v1 * 2.0f);
		const float y2 = 1.0f - (v2 * 2.0f);
		const float quad[6][VERTEX_FLOATS] =
		{
			{ x1, y1, u1, v1 }, { x2, y1, u2, v1 }, { x1, y2, u1, v2 },
			{ x2, y1, u2, v1 }, { x2, y2, u2, v2 }, { x1, y2, u1, v2 },
		};
		vertices.insert( vertices.end(), &quad[0][0], &quad[0][0] + (6 * VERTEX_FLOATS) );
	}

	if ( !entries.empty() )
	{
		QRhiTextureUploadDescription desc;

		desc.setEntries( entries.cbegin(), entries.cend() );

		u->uploadTexture( overlayTexture.get(), desc );
	}
	overlayVertexCount = (int)(vertices.size() / VERTEX_FLOATS);

	if ( overlayVertexCount == 0 )
	{
		return;
	}

	if ( overlayVertexCount > overlayVertexCapacity )
	{
		const int capacity = std::max( overlayVertexCount, 6 * 64 );

		overlayVertexBuf.reset( rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer,
			capacity * VERTEX_FLOATS * sizeof(float)) );

		if ( !overlayVertexBuf->create() )
		{
			overlayVertexBuf.reset();
			overlayVertexCapacity = 0;
			overlayVertexCount = 0;
			return;
		}
		overlayVertexCapacity = capacity;
	}
	u->updateDynamicBuffer( overlayVertexBuf.get(), 0, vertices.size() * sizeof(float), vertices.data() );
}
//----------------------------------------------------------------------------
QRect ConsoleViewRhi_t::calcImageRect(int viewWidth, int viewHeight)
{
	int textureWidth  = GL_NES_WIDTH;
	int textureHeight = GL_NES_HEIGHT;
	double ixScale = 1.0;
	double iyScale = 1.0;

	if ( nes_shm && (nes_shm->video.ncol > 0) && (nes_shm->video.nrow > 0) )
	{
		textureWidth  = nes_shm->video.ncol;
		textureHeight = nes_shm->video.nrow;
		ixScale = std::max( 1, nes_shm->video.xscale );
		iyScale = std::max( 1, nes_shm->video.yscale );
	}
	double xscaleTmp = ((double)viewWidth  / (double)textureWidth)  * ixScale;
	double yscaleTmp = ((double)viewHeight / (double)textureHeight) * iyScale;

	if ( forceAspect )
	{
		xscaleTmp = yscaleTmp = std::min( xscaleTmp, yscaleTmp );
	}

	// xscale and yscale are in device independent pixels, like the widget and window
	// sizes that the window sizing code and the config derive from them.
	if ( autoScaleEna )
	{
		xscale = xscaleTmp / devPixRatio;
		yscale = yscaleTmp / devPixRatio;
	}
	else
	{
		xscaleTmp = std::min( xscaleTmp, xscale * devPixRatio );
		yscaleTmp = std::min( yscaleTmp, yscale * devPixRatio );
	}
	int rw = (int)(textureWidth  * xscaleTmp / ixScale);
	int rh = (int)(textureHeight * yscaleTmp / iyScale);

	if ( forceAspect )
	{
		const int ax = std::max( 1, (int)(aspectX + 0.50) );
		const int ay = std::max( 1, (int)(aspectY + 0.50) );

		if ( (rw * ay) > (rh * ax) )
		{
			rh = (rw * ay) / ax;
		}
		else
		{
			rw = (rh * ax) / ay;
		}

		if ( rw > viewWidth )
		{
			rw = viewWidth;
			rh = (rw * ay) / ax;
		}

		if ( rh > viewHeight )
		{
			rh = viewHeight;
			rw = (rh * ax) / ay;
		}
	}
	rw = std::max( 1, std::min( rw, viewWidth  ) );
	rh = std::max( 1, std::min( rh, viewHeight ) );

	return QRect( (viewWidth - rw) / 2, (viewHeight - rh) / 2, rw, rh );
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::renderNow(void)
{
	FCEU_PROFILE_FUNC("Viewer RHI render");

	if ( rendering || !rhiWindow || !rhiWindow->isExposed() || !ensureSwapChain() )
	{
		return;
	}
	rendering = true;
	redrawPending = false;
	lastDrawStart.start();

	QRhi::FrameOpResult result;
	{
		FCEU_PROFILE_FUNC("Viewer RHI begin frame");
		result = rhi->beginFrame( swapChain.get() );

		if ( result == QRhi::FrameOpSwapChainOutOfDate )
		{
			swapChainReady = false;

			if ( ensureSwapChain() )
			{
				result = rhi->beginFrame( swapChain.get() );
			}
		}
	}

	if ( result != QRhi::FrameOpSuccess )
	{
		rendering = false;

		if ( result == QRhi::FrameOpDeviceLost )
		{
			renderFailed("device");
		}
		else if ( !drawTimer->isActive() )
		{
			redrawPending = true;
			drawTimer->start(16);
		}
		return;
	}
	QRhiCommandBuffer *cb = swapChain->currentFrameCommandBuffer();
	QRhiRenderTarget  *rt = swapChain->currentFrameRenderTarget();
	const QSize surface = rt->pixelSize();
	QColor clearColor = bgColor ? *bgColor : QColor(Qt::black);

	clearColor.setAlpha(255);

	devPixRatio = rhiWindow->devicePixelRatio();

	gui_draw_area_width  = surface.width();
	gui_draw_area_height = surface.height();

	imageRect = calcImageRect( surface.width(), surface.height() );

	QRhiResourceUpdateBatch *u = rhi->nextResourceUpdateBatch();

	if ( quadUploadPending )
	{
		u->uploadStaticBuffer( quadVertexBuf.get(), frameQuad );
		quadUploadPending = false;
	}
	u->updateDynamicBuffer( uniformBuf.get(), 0, 64, rhi->clipSpaceCorrMatrix().constData() );

	updateFrameTexture(u);

	if ( frameBindingsDirty )
	{
		rebuildFrameBindings();
		frameBindings->create();
	}
	updateOverlay( u, surface, imageRect );

	cb->beginPass( rt, clearColor, { 1.0f, 0 }, u );

	const QRhiCommandBuffer::VertexInput quadInput( quadVertexBuf.get(), 0 );

	cb->setGraphicsPipeline( framePipeline.get() );
	// Viewports have a bottom-left origin
	cb->setViewport( QRhiViewport( imageRect.x(), surface.height() - imageRect.y() - imageRect.height(),
		imageRect.width(), imageRect.height() ) );
	cb->setShaderResources( frameBindings.get() );
	cb->setVertexInput( 0, 1, &quadInput );
	cb->draw( 4 );

	if ( overlayVertexCount > 0 )
	{
		const QRhiCommandBuffer::VertexInput overlayInput( overlayVertexBuf.get(), 0 );

		cb->setGraphicsPipeline( overlayPipeline.get() );
		cb->setViewport( QRhiViewport( 0, 0, surface.width(), surface.height() ) );
		cb->setShaderResources( overlayBindings.get() );
		cb->setVertexInput( 0, 1, &overlayInput );
		cb->draw( overlayVertexCount );
	}
	cb->endPass();

	{
		FCEU_PROFILE_FUNC("Viewer RHI present");
		result = rhi->endFrame( swapChain.get() );
	}
	rendering = false;

	if ( result == QRhi::FrameOpDeviceLost )
	{
		renderFailed("device");
		return;
	}
	if ( result == QRhi::FrameOpSwapChainOutOfDate )
	{
		swapChainReady = false;
	}

	if ( nes_shm )
	{
		nes_shm->render_count++;
	}
	videoFramePresentMark();

	renderFinished();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setBgColor( QColor &c )
{
	if ( bgColor )
	{
		*bgColor = c;
	}
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setLinearFilterEnable( bool ena )
{
	if ( linearFilter != ena )
	{
		linearFilter = ena;
		frameBindingsDirty = (frameBindings != nullptr);
	}
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setScaleXY( double xs, double ys )
{
	xscale = xs;
	yscale = ys;

	if ( forceAspect )
	{
		xscale = yscale = std::min( xscale, yscale );
	}
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setAspectXY( double x, double y )
{
	aspectX = x;
	aspectY = y;

	aspectRatio = aspectY / aspectX;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::getAspectXY( double &x, double &y )
{
	x = aspectX;
	y = aspectY;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::transfer2LocalBuffer(void)
{
	if ( !localBuf || !nes_shm )
	{
		return;
	}
	int bufIdx = nes_shm->pixBufIdx - 1;

	if ( bufIdx < 0 )
	{
		bufIdx = NES_VIDEO_BUFLEN - 1;
	}
	const int numPixels = nes_shm->video.ncol * nes_shm->video.nrow;
	unsigned int cpSize = numPixels * 4;

	if ( cpSize > localBufSize )
	{
		cpSize = localBufSize;
	}
	uint8_t *src  = (uint8_t*)nes_shm->pixbuf[bufIdx];
	uint8_t *dest = (uint8_t*)localBuf;

	// hq2x and hq3x leave the alpha byte undefined
	if ( (nes_shm->video.preScaler == 1) || (nes_shm->video.preScaler == 4) )
	{
		for (unsigned int i = 0; i < cpSize / 4; i++)
		{
			dest[0] = src[0];
			dest[1] = src[1];
			dest[2] = src[2];
			dest[3] = 0xFF;

			src += 4; dest += 4;
		}
	}
	else
	{
		copyPixels32( dest, src, cpSize, alphaMask );
	}
}
//----------------------------------------------------------------------------
QImage ConsoleViewRhi_t::getFrameImage(void)
{
	if ( !nes_shm )
	{
		return QImage();
	}
	return copyLocalBufferToImage( localBuf, localBufSize,
		nes_shm->video.ncol, nes_shm->video.nrow );
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setCursor(const QCursor &c)
{
	QWidget::setCursor(c);

	if ( windowContainer )
	{
		windowContainer->setCursor(c);
	}
	if ( rhiWindow )
	{
		rhiWindow->setCursor(c);
	}
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setCursor( Qt::CursorShape s )
{
	setCursor( QCursor(s) );
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::setVsyncEnable( bool ena )
{
	if ( vsyncEnabled == ena )
	{
		return;
	}
	vsyncEnabled = ena;

	// The swap chain flags and the OpenGL swap interval are fixed at creation
	drawTimer->stop();
	destroySurface();
	createSurface();

	if ( !initRhi() )
	{
		renderFailed("initialization");
		return;
	}
	videoVsyncResetRefresh();
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::getMouseButtonState( unsigned int btn )
{
	return (mouseButtonMask & btn) ? true : false;
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::getNormalizedCursorPos( double &x, double &y )
{
	const QPoint cursor = mapFromGlobal( QCursor::pos() );

	if ( imageRect.isEmpty() )
	{
		x = y = 0.0;
		return;
	}
	// The cursor is in device independent pixels and the image rectangle in device pixels
	x = ((double)cursor.x() * devPixRatio - (double)imageRect.x()) / (double)imageRect.width();
	y = ((double)cursor.y() * devPixRatio - (double)imageRect.y()) / (double)imageRect.height();

	x = std::clamp( x, 0.0, 1.0 );
	y = std::clamp( y, 0.0, 1.0 );
}
//----------------------------------------------------------------------------
bool ConsoleViewRhi_t::vblankMonitorPaced(void) const
{
	return (getTimingMode() == TIMING_MECH_VSYNC) && vsyncMonitorActive();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::renderFinished(void)
{
	if ( vblankMonitorPaced() )
	{
		// The vblank monitor thread paces the emulation and the draw was started shortly
		// before the vblank. Under the desktop compositor the present can return before
		// the frame is shown, so wait for that vblank to keep the timing on the display.
		if ( vsyncEnabled )
		{
			FCEU_PROFILE_FUNC("Viewer RHI wait vblank");
			vsyncMonitorWaitPresent();
		}
		videoBufferSwapMark();
		return;
	}
	videoBufferSwapMark();

	int interval = 14;

	// Presents are only display paced when vsync is enabled
	if ( vsyncEnabled )
	{
		videoVsyncSignalPost();

		if ( getTimingMode() == TIMING_MECH_VSYNC )
		{
			// Start the next draw shortly before the predicted vblank so the present
			// blocks the GUI thread only briefly. Draw immediately while the
			// refresh period is unknown so every present lands on its own vblank.
			const double period = videoVsyncRefreshPeriod();

			if ( period > 0.0 )
			{
				const double margin = (period * 0.5 < 0.004) ? (period * 0.5) : 0.004;

				interval = (int)( (period - margin) * 1000.0 );
			}
			else
			{
				interval = 0;
			}
		}
	}

	if ( (getTimingMode() != TIMING_MECH_VSYNC) && lastDrawStart.isValid() )
	{
		interval = glRedrawDelayMs( lastDrawStart.nsecsElapsed() );
	}
	drawTimer->start(interval);
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::queueRedraw(void)
{
	FCEU_PROFILE_FUNC("Viewer RHI queueRedraw");
	if ( vblankMonitorPaced() && isVisible() )
	{
		// A draw already scheduled for this vblank shows the newest frame
		if ( drawTimer->isActive() )
		{
			return;
		}
		// Leave the GUI thread free for other events until shortly before the vblank
		const int delay = vsyncMonitorDrawDelayMs();

		if ( delay > 0 )
		{
			drawTimer->start(delay);
		}
		else
		{
			drawNow();
		}
		return;
	}
	if ( drawTimer->isActive() )
	{
		redrawPending = true;
		return;
	}
	injectDrawLoad();
	renderNow();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::drawNow(void)
{
	FCEU_PROFILE_FUNC("Viewer RHI draw now");
	injectDrawLoad();
	vsyncMonitorDrawBegin();
	renderNow();
}
//----------------------------------------------------------------------------
void ConsoleViewRhi_t::onDrawSignal(void)
{
	FCEU_PROFILE_FUNC("Viewer RHI draw timer");
	if ( vblankMonitorPaced() && isVisible() )
	{
		drawNow();
		return;
	}
	// Without vsync the present does not block, so the timer only limits the draw
	// rate. Redrawing without a new frame would show it twice.
	if ( !vsyncEnabled && !redrawPending )
	{
		return;
	}
	injectDrawLoad();
	renderNow();
}
