#include "utilsModule/memory/resourceAllocator.h"
#ifdef METAL_BACKEND

#include "driverMetal.h"
#include "renderModule/backends/driverFactory.h"
#include "captureModule/screenshot.h"
#include "gpuMemoryMetal.h"
#include "vertexFormatsMetal.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>
#include <sstream>

#include <SDL3/SDL_metal.h>
#include <SDL3/SDL_video.h>

#include "deviceMetal.h"
#include "frameBufferMetal.h"
#include "materialMetal.h"
#include "metalVertexLayout.h"
#include "modelMetal.h"
#if USE_IMGUI
#include "renderModule/backends/imgui/imguiBackend.h"
#endif
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "utilsModule/log/loggerDefine.h"
#include "windowModule/window/window.h"

namespace IKIGAI::RENDER {

	namespace {
		MTLPrimitiveType ToPrimitive(PrimitiveMode mode) {
			switch (mode) {
			case PrimitiveMode::POINTS: return MTLPrimitiveTypePoint;
			case PrimitiveMode::LINES:
			case PrimitiveMode::LINES_ADJACENCY: return MTLPrimitiveTypeLine;
			case PrimitiveMode::LINE_STRIP:
			case PrimitiveMode::LINE_LOOP:
			case PrimitiveMode::LINE_STRIP_ADJACENCY: return MTLPrimitiveTypeLineStrip;
			case PrimitiveMode::TRIANGLE_STRIP:
			case PrimitiveMode::TRIANGLE_STRIP_ADJACENCY: return MTLPrimitiveTypeTriangleStrip;
			default: return MTLPrimitiveTypeTriangle;
			}
		}

		MTLBlendFactor ToBlendFactor(BlendMode mode) {
			switch (mode) {
			case BlendMode::ZERO:
			case BlendMode::NONE: return MTLBlendFactorZero;
			case BlendMode::ONE: return MTLBlendFactorOne;
			case BlendMode::SRC_COLOR: return MTLBlendFactorSourceColor;
			case BlendMode::ONE_MINUS_SRC_COLOR: return MTLBlendFactorOneMinusSourceColor;
			case BlendMode::SRC_ALPHA: return MTLBlendFactorSourceAlpha;
			case BlendMode::ONE_MINUS_SRC_ALPHA: return MTLBlendFactorOneMinusSourceAlpha;
			case BlendMode::DST_ALPHA: return MTLBlendFactorDestinationAlpha;
			case BlendMode::ONE_MINUS_DST_ALPHA: return MTLBlendFactorOneMinusDestinationAlpha;
			case BlendMode::DST_COLOR: return MTLBlendFactorDestinationColor;
			case BlendMode::ONE_MINUS_DST_COLOR: return MTLBlendFactorOneMinusDestinationColor;
			case BlendMode::CONSTANT_COLOR: return MTLBlendFactorBlendColor;
			case BlendMode::ONE_MINUS_CONSTANT_COLOR: return MTLBlendFactorOneMinusBlendColor;
			case BlendMode::CONSTANT_ALPHA: return MTLBlendFactorBlendAlpha;
			case BlendMode::ONE_MINUS_CONSTANT_ALPHA: return MTLBlendFactorOneMinusBlendAlpha;
			}
			return MTLBlendFactorOne;
		}

		MTLBlendOperation ToBlendOp(BlendFunction function) {
			switch (function) {
			case BlendFunction::SUB: return MTLBlendOperationSubtract;
			case BlendFunction::REVERT_SUB: return MTLBlendOperationReverseSubtract;
			case BlendFunction::MIN: return MTLBlendOperationMin;
			case BlendFunction::MAX: return MTLBlendOperationMax;
			case BlendFunction::ADD: return MTLBlendOperationAdd;
			}
			return MTLBlendOperationAdd;
		}

		MTLColorWriteMask ToColorMask(Color mask) {
			MTLColorWriteMask result = MTLColorWriteMaskNone;
			if ((mask & Color::R) != Color::NONE) result |= MTLColorWriteMaskRed;
			if ((mask & Color::G) != Color::NONE) result |= MTLColorWriteMaskGreen;
			if ((mask & Color::B) != Color::NONE) result |= MTLColorWriteMaskBlue;
			if ((mask & Color::A) != Color::NONE) result |= MTLColorWriteMaskAlpha;
			return result;
		}

		MTLCompareFunction ToCompare(DepthFunction function) {
			switch (function) {
			case DepthFunction::NEVER: return MTLCompareFunctionNever;
			case DepthFunction::EQUAL: return MTLCompareFunctionEqual;
			case DepthFunction::NOT_EQUAL: return MTLCompareFunctionNotEqual;
			case DepthFunction::LESS: return MTLCompareFunctionLess;
			case DepthFunction::GREATER: return MTLCompareFunctionGreater;
			case DepthFunction::LESS_EQUAL: return MTLCompareFunctionLessEqual;
			case DepthFunction::GREATER_EQUAL: return MTLCompareFunctionGreaterEqual;
			case DepthFunction::ALWAYS: return MTLCompareFunctionAlways;
			}
			return MTLCompareFunctionAlways;
		}

		MTLStencilOperation ToStencilOp(StencilOperation operation) {
			switch (operation) {
			case StencilOperation::KEEP: return MTLStencilOperationKeep;
			case StencilOperation::ZERO: return MTLStencilOperationZero;
			case StencilOperation::REPLACE: return MTLStencilOperationReplace;
			case StencilOperation::INCREMENT: return MTLStencilOperationIncrementClamp;
			case StencilOperation::INCREMENT_WRAP: return MTLStencilOperationIncrementWrap;
			case StencilOperation::DECREMENT: return MTLStencilOperationDecrementClamp;
			case StencilOperation::DECREMENT_WRAP: return MTLStencilOperationDecrementWrap;
			case StencilOperation::INVERT: return MTLStencilOperationInvert;
			}
			return MTLStencilOperationKeep;
		}

		MTLCullMode ToCull(CullFace face) {
			switch (face) {
			case CullFace::FRONT:
			case CullFace::FRONT_AND_BACK: return MTLCullModeFront;
			case CullFace::BACK: return MTLCullModeBack;
			case CullFace::NONE: return MTLCullModeNone;
			}
			return MTLCullModeNone;
		}

		const ShaderReflection::Uniform* FindUniform(const ShaderMetal& shader, const std::string& name) {
			const auto& reflection = shader.getReflection();
			if (!reflection.mNameToUniforms.contains(name)) {
				return nullptr;
			}
			return &reflection.mUniforms[reflection.mNameToUniforms.at(name)];
		}
	}

	void RunMetalRenderJob(const std::function<void()>& work) {
		@autoreleasepool {
			work();
		}
	}

	id<MTLDevice> DeviceMetal::Get() {
		auto* driver = dynamic_cast<DriverMetal*>(DriverInterface::Get());
		return driver ? driver->getDevice() : nil;
	}

	std::unique_ptr<DriverInterface> CreateDriverMetal() {
		return std::make_unique<DriverMetal>();
	}
	namespace {
	const bool kRegisterMetalBackend = [] {
		RegisterRenderBackend(RenderSettings::Backend::METAL, [] { return CreateDriverMetal(); });
		return true;
	}();
	}

	DriverMetal::DriverMetal() {
		init();
	}

	DriverMetal::~DriverMetal() {
		cleanup();
	}

	void DriverMetal::updateDrawableSize(size_t width, size_t height) {
		if (!mLayer) {
			return;
		}
		int pixelsWide = static_cast<int>(width);
		int pixelsHigh = static_cast<int>(height);
		if (auto* window = RESOURCES::ServiceManager::Get<WINDOW::Window>().getSDLWindow()) {
			SDL_GetWindowSizeInPixels(window, &pixelsWide, &pixelsHigh);
		}
		if (pixelsWide <= 0 || pixelsHigh <= 0) {
			return;
		}
		if (mWidth == static_cast<size_t>(pixelsWide) && mHeight == static_cast<size_t>(pixelsHigh)
			&& mLayer.drawableSize.width == pixelsWide && mLayer.drawableSize.height == pixelsHigh) {
			return;
		}
		mWidth = static_cast<size_t>(pixelsWide);
		mHeight = static_cast<size_t>(pixelsHigh);
		mLayer.drawableSize = CGSizeMake(pixelsWide, pixelsHigh);
		mDepthTarget.reset();
		mMsaaColor = nil;
		endPass();
		// submit() may already have acquired the next drawable before SDL reports a resize.
		// Its attachments must match the new pixel size used by the renderer and ImGui.
		if (mCurrentDrawable && (mCurrentDrawable.texture.width != mWidth || mCurrentDrawable.texture.height != mHeight)) {
			end();
			begin();
		}
	}

	void DriverMetal::init() {
		mDevice = MTLCreateSystemDefaultDevice();
		if (!mDevice) {
			LOG_ERROR << "Metal: MTLCreateSystemDefaultDevice failed";
			return;
		}
		#if IKIGAI_ENABLE_MEMORY_TRACKING
        try {
            mMemorySampler = CreateMemorySamplerMetal(mDevice);
            PROFILER::GpuMemoryProfiler::instance().registerSampler(mMemorySampler);
        } catch (...) { mMemorySampler.reset(); }
#endif
        mCommandQueue = [mDevice newCommandQueue];
		mUniformArenas.resize(settings.framesInFlight);
		mInFlightSemaphore = dispatch_semaphore_create(settings.framesInFlight);

		auto& window = RESOURCES::ServiceManager::Get<WINDOW::Window>();
		mMetalView = SDL_Metal_CreateView(window.getSDLWindow());
		mLayer = mMetalView ? (__bridge CAMetalLayer*)SDL_Metal_GetLayer(mMetalView) : nil;
		if (!mLayer) {
			LOG_ERROR << "Metal: SDL metal layer is missing";
			return;
		}
		mLayer.device = mDevice;
		mLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
		mLayer.framebufferOnly = YES;
		mLayer.maximumDrawableCount = 3;
		updateDrawableSize(window.getSize().x, window.getSize().y);
	}

