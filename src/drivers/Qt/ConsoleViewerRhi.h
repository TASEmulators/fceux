// ConsoleViewerRhi.h
//
// Video driver based on QRhi (Qt 6.7 or newer). The graphics API is chosen from the
// SDL.RhiBackend option. The view renders into a native child window through its own
// QRhi and swap chain, so it does not depend on the top-level window composition and
// can present with or without vsync.

#pragma once

#include <stdint.h>

#include <memory>

#include <QColor>
#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "Qt/ConsoleViewerInterface.h"

class QRhi;
class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderPassDescriptor;
class QRhiResourceUpdateBatch;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiSwapChain;
class QRhiTexture;
class QScreen;
class QOffscreenSurface;
class ConsoleRhiWindow_t;

class ConsoleViewRhi_t : public QWidget, public ConsoleViewerBase
{
	Q_OBJECT

	public:
		// Graphics API ids as stored in SDL.RhiBackend
		enum Backend
		{
			BACKEND_AUTO = 0,
			BACKEND_OPENGL,
			BACKEND_VULKAN,
			BACKEND_D3D11,
			BACKEND_D3D12,
			BACKEND_METAL,
			BACKEND_NULL,
			BACKEND_COUNT
		};

		static QString backendName(int backend);
		// True when this build and platform can use the backend at all
		static bool backendSupported(int backend);
		// True when the backend can be initialized on this machine. Probed once per backend.
		static bool backendAvailable(int backend);
		// Maps BACKEND_AUTO to the platform default
		static int  resolveBackend(int backend);

		ConsoleViewRhi_t(QWidget *parent = nullptr);
		~ConsoleViewRhi_t(void) override;

		int  init(void) override;
		QString driverInfo(void) override { return rhiInfo; }
		void reset(void) override;
		void queueRedraw(void) override;
		int  driver(void) override { return VIDEO_DRIVER_QRHI; }
		int  backend(void) const { return backendId; }

		void transfer2LocalBuffer(void) override;
		QImage getFrameImage(void) override;

		void setVsyncEnable( bool ena ) override;
		void setLinearFilterEnable( bool ena ) override;

		bool   getForceAspectOpt(void) override { return forceAspect; }
		void   setForceAspectOpt( bool val ) override { forceAspect = val; }
		bool   getAutoScaleOpt(void) override { return autoScaleEna; }
		void   setAutoScaleOpt( bool val ) override { autoScaleEna = val; }
		double getScaleX(void) override { return xscale; }
		double getScaleY(void) override { return yscale; }
		void   setScaleXY( double xs, double ys ) override;
		void   getNormalizedCursorPos( double &x, double &y ) override;
		bool   getMouseButtonState( unsigned int btn ) override;
		void   setAspectXY( double x, double y ) override;
		void   getAspectXY( double &x, double &y ) override;
		double getAspectRatio(void) override { return aspectRatio; }

		void   screenChanged(QScreen *scr);
		void   setBgColor( QColor &c ) override;
		void   setCursor(const QCursor &c) override;
		void   setCursor( Qt::CursorShape s ) override;

		QSize   size(void) override { return QWidget::size(); }
		QCursor cursor(void) override { return QWidget::cursor(); }
		void    setMinimumSize(const QSize &s) override { QWidget::setMinimumSize(s); }
		void    setMaximumSize(const QSize &s) override { QWidget::setMaximumSize(s); }

	private:
		friend class ConsoleRhiWindow_t;

		void  createSurface(void);
		void  destroySurface(void);
		bool  initRhi(void);
		void  releaseRhi(void);
		void  releaseSwapChain(void);
		bool  ensureSwapChain(void);
		void  windowExposed(void);
		void  renderFailed(const char *what);
		void  renderNow(void);
		void  releaseResources(void);
		QRect calcImageRect(int viewWidth, int viewHeight);
		bool  createResources(void);
		void  rebuildFrameBindings(void);
		void  updateFrameTexture(QRhiResourceUpdateBatch *u);
		void  updateOverlay(QRhiResourceUpdateBatch *u, const QSize &surface, const QRect &image);
		bool  vblankMonitorPaced(void) const;
		void  drawNow(void);

		int     backendId;
		QString rhiInfo;
		bool    vsyncEnabled;
		bool    rendering = false;
		bool    rhiFailed = false;
		ConsoleRhiWindow_t *rhiWindow = nullptr;
		QWidget *windowContainer = nullptr;
		double  devPixRatio;
		double  aspectRatio;
		double  aspectX;
		double  aspectY;
		double  xscale;
		double  yscale;
		QRect   imageRect;   // device pixels, top-left origin
		bool    linearFilter;
		bool    forceAspect;
		bool    autoScaleEna;
		unsigned int mouseButtonMask;
		QColor *bgColor;
		QTimer *drawTimer;
		QElapsedTimer lastDrawStart;

		uint32_t *localBuf;
		uint32_t  localBufSize;

		std::unique_ptr<QOffscreenSurface> fallbackSurface;
		std::unique_ptr<QRhi>          rhi;
		std::unique_ptr<QRhiSwapChain> swapChain;
		std::unique_ptr<QRhiRenderPassDescriptor> renderPass;
		bool swapChainReady = false;
		bool quadUploadPending = false;
		bool redrawPending = false;
		std::unique_ptr<QRhiBuffer>   uniformBuf;
		std::unique_ptr<QRhiBuffer>   quadVertexBuf;
		std::unique_ptr<QRhiSampler>  nearestSampler;
		std::unique_ptr<QRhiSampler>  linearSampler;
		std::unique_ptr<QRhiTexture>  frameTexture;
		std::unique_ptr<QRhiShaderResourceBindings> frameBindings;
		std::unique_ptr<QRhiGraphicsPipeline>       framePipeline;
		std::unique_ptr<QRhiTexture>  overlayTexture;
		std::unique_ptr<QRhiBuffer>   overlayVertexBuf;
		std::unique_ptr<QRhiShaderResourceBindings> overlayBindings;
		std::unique_ptr<QRhiGraphicsPipeline>       overlayPipeline;
		int  overlayVertexCapacity = 0;
		int  overlayVertexCount = 0;
		bool frameBindingsDirty = false;

		void  renderFinished(void);

	private slots:
		void onDrawSignal(void);
};
