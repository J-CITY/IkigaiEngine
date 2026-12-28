#ifdef VULKAN_BACKEND
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_vulkan.h"
#include "imgui.h"
#include "renderModule/backends/imgui/imguiBackend.h"
#include "renderModule/backends/vk/driverVk.h"
#include "renderModule/backends/vk/helpers.h"
#include "renderModule/backends/vk/textureVk.h"
#include "windowModule/window/window.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace IKIGAI::IMGUI {
void ConfigureImGuiContext();
}

namespace {
class ImGuiBackendVulkan final : public IKIGAI::IMGUI::IImGuiBackend {
	int mPlatformFrame = -1;
	ImGui_ImplVulkan_PipelineInfo mPipelineInfo {};
	std::unordered_map<ImTextureID, IKIGAI::RENDER::TextureVk*> mTextures;
	VkFormat mColorFormat = VK_FORMAT_B8G8R8A8_UNORM, mDepthFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;

public:
	bool init(IKIGAI::WINDOW::Window& window, IKIGAI::RENDER::DriverInterface& driver) override {
		IKIGAI::IMGUI::ConfigureImGuiContext();
		if (!ImGui_ImplSDL3_InitForVulkan(window.getSDLWindow())) {
			return false;
		}

		auto* driverVk = static_cast<IKIGAI::RENDER::DriverVk*>(&driver);

		VkDescriptorPoolSize poolSizes[] = { { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
			{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 }, { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 }, { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 } };
		VkDescriptorPoolCreateInfo poolInfo = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
			.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
			.maxSets = 1000,
			.poolSizeCount = static_cast<uint32_t>(std::size(poolSizes)),
			.pPoolSizes = poolSizes };
		VkDescriptorPool pool = VK_NULL_HANDLE;
		if (vkCreateDescriptorPool(*driverVk->mDevice, &poolInfo, nullptr, &pool) != VK_SUCCESS) {
			return false;
		}
		driverVk->mImguiPool = pool;

		ImGui_ImplVulkan_InitInfo initInfo = {};
		initInfo.Instance = *driverVk->mInstance;
		initInfo.PhysicalDevice = *driverVk->mPhysicalDevice;
		initInfo.Device = *driverVk->mDevice;
		initInfo.QueueFamily = driverVk->mQueueFamilyIndex;
		initInfo.ApiVersion = driverVk->mDeviceApiVersion;
		initInfo.Queue = *driverVk->mQueue;
		initInfo.CheckVkResultFn = [](VkResult result) { IKIGAI::RENDER::UtilityVk::GetDriver()->checkFrameResult(result, "ImGui Vulkan"); };
		initInfo.DescriptorPool = driverVk->mImguiPool;
		initInfo.PipelineInfoMain.Subpass = 0;
		initInfo.MinImageCount = 3;
		initInfo.ImageCount = std::max(3u, IKIGAI::RENDER::DriverInterface::settings.framesInFlight);
		initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
		initInfo.UseDynamicRendering = true;

		static auto swapchainImageFormat = VK_FORMAT_B8G8R8A8_UNORM;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &swapchainImageFormat;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;
		initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.stencilAttachmentFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;

		ImGui_ImplVulkan_LoadFunctions(
			driverVk->mDeviceApiVersion,
			[](const char* functionName, void* vulkanInstance) {
				if (strcmp("vkCmdBeginRenderingKHR", functionName) == 0) {
					return vkGetInstanceProcAddr(*(reinterpret_cast<VkInstance*>(vulkanInstance)), "vkCmdBeginRendering");
				}
				if (strcmp("vkCmdEndRenderingKHR", functionName) == 0) {
					return vkGetInstanceProcAddr(*(reinterpret_cast<VkInstance*>(vulkanInstance)), "vkCmdEndRendering");
				}
				return vkGetInstanceProcAddr(*(reinterpret_cast<VkInstance*>(vulkanInstance)), functionName);
			},
			&initInfo.Instance);

		mPipelineInfo = initInfo.PipelineInfoMain;
		mPipelineInfo.PipelineRenderingCreateInfo.pColorAttachmentFormats = &mColorFormat;
		return ImGui_ImplVulkan_Init(&initInfo);
	}

	void shutdown() override {
		auto* driverVk = IKIGAI::RENDER::UtilityVk::GetDriver();
		if (ImGui::GetCurrentContext() && ImGui::GetIO().BackendRendererUserData) {
			ImGui_ImplVulkan_Shutdown();
		}
		if (driverVk && driverVk->mImguiPool) {
			vkDestroyDescriptorPool(*driverVk->mDevice, driverVk->mImguiPool, nullptr);
			driverVk->mImguiPool = VK_NULL_HANDLE;
		}
		if (ImGui::GetCurrentContext()) {
			if (ImGui::GetIO().BackendPlatformUserData) {
				ImGui_ImplSDL3_Shutdown();
			}
			ImGui::DestroyContext();
		}
	}