	void DriverMetal::begin() {
		if (!mDevice || !mLayer) {
			return;
		}
		if (!mHoldingFrame) {
			dispatch_semaphore_wait(mInFlightSemaphore, DISPATCH_TIME_FOREVER);
			mHoldingFrame = true;
		}
		mCurrentDrawable = [mLayer nextDrawable];
		if (!mCurrentDrawable) {
			dispatch_semaphore_signal(mInFlightSemaphore);
			mHoldingFrame = false;
			LOG_ERROR << "Metal: nextDrawable returned nil";
			return;
		}
		mCurrentCommandBuffer = [mCommandQueue commandBuffer];
		mCurrentEncoder = nil;
		mPushBytes = 0;
		// One ordered command queue. Only reuse an arena after its frame has retired.
		mUniformStaging = mUniformArenas[completion().lastSubmitted().Value % mUniformArenas.size()];
		mUniformStagingOffset = 0;
	}

	void DriverMetal::endPass() {
		if (!mCurrentEncoder) {
			return;
		}
		[mCurrentEncoder endEncoding];
		mCurrentEncoder = nil;
	}

	MTLPrimitiveType DriverMetal::currentPrimitiveType() const {
		return ToPrimitive(mPrimitiveMode);
	}

	std::vector<float> DriverMetal::readTexture(std::shared_ptr<TextureInterface> texture, unsigned mip, unsigned layer) {
		auto metal = std::dynamic_pointer_cast<TextureMetal>(texture);
		id<MTLTexture> source = metal ? metal->getTexture() : nil;
		if (!source || mip >= source.mipmapLevelCount || source.sampleCount != 1)
			throw std::runtime_error("Invalid Metal readback texture or mip");
		const bool volume = source.textureType == MTLTextureType3D;
		const NSUInteger layers = volume ? std::max<NSUInteger>(1, source.depth >> mip)
			: source.textureType == MTLTextureTypeCube ? 6 : source.arrayLength;
		if (layer >= layers) throw std::runtime_error("Invalid Metal readback layer");
		NSUInteger channels = 0;
		bool bytes = false, bgra = false;
		switch (source.pixelFormat) {
		case MTLPixelFormatR32Float:
		case MTLPixelFormatDepth32Float: channels = 1; break;
		case MTLPixelFormatRG32Float: channels = 2; break;
		case MTLPixelFormatRGBA32Float: channels = 4; break;
		case MTLPixelFormatRGBA8Unorm: channels = 4; bytes = true; break;
		case MTLPixelFormatBGRA8Unorm: channels = 4; bytes = true; bgra = true; break;
		default: throw std::runtime_error("Unsupported Metal readback pixel format");
		}
		const NSUInteger width = std::max<NSUInteger>(1, source.width >> mip);
		const NSUInteger height = std::max<NSUInteger>(1, source.height >> mip);
		const NSUInteger rowBytes = (width * channels * (bytes ? 1 : sizeof(float)) + 255) & ~NSUInteger(255);
		id<MTLBuffer> buffer = AllocateBufferMetal(mDevice, rowBytes * height, MTLResourceStorageModeShared);
		if (!buffer) throw std::runtime_error("Metal readback allocation failed");
		endPass();
		const bool activeFrame = mCurrentCommandBuffer != nil;
		id<MTLCommandBuffer> command = activeFrame ? mCurrentCommandBuffer : [mCommandQueue commandBuffer];
		id<MTLBlitCommandEncoder> blit = [command blitCommandEncoder];
		[blit copyFromTexture:source sourceSlice:volume ? 0 : layer sourceLevel:mip
			sourceOrigin:MTLOriginMake(0, 0, volume ? layer : 0) sourceSize:MTLSizeMake(width, height, 1)
			toBuffer:buffer destinationOffset:0 destinationBytesPerRow:rowBytes destinationBytesPerImage:rowBytes * height];
		[blit endEncoding];
		[command commit];
		[command waitUntilCompleted];
		if (activeFrame) mCurrentCommandBuffer = [mCommandQueue commandBuffer];
		if (command.status == MTLCommandBufferStatusError)
			throw std::runtime_error(std::string("Metal readback failed: ") + command.error.localizedDescription.UTF8String);
		const bool depth = source.pixelFormat == MTLPixelFormatDepth32Float;
		std::vector<float> values(width * height * (depth ? 1 : 4), 0.f);
		for (NSUInteger y = 0; y < height; ++y) {
			const auto* row = static_cast<const uint8_t*>(buffer.contents) + y * rowBytes;
			for (NSUInteger x = 0; x < width; ++x) {
				const NSUInteger out = (y * width + x) * (depth ? 1 : 4);
				if (!depth) values[out + 3] = 1.f;
				for (NSUInteger c = 0; c < channels; ++c) {
					const NSUInteger destination = bgra && c < 3 ? 2 - c : c;
					values[out + destination] = bytes ? row[x * channels + c] / 255.f
						: reinterpret_cast<const float*>(row)[x * channels + c];
				}
			}
		}
		return values;
	}

	void DriverMetal::end() {
		endPass();
		if (!mCurrentCommandBuffer) {
			return;
		}
		if (mCurrentDrawable) {
			[mCurrentCommandBuffer presentDrawable:mCurrentDrawable];
		}
		if (mHoldingFrame) {
			dispatch_semaphore_t semaphore = mInFlightSemaphore;
			[mCurrentCommandBuffer addCompletedHandler:^(id<MTLCommandBuffer>) {
				dispatch_semaphore_signal(semaphore);
			}];
			mHoldingFrame = false;
		}
        if (!mBindlessFrameResources.empty() || !mBindlessArgumentBuffers.empty()) {
            auto resources=std::move(mBindlessFrameResources);mBindlessFrameResources.clear();
            auto buffers=std::move(mBindlessArgumentBuffers);mBindlessArgumentBuffers.clear();
            [mCurrentCommandBuffer addCompletedHandler:^(id<MTLCommandBuffer>) { (void)resources;(void)buffers; }];
        }
		auto completion = completionSource();
		mUniformArenas[completion->lastSubmitted().Value % mUniformArenas.size()] = mUniformStaging;
		mPresentedCommand = mCurrentCommandBuffer;
		const auto token = completion->submitted();
		[mCurrentCommandBuffer addCompletedHandler:^(id<MTLCommandBuffer> command) {
			if (command.status == MTLCommandBufferStatusCompleted) {
				completion->completed(token);
			}
		}];
		[mCurrentCommandBuffer commit];
		mCurrentCommandBuffer = nil;
		mCurrentDrawable = nil;
	}

	void DriverMetal::submit() {
		presentFrame();
		finishPresent();
	}

	void DriverMetal::presentFrame() {
#if USE_IMGUI
		if (auto* imgui = IKIGAI::IMGUI::Get()) {
			ensurePass();
			if (mCurrentEncoder) {
				imgui->renderDrawData();
			}
		}
#endif
		auto& screenshot = CAPTURE::ScreenshotService::Get();
		auto& readback = screenshotReadback();
		// A named source becomes available after asynchronous scene loading finishes.
		if (screenshot.pending() && (screenshot.textureName().empty() || readback.hasSource())) {
			readback.capture(
				*this, []() -> CAPTURE::ScreenshotImage { throw std::runtime_error("Metal window screenshots require a pipeline texture source"); });
		}
		end();
	}

	void DriverMetal::finishPresent() {
		begin();
	}

	void DriverMetal::waitForPresentedFrame() {
		presentedFrameWait(completion().lastSubmitted())();
	}

	std::function<void()> DriverMetal::presentedFrameWait(GpuCompletionToken token) {
		if (!mPresentedCommand || token != completion().lastSubmitted()) {
			throw std::logic_error("Metal command buffer does not match the submitted frame");
		}
		// Capture the exact command before the owner starts recording another frame.
		return [command = mPresentedCommand, source = completionSource(), token] {
			[command waitUntilCompleted];
			if (command.status != MTLCommandBufferStatusCompleted) {
				throw std::runtime_error("Metal frame submission failed");
			}
			source->completed(token);
		};
	}

	void DriverMetal::waitForCompletion(GpuCompletionToken token) {
		requireOwnerThread();
		completionSource()->validate(token);
		if (!completionSource()->isComplete(token)) {
			waitForPresentedFrame();
		}
	}

	void DriverMetal::cleanup() {
#if IKIGAI_ENABLE_MEMORY_TRACKING
        if (mMemorySampler) mMemorySampler->disable();
#endif
		endPass();
		if (mCurrentCommandBuffer) {
			if (mHoldingFrame) {
				dispatch_semaphore_t semaphore = mInFlightSemaphore;
				[mCurrentCommandBuffer addCompletedHandler:^(id<MTLCommandBuffer>) {
					dispatch_semaphore_signal(semaphore);
				}];
				mHoldingFrame = false;
			}
			[mCurrentCommandBuffer commit];
			[mCurrentCommandBuffer waitUntilCompleted];
			mCurrentCommandBuffer = nil;
		} else if (mHoldingFrame) {
			dispatch_semaphore_signal(mInFlightSemaphore);
			mHoldingFrame = false;
		}
		mPresentedCommand = nil;
		mUniformArenas.clear();
		mUniformStaging = nil;
		mPipelines.clear();
		mComputePipelines.clear();
		mBufferTransferLibrary = nil;
		mBufferFillPipeline = nil;
		mBufferCopyPipeline = nil;
		mCountDrawArgumentEncoder = nil;
		mCountDrawPipeline = nil;
		mCountDrawCommands = nil;
		mCountDrawBindings = nil;
		mCountDrawRange = nil;
		mPendingBufferReadbacks.clear();
		mDepthStates.clear();
		mStageVertexOutput = nil;
		mStagePatchOutput = nil;
		mStageTessFactors = nil;
		mDepthTarget.reset();
		mMsaaColor = nil;
		mCurrentDrawable = nil;
		mLayer = nil;
		if (mMetalView) {
			SDL_Metal_DestroyView(mMetalView);
			mMetalView = nullptr;
		}
	}

