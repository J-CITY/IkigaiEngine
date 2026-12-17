#include "driverVk.h"
#include "frameBufferVk.h"
#include "textureVk.h"
#include "util_oxr.h"
#include "utilsModule/memory/resourceAllocator.h"

namespace IKIGAI::RENDER {
void DriverVk::initializeEyeFrames() {
	auto& context = getCurrentSwapchainContext();
	context.width = mWidth;
	context.height = mHeight;
	// Command slots rotate independently of the runtime's per-eye image indices.
	auto commands = mDevice.allocateCommandBuffers({ *mCommandPool, vk::CommandBufferLevel::ePrimary, settings.framesInFlight });
	for (auto& command : commands) {
		auto& frame = context.frames.emplace_back();
		frame.fence = std::make_shared<vk::raii::Fence>(mDevice.createFence({ vk::FenceCreateFlagBits::eSignaled }));
		frame.mCommandBuffer = std::move(command);
	}
}

uint32_t DriverVk::eyeViewMask() const {
	return mEye && !mCurrentState.mFrameBuffer && settings.xrMultiview ? 3u : 0u;
}

void DriverVk::beginEye(const _render_target_t& target) {
	requireOwnerThread();
	auto& frame = getCurrentFrame();
	if (frame.mFrameBuffer || !working || !target.image) {
		throw std::logic_error("Invalid OpenXR eye acquisition");
	}
	auto& eye = mEyeTargets[target.image];
	if (!eye.framebuffer) {
		const auto layers = settings.xrMultiview ? 2u : 1u;
		const auto format = vk::Format(target.format);
		const auto colorCaps = mPhysicalDevice.getImageFormatProperties(
			format, vk::ImageType::e2D, vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eColorAttachment, {});
		const auto depthCaps = mPhysicalDevice.getImageFormatProperties(
			vk::Format::eD32Sfloat, vk::ImageType::e2D, vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eDepthStencilAttachment, {});
		const auto supported = colorCaps.sampleCounts & depthCaps.sampleCounts;
		for (auto samples : { vk::SampleCountFlagBits::e4, vk::SampleCountFlagBits::e2 }) {
			if (settings.xrSamples >= static_cast<unsigned>(samples) && (supported & samples)) {
				eye.samples = samples;
				break;
			}
		}
		LOGI("OpenXR Vulkan layers=%u MSAA=%u FFR=%d", layers, unsigned(eye.samples), int(target.densityMap != VK_NULL_HANDLE));
		auto color = MEMORY::MakeShared<TextureVk, MEMORY::Category::Texture>(
			target.width, target.height, format, vk::Image(target.image), layers, vk::SampleCountFlagBits::e1);
		// Only the resolve image belongs to OpenXR. Serial eye passes on the same queue
		// can reuse the depth and multisample attachments across swapchain images.
		std::shared_ptr<TextureInterface> depthTexture;
		std::shared_ptr<TextureInterface> attachment;
		for (const auto& [image, cached] : mEyeTargets) {
			if (!cached.framebuffer || cached.samples != eye.samples) {
				continue;
			}
			const auto& previous = cached.framebuffer->getTextures().front();
			if (previous->getWidth() == color->getWidth() && previous->getHeight() == color->getHeight()
				&& previous->getFormat() == color->getFormat()) {
				depthTexture = cached.framebuffer->getDepth();
				if (cached.resolve) {
					attachment = previous;
				}
				break;
			}
		}
		if (eye.samples == vk::SampleCountFlagBits::e1) {
			attachment = std::move(color);
		}
		else {
			eye.resolve = std::move(color);
			if (!attachment) {
				attachment = MEMORY::MakeShared<TextureVk, MEMORY::Category::Texture>(
					target.width, target.height, format, vk::Image {}, layers, eye.samples);
			}
		}
		if (!depthTexture) {
			depthTexture = MEMORY::MakeShared<TextureVk, MEMORY::Category::Texture>(
				target.width, target.height, vk::Format::eD32Sfloat, vk::Image {}, layers, eye.samples);
		}
		eye.framebuffer = std::make_shared<FrameBufferVk>(std::vector<std::shared_ptr<TextureInterface>> { attachment }, depthTexture);
		if (target.densityMap) {
			eye.densityView = UtilityVk::CreateImageView(target.densityMap, vk::Format::eR8G8Unorm, vk::ImageAspectFlagBits::eColor, layers,
				layers > 1 ? vk::ImageViewType::e2DArray : vk::ImageViewType::e2D);
		}
	}
	renderGraphBarrier(false);
	mEye = &eye;
	if (eye.resolve) {
		eye.resolve->setState(frame.mCommandBuffer, vk::ImageLayout::eColorAttachmentOptimal);
	}
	frame.mFrameBuffer = eye.framebuffer;
	mEyeDensityView = *eye.densityView;
	auto& context = getCurrentSwapchainContext();
	context.width = mWidth = target.width;
	context.height = mHeight = target.height;
	mCurrentState.mFrameBuffer.reset();
	invalidateCommandState();
	auto color = std::static_pointer_cast<TextureVk>(frame.mFrameBuffer->getTextures().front());
	color->setState(frame.mCommandBuffer, vk::ImageLayout::eColorAttachmentOptimal);
	color->mDiscardAliasContents = true;
	std::static_pointer_cast<TextureVk>(frame.mFrameBuffer->getDepth())->mDiscardAliasContents = true;
}

void DriverVk::endEye() {
	requireOwnerThread();
	deactivateRenderPass();
	auto& frame = getCurrentFrame();
	auto color = std::static_pointer_cast<TextureVk>(frame.mFrameBuffer->getTextures().front());
	color->setState(frame.mCommandBuffer, vk::ImageLayout::eColorAttachmentOptimal);
	mEye = nullptr;
	mEyeDensityView = nullptr;
	mCurrentState.mFrameBuffer.reset();
	frame.mFrameBuffer.reset();
}
}