	void newFrame() override {
		ImGui_ImplVulkan_NewFrame();
		ImGui_ImplSDL3_NewFrame();
		ImGui::NewFrame();
	}

	void endFrame() override {
		ImGui::Render();
	}

	void renderDrawData() override {
		renderDrawDataTo({});
	}
	void renderDrawDataTo(std::shared_ptr<IKIGAI::RENDER::FrameBufferInterface> target) override {
		auto* driverVk = IKIGAI::RENDER::UtilityVk::GetDriver();
		if (!driverVk || !ImGui::GetDrawData()) {
			return;
		}
		// Editor draw lists are built before scene rendering, which may change
		// attachment layouts again. Prepare the actual sampled images at consumption.
		driverVk->joinGraphCompute();
		driverVk->deactivateRenderPass();
		for (const auto* viewport : ImGui::GetPlatformIO().Viewports) {
			if (!viewport->DrawData) {
				continue;
			}
			for (const auto* list : viewport->DrawData->CmdLists) {
				for (const auto& command : list->CmdBuffer) {
					const auto texture = mTextures.find(command.GetTexID());
					if (texture != mTextures.end()) {
						texture->second->setState(driverVk->getCurrentFrame().mCommandBuffer, vk::ImageLayout::eGeneral);
					}
				}
			}
		}
		driverVk->renderGraphBarrier(false);
		const auto format = target ? VK_FORMAT_R8G8B8A8_UNORM : static_cast<VkFormat>(driverVk->mSurfaceFormat.format);
		const auto depth = target && !target->getDepth() ? VK_FORMAT_UNDEFINED : VK_FORMAT_D32_SFLOAT_S8_UINT;
		if (format != mColorFormat || depth != mDepthFormat) {
			driverVk->deactivateRenderPass();
			mColorFormat = format;
			mDepthFormat = depth;
			mPipelineInfo.PipelineRenderingCreateInfo.depthAttachmentFormat = depth;
			mPipelineInfo.PipelineRenderingCreateInfo.stencilAttachmentFormat = depth;
			ImGui_ImplVulkan_CreateMainPipeline(&mPipelineInfo);
		}
		if (target) {
			driverVk->setFrameBuffer(target);
		}
		else {
			driverVk->resetFrameBuffer();
		}
		driverVk->activateRenderPass();
		ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), *driverVk->getCurrentFrame().mCommandBuffer);
		driverVk->invalidateCommandState();
		ImGuiIO& io = ImGui::GetIO();
		// Initialization and offscreen work may submit the same UI draw data more than once.
		const int imguiFrame = ImGui::GetFrameCount();
		if ((io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) && mPlatformFrame != imguiFrame) {
			mPlatformFrame = imguiFrame;
			ImGui::UpdatePlatformWindows();
			if (ImGui::GetPlatformIO().Viewports.Size > 1) {
				// Detached windows sample engine textures. Their layout transitions and
				// producers must reach the shared queue before ImGui submits its draws.
				driverVk->joinGraphCompute();
				driverVk->renderGraphBarrier(false);
				driverVk->splitGraphGraphics(0);
			}
			ImGui::RenderPlatformWindowsDefault();
			// The final engine submission follows the platform windows, so its fence
			// also protects textures and descriptors referenced by those windows.
		}
	}

	void* registerGpuTexture(IKIGAI::RENDER::TextureInterface& texture) override {
		auto& textureVk = static_cast<IKIGAI::RENDER::TextureVk&>(texture);
		if (!textureVk.mDescriptorSet) {
			textureVk.mDescriptorSet = ImGui_ImplVulkan_AddTexture(*textureVk.mSampler, *textureVk.mImageView, VK_IMAGE_LAYOUT_GENERAL);
		}
		mTextures[reinterpret_cast<ImTextureID>(textureVk.mDescriptorSet)] = &textureVk;
		return reinterpret_cast<void*>(textureVk.mDescriptorSet);
	}
	void unregisterGpuTexture(IKIGAI::RENDER::TextureInterface& texture) override {
		const auto& textureVk = static_cast<IKIGAI::RENDER::TextureVk&>(texture);
		mTextures.erase(reinterpret_cast<ImTextureID>(textureVk.mDescriptorSet));
	}

	void invalidateDeviceObjects() override { }

	void processEvent(const void* sdlEvent) override {
		ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(sdlEvent));
	}
};
}

std::unique_ptr<IKIGAI::IMGUI::IImGuiBackend> CreateImGuiBackendVulkan() {
	return std::make_unique<ImGuiBackendVulkan>();
}
#endif