	void DriverMetal::resize(size_t width, size_t height) {
		updateDrawableSize(width, height);
	}

	void DriverMetal::ensureTargets(NSUInteger width, NSUInteger height, NSUInteger samples) {
		if (width == 0 || height == 0) {
			return;
		}
		const bool sameDepth = mDepthTarget && mDepthTarget->getTexture()
			&& mDepthTarget->getWidth() == width && mDepthTarget->getHeight() == height
			&& mDepthTarget->getTexture().sampleCount == samples;
		if (!sameDepth) {
			mDepthTarget = IKIGAI::MEMORY::MakeShared<TextureMetal, IKIGAI::MEMORY::Category::Texture>(static_cast<uint32_t>(width), static_cast<uint32_t>(height), MTLPixelFormatDepth32Float_Stencil8, samples, true);
		}
		if (samples > 1) {
			const bool sameColor = mMsaaColor && mMsaaColor.width == width && mMsaaColor.height == height && mMsaaColor.sampleCount == samples;
			if (!sameColor) {
				MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:width height:height mipmapped:NO];
				desc.textureType = MTLTextureType2DMultisample;
				desc.sampleCount = samples;
				desc.storageMode = MTLStorageModePrivate;
				desc.usage = MTLTextureUsageRenderTarget;
				mMsaaColor = AllocateTextureMetal(mDevice, desc);
			}
		} else {
			mMsaaColor = nil;
		}
		mTargetWidth = width;
		mTargetHeight = height;
		mTargetSamples = samples;
	}

	void DriverMetal::beginPass() {
		if (!mCurrentCommandBuffer) {
			return;
		}
		endPass();

		auto framebuffer = mCurrentState.mFrameBuffer;
		const bool swapchain = !framebuffer;
		if (swapchain && !mCurrentDrawable) {
			return;
		}

		MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
		mColorFormats.clear();
		mDepthFormat = MTLPixelFormatInvalid;
		mDepthHasStencil = false;
		mSampleCount = 1;

		if (swapchain) {
			id<MTLTexture> drawableTexture = mCurrentDrawable.texture;
			const NSUInteger samples = mMSAA ? 4 : 1;
			ensureTargets(drawableTexture.width, drawableTexture.height, samples);
			mPassWidth = drawableTexture.width;
			mPassHeight = drawableTexture.height;
			id<MTLTexture> colorTarget = drawableTexture;
			if (samples > 1 && mMsaaColor) {
				pass.colorAttachments[0].texture = mMsaaColor;
				pass.colorAttachments[0].resolveTexture = drawableTexture;
				// Later compute and AS passes may split this render pass and reload its samples.
				pass.colorAttachments[0].storeAction = MTLStoreActionStoreAndMultisampleResolve;
				colorTarget = mMsaaColor;
			} else {
				pass.colorAttachments[0].texture = drawableTexture;
				pass.colorAttachments[0].storeAction = MTLStoreActionStore;
			}
			pass.colorAttachments[0].loadAction = mLoadColor;
			pass.colorAttachments[0].clearColor = MTLClearColorMake(mClearColor.x, mClearColor.y, mClearColor.z, mClearColor.w);
			mColorFormats.push_back(drawableTexture.pixelFormat);
			mSampleCount = colorTarget.sampleCount;
		} else {
			const auto& colors = framebuffer->getTextures();
			mPassWidth = static_cast<NSUInteger>(std::max<size_t>(framebuffer->getWidth(), 1));
			mPassHeight = static_cast<NSUInteger>(std::max<size_t>(framebuffer->getHeight(), 1));
			for (size_t index = 0; index < colors.size(); ++index) {
				auto texture = std::static_pointer_cast<TextureMetal>(colors[index]);
				if (!texture || !texture->getTexture()) {
					continue;
				}
				pass.colorAttachments[index].texture = texture->getTexture();
                pass.colorAttachments[index].level=mCurrentState.mFrameBuffer->getMip();
                pass.colorAttachments[index].slice=mCurrentState.mFrameBuffer->getLayer();
				pass.colorAttachments[index].loadAction = mLoadColor;
				pass.colorAttachments[index].storeAction = MTLStoreActionStore;
				pass.colorAttachments[index].clearColor = MTLClearColorMake(mClearColor.x, mClearColor.y, mClearColor.z, mClearColor.w);
				mColorFormats.push_back(texture->getMetalFormat());
				mSampleCount = texture->getTexture().sampleCount;
				mPassWidth = std::max<NSUInteger>(1, texture->getTexture().width >> framebuffer->getMip());
				mPassHeight = std::max<NSUInteger>(1, texture->getTexture().height >> framebuffer->getMip());
			}
		}

		id<MTLTexture> depthTexture = nil;
		if (swapchain) {
			depthTexture = mDepthTarget ? mDepthTarget->getTexture() : nil;
		} else if (framebuffer->getDepth()) {
			auto depth = std::static_pointer_cast<TextureMetal>(framebuffer->getDepth());
			depthTexture = depth ? depth->getTexture() : nil;
		}
		if (depthTexture) {
			mDepthFormat = depthTexture.pixelFormat;
			mDepthHasStencil = MetalFormatHasStencil(mDepthFormat);
			pass.depthAttachment.texture = depthTexture;
			pass.depthAttachment.loadAction = mLoadDepth;
			pass.depthAttachment.storeAction = MTLStoreActionStore;
			pass.depthAttachment.clearDepth = 1.0;
			if (mDepthHasStencil) {
				pass.stencilAttachment.texture = depthTexture;
				pass.stencilAttachment.loadAction = mLoadStencil;
				pass.stencilAttachment.storeAction = MTLStoreActionStore;
				pass.stencilAttachment.clearStencil = 0;
			}
		}

		mLoadColor = MTLLoadActionLoad;
		mLoadDepth = MTLLoadActionLoad;
		mLoadStencil = MTLLoadActionLoad;
		mCurrentEncoder = [mCurrentCommandBuffer renderCommandEncoderWithDescriptor:pass];
	}

	void DriverMetal::ensurePass() {
		if (!mCurrentCommandBuffer) {
			begin();
		}
		if (!mCurrentEncoder) {
			beginPass();
		}
	}

	void DriverMetal::retireShaderPipelines(const ShaderMetal& shader) {
		const auto prefix = std::to_string(shader.getId()) + ":";
		std::erase_if(mPipelines, [&](const auto& entry) { return entry.first.starts_with(prefix); });
		// Emulated geometry and tessellation use compute PSOs keyed by the function pointer.
		for (auto function : { shader.getGeometryFunction(), shader.getTessellationControlFunction(), shader.getTessellationVertexFunction(false),
			 shader.getTessellationVertexFunction(true), shader.getComputeFunction() }) {
			if (function) {
				mComputePipelines.erase(std::to_string(reinterpret_cast<uintptr_t>((__bridge void*)function)));
			}
		}
	}

	std::string DriverMetal::pipelineKey() const {
		std::ostringstream key;
		if (mCurrentState.mShader) {
			key << mCurrentState.mShader->getId() << ':' << mCurrentState.mShader->getGeneration();
		} else {
			key << "0";
		}
		key << ":s" << mSampleCount;
		key << ":d" << static_cast<int>(mDepthFormat);
		for (MTLPixelFormat format : mColorFormats) {
			key << ":c" << static_cast<int>(format);
		}
		const size_t stride = mVertexBuffer ? mVertexBuffer->getStride() : 0;
		key << ":v" << stride << ":" << vertexLayoutKey();
		if (mCurrentState.mShader && mCurrentState.mShader->hasTessellation()) {
			key << ":tess" << mCurrentState.mShader->tessellationControlPoints()
				<< (mCurrentState.mShader->tessellationTriangles() ? "tri" : "quad")
				<< static_cast<int>(mCurrentState.mShader->tessellationPartition());
		}
		if (mCurrentState.mShader && mCurrentState.mShader->hasGeometry()) {
			key << ":geom";
		}
		if (mBlendMode) {
			key << ":b" << static_cast<int>(mBlendMode->mColorSrc) << ',' << static_cast<int>(mBlendMode->mColorDst)
				<< ',' << static_cast<int>(mBlendMode->mAlphaSrc) << ',' << static_cast<int>(mBlendMode->mAlphaDst)
				<< ',' << static_cast<int>(mBlendMode->mColorFunc) << ',' << static_cast<int>(mBlendMode->mAlphaFunc)
				<< ',' << static_cast<int>(mBlendMode->mColorMask);
		} else {
			key << ":noblend";
		}
		return key.str();
	}

	bool DriverMetal::ensurePipeline(bool indirect) {
		auto shader = mCurrentState.mShader;
		if (!shader || !mCurrentEncoder) {
			return false;
		}
		id<MTLFunction> vertexFunction = shader->rasterVertexFunction();
		if (!vertexFunction) {
			return false;
		}
		const std::string key = pipelineKey() + (indirect ? ":icb" : "");
		if (!mPipelines.contains(key)) {
			MTLRenderPipelineDescriptor* desc = [[MTLRenderPipelineDescriptor alloc] init];
			desc.supportIndirectCommandBuffers = indirect;
			desc.vertexFunction = vertexFunction;
			desc.fragmentFunction = shader->getFragmentFunction();
			if (shader->hasTessellation()) {
				desc.tessellationPartitionMode = shader->tessellationPartition();
				desc.tessellationFactorStepFunction = MTLTessellationFactorStepFunctionPerPatch;
				desc.tessellationFactorFormat = MTLTessellationFactorFormatHalf;
				desc.tessellationControlPointIndexType = MTLTessellationControlPointIndexTypeUInt32;
				desc.maxTessellationFactor = 64;
			}
			desc.rasterSampleCount = mSampleCount;
			if (mDepthFormat != MTLPixelFormatInvalid) {
				desc.depthAttachmentPixelFormat = mDepthFormat;
				if (mDepthHasStencil) {
					desc.stencilAttachmentPixelFormat = mDepthFormat;
				}
			}
			const Blending blend = mBlendMode.value_or(Blending(BlendMode::ONE, BlendMode::ZERO));
			const bool blendEnabled = mBlendMode.has_value();
			for (size_t index = 0; index < mColorFormats.size(); ++index) {
				desc.colorAttachments[index].pixelFormat = mColorFormats[index];
				desc.colorAttachments[index].blendingEnabled = blendEnabled ? YES : NO;
				desc.colorAttachments[index].sourceRGBBlendFactor = ToBlendFactor(blend.mColorSrc);
				desc.colorAttachments[index].destinationRGBBlendFactor = ToBlendFactor(blend.mColorDst);
				desc.colorAttachments[index].rgbBlendOperation = ToBlendOp(blend.mColorFunc);
				desc.colorAttachments[index].sourceAlphaBlendFactor = ToBlendFactor(blend.mAlphaSrc);
				desc.colorAttachments[index].destinationAlphaBlendFactor = ToBlendFactor(blend.mAlphaDst);
				desc.colorAttachments[index].alphaBlendOperation = ToBlendOp(blend.mAlphaFunc);
				desc.colorAttachments[index].writeMask = blendEnabled ? ToColorMask(blend.mColorMask) : MTLColorWriteMaskAll;
			}

			const auto& inputs = shader->getReflection().mInputParams;
			if (!shader->hasTessellation() && !inputs.empty()) {
				MTLVertexDescriptor* vertex = [[MTLVertexDescriptor alloc] init];
                validateVertexInputs(*shader);
                if (mVertexLayout) {
                    for (const auto& stream : mVertexLayout->streams) {
                        if (stream.binding > 3 || stream.stride % 4) throw std::runtime_error("Metal custom stream binding/alignment unsupported");
                        auto layout=vertex.layouts[MetalVertexStreamIndex(stream.binding)];
                        layout.stride=stream.stride;
                        layout.stepFunction=stream.rate==VertexInputRate::PerInstance ? MTLVertexStepFunctionPerInstance : MTLVertexStepFunctionPerVertex;
                        layout.stepRate=stream.stepRate;
                    }
                    for (const auto& a : mVertexLayout->attributes) {
                        if (a.offset % 4) throw std::runtime_error("Metal custom attribute alignment unsupported");
                        auto attribute=vertex.attributes[a.location];
                        attribute.format=NativeVertexFormat(a.format);attribute.offset=a.offset;
                        attribute.bufferIndex=MetalVertexStreamIndex(a.binding);
                    }
                } else {
				const NSUInteger stride = sizeof(MetalMeshVertex);
				for (const auto& param : inputs) {
					if (param.mLocation >= 31) {
						continue;
					}
					const size_t offset = MetalMeshVertexOffset(param.mLocation);
					if (offset == static_cast<size_t>(-1) || offset + param.mSize > stride) {
						LOG_ERROR << "Metal vertex attribute location " << param.mLocation << " is not in the mesh layout";
						continue;
					}
					MTLVertexAttributeDescriptor* attribute = vertex.attributes[param.mLocation];
					attribute.format = ToMetalVertexFormat(param.mFormat);
					attribute.offset = offset;
					attribute.bufferIndex = kMetalVertexBufferIndex;
				}
				vertex.layouts[kMetalVertexBufferIndex].stride = stride;
				vertex.layouts[kMetalVertexBufferIndex].stepFunction = MTLVertexStepFunctionPerVertex;
				vertex.layouts[kMetalVertexBufferIndex].stepRate = 1;
                }
				desc.vertexDescriptor = vertex;
			}

			NSError* error = nil;
			id<MTLRenderPipelineState> pipeline = [mDevice newRenderPipelineStateWithDescriptor:desc error:&error];
			if (!pipeline) {
				const char* message = error ? [[error localizedDescription] UTF8String] : "unknown error";
				LOG_ERROR << "Metal pipeline failed: " << message;
			} else {
				#if IKIGAI_ENABLE_MEMORY_TRACKING
				TrackGpuObjectMetal(pipeline, mDevice, PROFILER::GpuResourceKind::Pipeline, "Render pipeline");
#endif
				mPipelines[key] = pipeline;
			}
		}
		if (!mPipelines.contains(key)) {
			return false;
		}
		[mCurrentEncoder setRenderPipelineState:mPipelines[key]];
		return true;
	}

	void DriverMetal::applyFixedState() {
		if (!mCurrentEncoder) {
			return;
		}
		const float width = static_cast<float>(mPassWidth);
		const float height = static_cast<float>(mPassHeight);
		const Viewport viewport = mViewport.value_or(Viewport{{0.0f, 0.0f}, {width, height}});
		MTLViewport metalViewport;
		metalViewport.originX = viewport.mPosition.x;
		metalViewport.width = std::max(viewport.mSize.x, 1.0f);
		metalViewport.height = std::max(viewport.mSize.y, 1.0f);
		// Match OpenGL NDC (Y up): Metal viewport origin is top-left, Y grows downward.
		metalViewport.originY = static_cast<double>(mPassHeight) - viewport.mPosition.y - metalViewport.height;
		metalViewport.znear = viewport.mMinDepth;
		metalViewport.zfar = viewport.mMaxDepth;
		[mCurrentEncoder setViewport:metalViewport];

		Scissor scissor = mScissor.value_or(Scissor{{0.0f, 0.0f}, {width, height}});
		NSUInteger x = scissor.mPosition.x > 0.0f ? static_cast<NSUInteger>(scissor.mPosition.x) : 0;
		NSUInteger y = scissor.mPosition.y > 0.0f ? static_cast<NSUInteger>(scissor.mPosition.y) : 0;
		NSUInteger w = scissor.mSize.x > 0.0f ? static_cast<NSUInteger>(scissor.mSize.x) : mPassWidth;
		NSUInteger h = scissor.mSize.y > 0.0f ? static_cast<NSUInteger>(scissor.mSize.y) : mPassHeight;
		if (x >= mPassWidth) x = 0;
		if (y >= mPassHeight) y = 0;
		if (x + w > mPassWidth) w = mPassWidth - x;
		if (y + h > mPassHeight) h = mPassHeight - y;
		if (w == 0 || h == 0) {
			x = 0;
			y = 0;
			w = std::max<NSUInteger>(mPassWidth, 1);
			h = std::max<NSUInteger>(mPassHeight, 1);
		}
		[mCurrentEncoder setScissorRect:MTLScissorRect{x, y, w, h}];
		[mCurrentEncoder setCullMode:ToCull(mCullFace)];
		// Metal's top-left viewport reverses the OpenGL window-space winding.
		[mCurrentEncoder setFrontFacingWinding:mTriangleOrientation == TriangleOrientation::CW ? MTLWindingCounterClockwise : MTLWindingClockwise];
		[mCurrentEncoder setTriangleFillMode:mRasterizationMode == RasterizationMode::LINE ? MTLTriangleFillModeLines : MTLTriangleFillModeFill];

		std::ostringstream depthKey;
		if (mDepthMode) {
			depthKey << static_cast<int>(mDepthMode->mFunc) << ':' << mDepthMode->mWriteMask;
		} else {
			depthKey << "off";
		}
		if (mStencilMode) {
			const Stencil& stencil = *mStencilMode;
			depthKey << ":s" << static_cast<int>(stencil.mFunc) << ',' << static_cast<int>(stencil.mFail) << ','
				<< static_cast<int>(stencil.mPass) << ',' << static_cast<int>(stencil.mDepthFail) << ','
				<< static_cast<int>(stencil.mReadMask) << ',' << static_cast<int>(stencil.mWriteMask);
		}
		const std::string depthName = depthKey.str();
		if (!mDepthStates.contains(depthName)) {
			MTLDepthStencilDescriptor* desc = [[MTLDepthStencilDescriptor alloc] init];
			if (mDepthMode) {
				desc.depthCompareFunction = ToCompare(mDepthMode->mFunc);
				desc.depthWriteEnabled = mDepthMode->mWriteMask ? YES : NO;
			} else {
				desc.depthCompareFunction = MTLCompareFunctionAlways;
				desc.depthWriteEnabled = NO;
			}
			if (mStencilMode && mDepthHasStencil) {
				MTLStencilDescriptor* stencil = [[MTLStencilDescriptor alloc] init];
				stencil.stencilCompareFunction = ToCompare(mStencilMode->mFunc);
				stencil.stencilFailureOperation = ToStencilOp(mStencilMode->mFail);
				stencil.depthFailureOperation = ToStencilOp(mStencilMode->mDepthFail);
				stencil.depthStencilPassOperation = ToStencilOp(mStencilMode->mPass);
				stencil.readMask = mStencilMode->mReadMask;
				stencil.writeMask = mStencilMode->mWriteMask;
				desc.frontFaceStencil = stencil;
				desc.backFaceStencil = stencil;
			}
			mDepthStates[depthName] = [mDevice newDepthStencilStateWithDescriptor:desc];
		}
		[mCurrentEncoder setDepthStencilState:mDepthStates[depthName]];
	}

	id<MTLBuffer> DriverMetal::boundShaderBuffer(const ShaderReflection::Uniform& uniform) const {
		if (uniform.mType == ShaderReflection::UniformType::UNIFORM_BUFFER) {
			auto it = mUniformBuffers.find(uniform.mBind);
			return it != mUniformBuffers.end() && it->second ? it->second->getBuffer() : nil;
		}
		if (uniform.mType == ShaderReflection::UniformType::STORAGE_BUFFER) {
			auto it = mStorageBuffers.find(uniform.mBind);
			return it != mStorageBuffers.end() && it->second ? it->second->getBuffer() : nil;
		}
		return nil;
	}

	void DriverMetal::bindResources() {
		if (!mCurrentEncoder) {
			return;
		}
        if (mVertexLayout) {
            for (const auto& [binding,buffer] : mVertexStreams) {
                const auto native=std::static_pointer_cast<VertexBufferMetal>(buffer);
                [mCurrentEncoder setVertexBuffer:native->getBuffer() offset:0 atIndex:MetalVertexStreamIndex(binding)];
            }
        } else if (mVertexBuffer && mVertexBuffer->getBuffer()) {
			[mCurrentEncoder setVertexBuffer:mVertexBuffer->getBuffer() offset:0 atIndex:kMetalVertexBufferIndex];
		}
        if (mCurrentState.mShader && mCurrentState.mShader->bindingMode()==ShaderBindingMode::Bindless) {
            bindArgumentResources(ShaderType::VERTEX);bindArgumentResources(ShaderType::FRAGMENT);
            if (mPushBytes>0) {
                const auto length=std::max<NSUInteger>((mPushBytes+3u)&~3u,4u);
                [mCurrentEncoder setVertexBytes:mPushConstants.data() length:length atIndex:kMetalPushConstantBufferIndex];
                [mCurrentEncoder setFragmentBytes:mPushConstants.data() length:length atIndex:kMetalPushConstantBufferIndex];
            }
            return;
        }
		for (const auto& [binding, texture] : mTextures) {
			if (!texture || !texture->getTexture()) {
				continue;
			}
			[mCurrentEncoder setVertexTexture:texture->getTexture() atIndex:binding];
			[mCurrentEncoder setFragmentTexture:texture->getTexture() atIndex:binding];
			if (texture->getSampler()) {
				if (auto slot = mCurrentState.mShader->samplerBinding(ShaderType::VERTEX, binding))
					[mCurrentEncoder setVertexSamplerState:texture->getSampler() atIndex:*slot];
				if (auto slot = mCurrentState.mShader->samplerBinding(ShaderType::FRAGMENT, binding))
					[mCurrentEncoder setFragmentSamplerState:texture->getSampler() atIndex:*slot];
			}
		}
		for (const auto& uniform : mCurrentState.mShader->getReflection().mUniforms) {
			id<MTLBuffer> buffer = boundShaderBuffer(uniform);
			if (!buffer) {
				continue;
			}
			NSUInteger offset = 0;
			if (uniform.mType == ShaderReflection::UniformType::UNIFORM_BUFFER) {
				buffer = snapshotUniform(buffer, offset);
			}
			const NSUInteger index = uniform.mRootId;
			if (uniform.mShaderMask & static_cast<size_t>(ShaderType::VERTEX)) {
				if (mVertexLayout) {
					for (const auto& stream : mVertexLayout->streams) {
						if (MetalVertexStreamIndex(stream.binding) == index) {
							throw std::runtime_error("Metal vertex stream aliases a shader resource buffer slot");
						}
					}
				}
				[mCurrentEncoder setVertexBuffer:buffer offset:offset atIndex:index];
			}
			if (uniform.mShaderMask & static_cast<size_t>(ShaderType::FRAGMENT)) {
				[mCurrentEncoder setFragmentBuffer:buffer offset:offset atIndex:index];
			}
		}
		if (mPushBytes > 0) {
			const NSUInteger length = std::max<NSUInteger>((mPushBytes + 3u) & ~3u, 4u);
			[mCurrentEncoder setVertexBytes:mPushConstants.data() length:length atIndex:kMetalPushConstantBufferIndex];
			[mCurrentEncoder setFragmentBytes:mPushConstants.data() length:length atIndex:kMetalPushConstantBufferIndex];
		}
		bindBufferSizeConstants();
		bindMissingShaderResources();
	}

	id<MTLBuffer> DriverMetal::snapshotUniform(id<MTLBuffer> source, NSUInteger& outOffset) {
		outOffset = 0;
		if (!source || !mDevice || !source.contents) {
			return source;
		}
		constexpr NSUInteger alignment = 256;
		const NSUInteger bytes = source.length;
		const NSUInteger aligned = (bytes + alignment - 1) & ~(alignment - 1);
		if (!mUniformStaging || mUniformStagingOffset + aligned > mUniformStaging.length) {
			const NSUInteger capacity = std::max<NSUInteger>(aligned, 1024 * 1024);
			mUniformStaging = AllocateBufferMetal(mDevice, capacity, MTLResourceStorageModeShared);
			mUniformStagingOffset = 0;
		}
		std::memcpy(static_cast<uint8_t*>(mUniformStaging.contents) + mUniformStagingOffset, source.contents, bytes);
		outOffset = mUniformStagingOffset;
		mUniformStagingOffset += aligned;
		return mUniformStaging;
	}

	void DriverMetal::bindBufferSizeConstants(id<MTLComputeCommandEncoder> compute) {
		std::array<uint32_t, kMetalUserBufferLimit> sizes {};
		const auto& shader = mCurrentState.mShader;
		if (!shader || shader->bindingMode() != ShaderBindingMode::Bound) {
			return;
		}
		for (const auto& uniform : shader->getReflection().mUniforms) {
			if (uniform.mType != ShaderReflection::UniformType::STORAGE_BUFFER) {
				continue;
			}
			const auto buffer = mStorageBuffers.find(uniform.mBind);
			if (buffer != mStorageBuffers.end() && buffer->second) {
				sizes.at(uniform.mRootId) = static_cast<uint32_t>(std::min<size_t>(buffer->second->getSizeByte(), UINT32_MAX));
			}
		}
		if (compute) {
			[compute setBytes:sizes.data() length:sizeof(sizes) atIndex:kMetalBufferSizeBufferIndex];
		} else {
			// Preserve the alternate slot used by legacy graphics shaders.
			for (const auto slot : {kMetalBufferSizeBufferIndex, kMetalIndirectParamsBufferIndex}) {
				[mCurrentEncoder setVertexBytes:sizes.data() length:sizeof(sizes) atIndex:slot];
				[mCurrentEncoder setFragmentBytes:sizes.data() length:sizeof(sizes) atIndex:slot];
			}
		}
	}

	id<MTLBuffer> DriverMetal::fallbackBuffer(NSUInteger bytes) {
		if (bytes < 16) {
			bytes = 16;
		}
		if (!mFallbackBuffer || mFallbackBuffer.length < bytes) {
			mFallbackBuffer = AllocateBufferMetal(mDevice, bytes, MTLResourceStorageModeShared);
		}
		return mFallbackBuffer;
	}

	void DriverMetal::ensureFallbackTexture() {
		if (mFallbackTexture) {
			return;
		}
		MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
		desc.usage = MTLTextureUsageShaderRead;
		desc.storageMode = MTLStorageModeShared;
		mFallbackTexture = AllocateTextureMetal(mDevice, desc);
		const uint8_t white[4] = {255, 255, 255, 255};
		[mFallbackTexture replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:white bytesPerRow:4];
		MTLSamplerDescriptor* samplerDesc = [[MTLSamplerDescriptor alloc] init];
		samplerDesc.minFilter = MTLSamplerMinMagFilterLinear;
		samplerDesc.magFilter = MTLSamplerMinMagFilterLinear;
		mFallbackSampler = [mDevice newSamplerStateWithDescriptor:samplerDesc];
	}

	void DriverMetal::bindMissingShaderResources() {
		auto shader = mCurrentState.mShader;
		if (!shader || !mCurrentEncoder || !mDevice) {
			return;
		}
		for (const auto& uniform : shader->getReflection().mUniforms) {
			const bool isBuffer = uniform.mType == ShaderReflection::UniformType::UNIFORM_BUFFER
				|| uniform.mType == ShaderReflection::UniformType::STORAGE_BUFFER;
			const bool isTexture = uniform.mType == ShaderReflection::UniformType::SAMPLER_2D
				|| uniform.mType == ShaderReflection::UniformType::SAMPLER_CUBE
				|| uniform.mType == ShaderReflection::UniformType::SAMPLER_3D
				|| uniform.mType == ShaderReflection::UniformType::SAMPLER_2D_ARRAY;
			if (uniform.mType == ShaderReflection::UniformType::PUSH_CONSTANT) {
				const NSUInteger needed = std::max<NSUInteger>(uniform.mSize, 16);
				if (mPushBytes < needed) {
					[mCurrentEncoder setVertexBytes:mPushConstants.data() length:needed atIndex:kMetalPushConstantBufferIndex];
					[mCurrentEncoder setFragmentBytes:mPushConstants.data() length:needed atIndex:kMetalPushConstantBufferIndex];
				}
			} else if (isBuffer) {
				id<MTLBuffer> bound = boundShaderBuffer(uniform);
				const NSUInteger needed = std::max<NSUInteger>(uniform.mSize, 16);
				if (!bound || bound.length < needed) {
					id<MTLBuffer> fallback = fallbackBuffer(needed);
					if (uniform.mShaderMask & static_cast<size_t>(ShaderType::VERTEX)) {
						[mCurrentEncoder setVertexBuffer:fallback offset:0 atIndex:uniform.mRootId];
					}
					if (uniform.mShaderMask & static_cast<size_t>(ShaderType::FRAGMENT)) {
						[mCurrentEncoder setFragmentBuffer:fallback offset:0 atIndex:uniform.mRootId];
					}
				}
			} else if (isTexture) {
				id<MTLTexture> texture = nil;
				id<MTLSamplerState> sampler = nil;
				if (auto it = mTextures.find(uniform.mBind); it != mTextures.end() && it->second) {
					texture = it->second->getTexture();
					sampler = it->second->getSampler();
				}
				if (!texture) {
					ensureFallbackTexture();
					texture = mFallbackTexture;
					sampler = mFallbackSampler;
					[mCurrentEncoder setVertexTexture:texture atIndex:uniform.mBind];
					[mCurrentEncoder setFragmentTexture:texture atIndex:uniform.mBind];
					if (sampler) {
						if (auto slot = shader->samplerBinding(ShaderType::VERTEX, uniform.mBind))
							[mCurrentEncoder setVertexSamplerState:sampler atIndex:*slot];
						if (auto slot = shader->samplerBinding(ShaderType::FRAGMENT, uniform.mBind))
							[mCurrentEncoder setFragmentSamplerState:sampler atIndex:*slot];
					}
				}
			}
		}
	}

	void DriverMetal::setPrimitiveMode(PrimitiveMode topology) { mPrimitiveMode = topology; }
	void DriverMetal::setRasterization(RasterizationMode mode) { mRasterizationMode = mode; }
	void DriverMetal::setViewport(const Viewport& viewport) { mViewport = viewport; }
	void DriverMetal::resetViewport() { mViewport.reset(); }
	void DriverMetal::setScissor(const Scissor& scissor) { mScissor = scissor; }
	void DriverMetal::resetScissor() { mScissor.reset(); }

	void DriverMetal::setShader(std::shared_ptr<ShaderInterface> shader) {
		mCurrentState.mShader = std::static_pointer_cast<ShaderMetal>(shader);
	}

	void DriverMetal::setVertexBuffer(std::shared_ptr<VertexBufferInterface> buffer) {
		resetVertexStreams();
    mVertexBuffer = std::static_pointer_cast<VertexBufferMetal>(buffer);
	}

	void DriverMetal::setIndexBuffer(std::shared_ptr<IndexBufferInterface> buffer) {
		mIndexBuffer = std::static_pointer_cast<IndexBufferMetal>(buffer);
	}

	void DriverMetal::setBlending(const Blending& value) { mBlendMode = value; }
	void DriverMetal::resetBlending() { mBlendMode.reset(); }
	void DriverMetal::setDepth(const Depth& depth) { mDepthMode = depth; }
	void DriverMetal::resetDepth() { mDepthMode.reset(); }
	void DriverMetal::setStencil(const Stencil& stencil) { mStencilMode = stencil; }
	void DriverMetal::resetStencil() { mStencilMode.reset(); }
	void DriverMetal::setCull(CullFace cull_mode) { mCullFace = cull_mode; }
	void DriverMetal::setTriangleOrientation(TriangleOrientation value) { mTriangleOrientation = value; }

	void DriverMetal::clear(bool clearColor, bool clearDepth, bool clearStencil) {
		if (!mCurrentCommandBuffer) {
			begin();
		}
		mLoadColor = clearColor ? MTLLoadActionClear : MTLLoadActionLoad;
		mLoadDepth = clearDepth ? MTLLoadActionClear : MTLLoadActionLoad;
		mLoadStencil = clearStencil ? MTLLoadActionClear : MTLLoadActionLoad;
		endPass();
		beginPass();
	}

	id<MTLBuffer> DriverMetal::ensureBuffer(id<MTLBuffer> slot, NSUInteger length) {
		if (length < 16) {
			length = 16;
		}
		if (slot && slot.length >= length) {
			return slot;
		}
		return AllocateBufferMetal(mDevice, length, MTLResourceStorageModePrivate);
	}

	id<MTLComputePipelineState> DriverMetal::computePipeline(id<MTLFunction> function) {
		if (!function || !mDevice) {
			return nil;
		}
		const std::string key = std::to_string(reinterpret_cast<uintptr_t>((__bridge void*)function));
		if (!mComputePipelines.contains(key)) {
			NSError* error = nil;
			id<MTLComputePipelineState> state = [mDevice newComputePipelineStateWithFunction:function error:&error];
			if (!state) {
				const char* message = error ? [[error localizedDescription] UTF8String] : "unknown error";
				LOG_ERROR << "Metal compute pipeline failed: " << message;
				return nil;
			}
			#if IKIGAI_ENABLE_MEMORY_TRACKING
			TrackGpuObjectMetal(state, mDevice, PROFILER::GpuResourceKind::Pipeline, "Compute pipeline");
#endif
			mComputePipelines[key] = state;
		}
		return mComputePipelines[key];
	}

	void DriverMetal::bindComputeResources(id<MTLComputeCommandEncoder> encoder, ShaderType stage) {
		if (!encoder) {
			return;
		}
        if (mCurrentState.mShader && mCurrentState.mShader->bindingMode()==ShaderBindingMode::Bindless) {
            bindArgumentResources(stage,encoder);
            if (mPushBytes>0) [encoder setBytes:mPushConstants.data() length:std::max<NSUInteger>((mPushBytes+3u)&~3u,4u) atIndex:kMetalPushConstantBufferIndex];
            return;
        }
		for (const auto& [binding, texture] : mTextures) {
			if (!texture || !texture->getTexture()) {
				continue;
			}
			[encoder setTexture:texture->getTexture() atIndex:binding];
			if (texture->getSampler()) {
				if (auto slot = mCurrentState.mShader->samplerBinding(stage, binding))
					[encoder setSamplerState:texture->getSampler() atIndex:*slot];
			}
		}
		for (const auto& uniform : mCurrentState.mShader->getReflection().mUniforms) {
			if (!(uniform.mShaderMask & static_cast<size_t>(stage))) {
				continue;
			}
			id<MTLBuffer> buffer = boundShaderBuffer(uniform);
			if (!buffer) {
				continue;
			}
			NSUInteger offset = 0;
			if (uniform.mType == ShaderReflection::UniformType::UNIFORM_BUFFER) {
				buffer = snapshotUniform(buffer, offset);
			}
			[encoder setBuffer:buffer offset:offset atIndex:uniform.mRootId];
		}
		bindBufferSizeConstants(encoder);
		if (mPushBytes > 0) {
			const NSUInteger length = std::max<NSUInteger>((mPushBytes + 3u) & ~3u, 4u);
			[encoder setBytes:mPushConstants.data() length:length atIndex:kMetalPushConstantBufferIndex];
		}
	}

	void DriverMetal::encodePreDraw(uint32_t count, bool indexed) {
		auto shader = mCurrentState.mShader;
		if (!shader || !mCurrentCommandBuffer || count == 0) {
			return;
		}
		id<MTLFunction> geometry = shader->getGeometryFunction();
		const bool geometryKernel = geometry && geometry.functionType == MTLFunctionTypeKernel;
		if (!shader->hasTessellation() && !geometryKernel) {
			return;
		}

		endPass();
		id<MTLComputeCommandEncoder> compute = [mCurrentCommandBuffer computeCommandEncoder];
		const auto dispatch = [&](NSUInteger threads) {
			const NSUInteger group = std::min<NSUInteger>(64, std::max<NSUInteger>(threads, 1));
			[compute dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
		};

		if (shader->hasTessellation()) {
			const uint32_t controlPoints = std::max(1u, shader->tessellationControlPoints());
			const uint32_t patches = count / controlPoints;
			if (patches > 0) {
				const NSUInteger outputVertices = count;
				mStageVertexOutput = ensureBuffer(mStageVertexOutput, outputVertices * 256);
				mStagePatchOutput = ensureBuffer(mStagePatchOutput, static_cast<NSUInteger>(patches) * 256);
				mStageTessFactors = ensureBuffer(mStageTessFactors, static_cast<NSUInteger>(patches) * sizeof(MTLQuadTessellationFactorsHalf));
				const uint32_t params[4] = { controlPoints, patches, static_cast<uint32_t>(outputVertices), 0 };

				if (auto state = computePipeline(shader->getTessellationVertexFunction(indexed))) {
					[compute setComputePipelineState:state];
					bindComputeResources(compute, ShaderType::VERTEX);
					if (mVertexBuffer && mVertexBuffer->getBuffer()) {
						[compute setBuffer:mVertexBuffer->getBuffer() offset:0 atIndex:kMetalShaderInputBufferIndex];
					}
					if (indexed && mIndexBuffer && mIndexBuffer->getBuffer()) {
						[compute setBuffer:mIndexBuffer->getBuffer() offset:0 atIndex:kMetalShaderIndexBufferIndex];
					}
					[compute setBuffer:mStageVertexOutput offset:0 atIndex:kMetalShaderOutputBufferIndex];
					[compute setBytes:params length:sizeof(params) atIndex:kMetalIndirectParamsBufferIndex];
					dispatch(outputVertices);
				}
				if (auto state = computePipeline(shader->getTessellationControlFunction())) {
					[compute setComputePipelineState:state];
					bindComputeResources(compute, ShaderType::TESSELLATION_CONTROL);
					[compute setBuffer:mStageVertexOutput offset:0 atIndex:kMetalShaderInputBufferIndex];
					[compute setBuffer:mStagePatchOutput offset:0 atIndex:kMetalPatchOutputBufferIndex];
					[compute setBuffer:mStageTessFactors offset:0 atIndex:kMetalTessFactorBufferIndex];
					[compute setBytes:params length:sizeof(params) atIndex:kMetalIndirectParamsBufferIndex];
					dispatch(static_cast<NSUInteger>(patches) * controlPoints);
				}
			}
		}

		if (geometryKernel) {
			if (auto state = computePipeline(geometry)) {
				[compute setComputePipelineState:state];
				bindComputeResources(compute, ShaderType::GEOMETRY);
				if (mVertexBuffer && mVertexBuffer->getBuffer()) {
					[compute setBuffer:mVertexBuffer->getBuffer() offset:0 atIndex:kMetalVertexBufferIndex];
					[compute setBuffer:mVertexBuffer->getBuffer() offset:0 atIndex:kMetalShaderInputBufferIndex];
				}
				if (indexed && mIndexBuffer && mIndexBuffer->getBuffer()) {
					[compute setBuffer:mIndexBuffer->getBuffer() offset:0 atIndex:kMetalShaderIndexBufferIndex];
				}
				dispatch(count);
			}
		}
		[compute endEncoding];
	}

	void DriverMetal::setClearColor(const MATH::Vector4f& color) { mClearColor = color; }
	void DriverMetal::setClearColor(float r, float g, float b, float a) { mClearColor = {r, g, b, a}; }

	void DriverMetal::draw(uint32_t count, uint32_t offset, uint32_t instance) {
		if (mVertexLayout && mCurrentState.mShader && !mCurrentState.mShader->hasTessellation() && !mCurrentState.mShader->hasGeometry()) {
			draw(DrawArguments {count, offset, instance, 0, 0, false});
			return;
		}
		if (count == 0 || instance == 0) {
			return;
		}
		encodePreDraw(count, false);
		ensurePass();
		if (!ensurePipeline()) {
			return;
		}
		applyFixedState();
		bindResources();
		if (!mCurrentEncoder) {
			return;
		}
		auto shader = mCurrentState.mShader;
		if (shader && shader->hasTessellation() && mStageTessFactors) {
			const NSUInteger controlPoints = std::max<NSUInteger>(shader->tessellationControlPoints(), 1);
			const NSUInteger patches = count / controlPoints;
			if (patches == 0) {
				return;
			}
			[mCurrentEncoder setVertexBuffer:mStageVertexOutput offset:0 atIndex:kMetalShaderInputBufferIndex];
			[mCurrentEncoder setVertexBuffer:mStagePatchOutput offset:0 atIndex:kMetalShaderPatchInputBufferIndex];
			[mCurrentEncoder setVertexBuffer:mStageTessFactors offset:0 atIndex:kMetalTessFactorBufferIndex];
			[mCurrentEncoder setTessellationFactorBuffer:mStageTessFactors offset:0 instanceStride:0];
			[mCurrentEncoder drawPatches:controlPoints patchStart:0 patchCount:patches patchIndexBuffer:nil patchIndexBufferOffset:0 instanceCount:instance baseInstance:0];
			return;
		}
		[mCurrentEncoder drawPrimitives:ToPrimitive(mPrimitiveMode) vertexStart:offset vertexCount:count instanceCount:instance];
	}

	void DriverMetal::drawIndexed(uint32_t count, uint32_t offset, uint32_t instance) {
		if (mVertexLayout && mCurrentState.mShader && !mCurrentState.mShader->hasTessellation() && !mCurrentState.mShader->hasGeometry()) {
			draw(DrawArguments {count, offset, instance, 0, 0, true});
			return;
		}
		if (count == 0 || instance == 0 || !mIndexBuffer || !mIndexBuffer->getBuffer()) {
			return;
		}
		encodePreDraw(count, true);
		ensurePass();
		if (!ensurePipeline()) {
			return;
		}
		applyFixedState();
		bindResources();
		if (!mCurrentEncoder) {
			return;
		}
		auto shader = mCurrentState.mShader;
		if (shader && shader->hasTessellation() && mStageTessFactors) {
			const NSUInteger controlPoints = std::max<NSUInteger>(shader->tessellationControlPoints(), 1);
			const NSUInteger patches = count / controlPoints;
			if (patches == 0) {
				return;
			}
			[mCurrentEncoder setVertexBuffer:mStageVertexOutput offset:0 atIndex:kMetalShaderInputBufferIndex];
			[mCurrentEncoder setVertexBuffer:mStagePatchOutput offset:0 atIndex:kMetalShaderPatchInputBufferIndex];
			[mCurrentEncoder setVertexBuffer:mStageTessFactors offset:0 atIndex:kMetalTessFactorBufferIndex];
			[mCurrentEncoder setTessellationFactorBuffer:mStageTessFactors offset:0 instanceStride:0];
			[mCurrentEncoder drawIndexedPatches:controlPoints
									 patchStart:0
									 patchCount:patches
							   patchIndexBuffer:nil
						 patchIndexBufferOffset:0
						controlPointIndexBuffer:mIndexBuffer->getBuffer()
				  controlPointIndexBufferOffset:static_cast<NSUInteger>(offset) * mIndexBuffer->getStride()
								  instanceCount:instance
								   baseInstance:0];
			return;
		}
		const NSUInteger stride = mIndexBuffer->getStride() == 0 ? sizeof(uint32_t) : mIndexBuffer->getStride();
		const MTLIndexType indexType = stride == sizeof(uint16_t) ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32;
		id<MTLBuffer> indexBuffer = mIndexBuffer->getBuffer();
		const NSUInteger indexBytes = (static_cast<NSUInteger>(offset) + count) * stride;
		if (indexBytes > indexBuffer.length || !mVertexBuffer || !mVertexBuffer->getBuffer()) {
			LOG_ERROR << "Metal draw skipped: index or vertex buffer is too small";
			return;
		}
		if (const void* contents = indexBuffer.contents) {
			uint32_t maxIndex = 0;
			if (indexType == MTLIndexTypeUInt16) {
				const auto* indices = reinterpret_cast<const uint16_t*>(static_cast<const uint8_t*>(contents) + static_cast<NSUInteger>(offset) * stride);
				for (uint32_t i = 0; i < count; ++i) {
					maxIndex = std::max(maxIndex, static_cast<uint32_t>(indices[i]));
				}
			} else {
				const auto* indices = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(contents) + static_cast<NSUInteger>(offset) * stride);
				for (uint32_t i = 0; i < count; ++i) {
					maxIndex = std::max(maxIndex, indices[i]);
				}
			}
			const NSUInteger vertexStride = std::max<NSUInteger>(mVertexBuffer->getStride(), 1);
			if ((static_cast<NSUInteger>(maxIndex) + 1) * vertexStride > mVertexBuffer->getBuffer().length) {
				LOG_ERROR << "Metal draw skipped: index " << maxIndex << " is outside the vertex buffer";
				return;
			}
		}
		bindBufferSizeConstants();
		[mCurrentEncoder drawIndexedPrimitives:ToPrimitive(mPrimitiveMode)
									indexCount:count
									 indexType:indexType
								   indexBuffer:mIndexBuffer->getBuffer()
							 indexBufferOffset:static_cast<NSUInteger>(offset) * stride
								 instanceCount:instance];
	}

	void DriverMetal::draw(const MeshInterface& mesh, PrimitiveMode primitive, uint32_t instances) {
		if (instances == 0) {
			return;
		}
		setPrimitiveMode(primitive);
		mesh.bind();
		if (mesh.getIndexCount() > 0) {
			drawIndexed(static_cast<uint32_t>(mesh.getIndexCount()), 0, instances);
		} else {
			draw(static_cast<uint32_t>(mesh.getVertexCount()), 0, instances);
		}
		mesh.unbind();
	}

	void DriverMetal::setPushConstant(ShaderType, uint32_t offset, uint32_t size, const void* data) {
		if (!data || size == 0 || offset + size > mPushConstants.size()) {
			return;
		}
		std::memcpy(mPushConstants.data() + offset, data, size);
		mPushBytes = std::max(mPushBytes, offset + size);
	}

	void DriverMetal::setTexture(size_t bind, std::shared_ptr<TextureInterface> data) {
		mTextures[bind] = std::static_pointer_cast<TextureMetal>(data);
	}

	void DriverMetal::setUniformBuffer(size_t bind, std::shared_ptr<UniformBufferInterface> data) {
		mUniformBuffers[bind] = std::static_pointer_cast<UniformBufferMetal>(data);
	}

	void DriverMetal::setStorageBuffer(size_t bind, std::shared_ptr<StorageBufferInterface> data) {
		mStorageBuffers[bind] = std::static_pointer_cast<StorageBufferMetal>(data);
	}

	void DriverMetal::setTexture(const std::string& name, std::shared_ptr<TextureInterface> data) {
		if (!mCurrentState.mShader) {
			return;
		}
		if (const auto* uniform = FindUniform(*mCurrentState.mShader, name)) {
			setTexture(uniform->mBind, data);
		}
	}

	void DriverMetal::setUniformBuffer(const std::string& name, std::shared_ptr<UniformBufferInterface> data) {
		if (!mCurrentState.mShader) {
			return;
		}
		if (const auto* uniform = FindUniform(*mCurrentState.mShader, name)) {
			setUniformBuffer(uniform->mBind, data);
		}
	}

	void DriverMetal::setStorageBuffer(const std::string& name, std::shared_ptr<StorageBufferInterface> data) {
		if (!mCurrentState.mShader) {
			return;
		}
		if (const auto* uniform = FindUniform(*mCurrentState.mShader, name)) {
			setStorageBuffer(uniform->mBind, data);
		}
	}

	void DriverMetal::setMSAA(bool value) {
		if (mMSAA == value) {
			return;
		}
		mMSAA = value;
		mMsaaColor = nil;
		mDepthTarget.reset();
		endPass();
	}

	std::shared_ptr<UniformBufferInterface> DriverMetal::createUniformBuffer(const void* data, size_t size) {
		auto buffer = std::make_shared<UniformBufferMetal>(size);
		if (data) {
			buffer->setData(data, size);
		}
		return buffer;
	}

	std::shared_ptr<StorageBufferInterface> DriverMetal::createStorageBuffer(const void* data, size_t size, size_t stride) {
		return createStorageBuffer(data, size, stride, BufferUsage::NONE);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTexture(const std::string& path, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		TextureResource descriptor;
		descriptor.path = path;
		descriptor.useMipmap = generateMipmap;
		descriptor.pathTexture.push_back(path);
		return TextureMetal::Create(descriptor, allocator, deleter);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTextureAtlas(const std::string& path, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		return TextureAtlasMetal::CreateAtlas(path, generateMipmap, allocator, deleter);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTexture(const TextureResource& res, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		return TextureMetal::Create(res, allocator, deleter);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTexture(const TextureResource& res, const std::vector<std::vector<uint8_t>>& fileData, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		return TextureMetal::Create(res, fileData, allocator, deleter);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTextureAtlas(const TextureResource& res, const std::vector<std::vector<uint8_t>>& fileData, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		return TextureAtlasMetal::CreateAtlasFromResource(res, fileData, allocator, deleter);
	}

	std::shared_ptr<TextureInterface> DriverMetal::createTexture(const std::string& name, const std::vector<uint8_t>& data, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
		TextureResource res;
		res.path = name;
		res.useMipmap = generateMipmap;
		res.pathTexture.push_back(name);
		return TextureMetal::Create(res, std::vector<std::vector<uint8_t>>{data}, allocator, deleter);
	}

	std::shared_ptr<ShaderInterface> DriverMetal::createShader(const std::string& vertexPath, const std::string& fragmentPath) {
		return IKIGAI::MEMORY::MakeShared<ShaderMetal, IKIGAI::MEMORY::Category::Shader>(vertexPath, fragmentPath);
	}

	std::shared_ptr<ShaderInterface> DriverMetal::createShader(const ShaderResource& res, UTILS::IAllocator* allocator, ShaderDeleter deleter) {
		return AllocateShader<ShaderMetal>(allocator, deleter, res);
	}

	std::shared_ptr<ModelInterface> DriverMetal::createModel(const std::string& path, UTILS::IAllocator* allocator, ModelDeleter deleter) {
		ModelDeleter finalDeleter = [deleter](ModelInterface* model) {
			if (deleter) {
				deleter(model);
			}
			else {
				RESOURCES::ServiceManager::Get<RESOURCES::ModelLoader>().unloadResource(model->getPath());
			}
		};
		return AllocateModel<ModelMetal>(allocator, std::move(finalDeleter), path);
	}

	std::shared_ptr<MaterialInterface> DriverMetal::createMaterial(
		const MaterialResource& res, UTILS::IAllocator* allocator, MaterialDeleter deleter) {
		MaterialDeleter finalDeleter = [deleter](MaterialInterface* material) {
			if (deleter) {
				deleter(material);
			}
			else {
				RESOURCES::ServiceManager::Get<RESOURCES::MaterialLoader>().unloadResource(material->getPath());
			}
		};
		return AllocateMaterial<MaterialMetal>(allocator, std::move(finalDeleter), res);
	}

	std::shared_ptr<FrameBufferInterface> DriverMetal::createFrameBuffer(const std::vector<std::shared_ptr<TextureInterface>>& textures, std::shared_ptr<TextureInterface> depth, unsigned mip, unsigned layer) {
		return std::make_shared<FrameBufferMetal>(textures, depth, mip, layer);
	}

	void DriverMetal::setFrameBuffer(std::shared_ptr<FrameBufferInterface> frameBuffer) {
		if (mCurrentState.mFrameBuffer == frameBuffer) {
			return;
		}
		mCurrentState.mFrameBuffer = frameBuffer;
		endPass();
	}

	void DriverMetal::resetFrameBuffer() {
		if (!mCurrentState.mFrameBuffer) {
			return;
		}
		mCurrentState.mFrameBuffer.reset();
		endPass();
	}

}

#if USE_RAY_TRACING
IKIGAI::RENDER::RayTracingCapabilities IKIGAI::RENDER::DriverMetal::rayTracingCapabilities() const {
	RayTracingCapabilities caps;
	if (@available(macOS 12.0, iOS 15.0, *)) {
		if (mDevice.supportsRaytracing && !std::getenv("IKIGAI_DISABLE_RT")) {
			caps.AccelerationStructure = true;
			caps.RayQuery = !std::getenv("IKIGAI_DISABLE_RAY_QUERY");
			caps.DescriptorIndexing = mDevice.argumentBuffersSupport == MTLArgumentBuffersTier2
				&& mDevice.maxArgumentBufferSamplerCount >= 64;
		}
	}
	return caps;
}
#endif

IKIGAI::RENDER::BindlessCapabilities IKIGAI::RENDER::DriverMetal::bindlessCapabilities() const {
    if (!mDevice || mDevice.argumentBuffersSupport!=MTLArgumentBuffersTier2) return {};
    return {true,true,false,true,true,128,64};
}

void IKIGAI::RENDER::DriverMetal::bindArgumentResources(ShaderType stage,id<MTLComputeCommandEncoder> compute) {
    auto shader=mCurrentState.mShader;
    const auto stageIds=shader->mArgumentIds.find(stage);
    if (stageIds==shader->mArgumentIds.end() || stageIds->second.empty()) return;
    id<MTLArgumentEncoder> encoder = shader->argumentEncoder(stage);
    if (!encoder) throw std::runtime_error("Metal bindless argument encoder unavailable");
    // Each draw gets an immutable slice. Pages retire with the command buffer.
    const NSUInteger alignment = std::max<NSUInteger>(256, encoder.alignment);
    NSUInteger offset = (mArgumentPageOffset + alignment - 1) / alignment * alignment;
    id<MTLBuffer> arguments = mBindlessArgumentBuffers.empty() ? nil : mBindlessArgumentBuffers.back();
    if (!arguments || offset > arguments.length || encoder.encodedLength > arguments.length - offset) {
        arguments = AllocateBufferMetal(mDevice, std::max<NSUInteger>(65536, encoder.encodedLength), MTLResourceStorageModeShared);
        if (!arguments) throw std::runtime_error("Metal bindless argument allocation failed");
        mBindlessArgumentBuffers.push_back(arguments);
        offset = 0;
    }
    mArgumentPageOffset = offset + encoder.encodedLength;
    [encoder setArgumentBuffer:arguments offset:offset];
    for (const auto& uniform : shader->getReflection().mUniforms) {
        if (!(uniform.mShaderMask & static_cast<size_t>(stage)) || uniform.mType==ShaderReflection::UniformType::PUSH_CONSTANT) continue;
        const auto ids=shader->mArgumentIds.at(stage).at(uniform.mBind);
        const auto* table=shader->isBindlessResource(uniform) ? &bindlessTable(uniform,ids.count) : nullptr;
        for (uint32_t i=0;i<ids.count;++i) {
            BindlessResourceEntry entry;
            if (table) entry=table->get(i);
            else if (uniform.mType==ShaderReflection::UniformType::STORAGE_BUFFER) {
                if (auto it=mStorageBuffers.find(uniform.mBind);it!=mStorageBuffers.end()) entry.buffer=it->second;
            } else if (uniform.mType!=ShaderReflection::UniformType::UNIFORM_BUFFER) {
                if (auto it=mTextures.find(uniform.mBind);it!=mTextures.end()) entry.texture=it->second;
            }
            id<MTLResource> resource=nil;
            MTLResourceUsage usage=MTLResourceUsageRead;
            if (uniform.mType==ShaderReflection::UniformType::UNIFORM_BUFFER) {
                const auto buffer=mUniformBuffers.at(uniform.mBind);
                NSUInteger offset=0;const auto snapshot=snapshotUniform(buffer->getBuffer(),offset);
                [encoder setBuffer:snapshot offset:offset atIndex:ids.resource+i];resource=snapshot;
            } else if (entry.texture) {
                const auto texture=std::static_pointer_cast<TextureMetal>(entry.texture);
                [encoder setTexture:texture->getTexture() atIndex:ids.resource+i];resource=texture->getTexture();
                if (uniform.mType==ShaderReflection::UniformType::SAMPLER_2D || uniform.mType==ShaderReflection::UniformType::SAMPLER_CUBE || uniform.mType==ShaderReflection::UniformType::SAMPLER_3D || uniform.mType==ShaderReflection::UniformType::SAMPLER_2D_ARRAY)
                    [encoder setSamplerState:texture->getSampler() atIndex:ids.sampler+i];
                else usage|=MTLResourceUsageWrite;
            } else if (entry.buffer) {
                const auto buffer=std::static_pointer_cast<StorageBufferMetal>(entry.buffer);
                [encoder setBuffer:buffer->getBuffer() offset:0 atIndex:ids.resource+i];resource=buffer->getBuffer();
                if (!uniform.mReadOnly) usage|=MTLResourceUsageWrite;
            } else throw std::runtime_error("Missing Metal bindless/local resource: "+uniform.mName);
            if (compute) [compute useResource:resource usage:usage];
            else [mCurrentEncoder useResource:resource usage:usage];
            mBindlessFrameResources.push_back(entry);
        }
    }
    if (compute) [compute setBuffer:arguments offset:offset atIndex:kMetalBindlessArgumentBufferIndex];
    else if (stage==ShaderType::VERTEX) [mCurrentEncoder setVertexBuffer:arguments offset:offset atIndex:kMetalBindlessArgumentBufferIndex];
    else [mCurrentEncoder setFragmentBuffer:arguments offset:offset atIndex:kMetalBindlessArgumentBufferIndex];
}

void IKIGAI::RENDER::DriverMetal::draw(const DrawArguments& args) {
    if (!args.count || !args.instanceCount) return;
    validateVertexDraw(args);
    auto shader=mCurrentState.mShader;
    if (shader->hasTessellation() || shader->hasGeometry()) {
        if (args.firstInstance || args.baseVertex) throw std::runtime_error("Base offsets for Metal tessellation/geometry are unavailable");
        if (args.indexed) drawIndexed(args.count,args.first,args.instanceCount);
        else draw(args.count,args.first,args.instanceCount);
        return;
    }
    ensurePass();if (!ensurePipeline()) throw std::runtime_error("Metal pipeline unavailable");
    applyFixedState();bindResources();
    if (args.indexed) {
        if (!mIndexBuffer) throw std::runtime_error("Index buffer missing");
        const auto stride=mIndexBuffer->getStride();
        [mCurrentEncoder drawIndexedPrimitives:ToPrimitive(mPrimitiveMode) indexCount:args.count
            indexType:stride==2?MTLIndexTypeUInt16:MTLIndexTypeUInt32 indexBuffer:mIndexBuffer->getBuffer()
            indexBufferOffset:NSUInteger(args.first)*stride instanceCount:args.instanceCount
            baseVertex:args.baseVertex baseInstance:args.firstInstance];
    } else [mCurrentEncoder drawPrimitives:ToPrimitive(mPrimitiveMode) vertexStart:args.first vertexCount:args.count
        instanceCount:args.instanceCount baseInstance:args.firstInstance];
}

#endif
