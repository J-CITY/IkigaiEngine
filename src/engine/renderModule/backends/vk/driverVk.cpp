#include "utilsModule/memory/resourceAllocator.h"

#include "captureModule/screenshot.h"
#include "coreModule/config.h"
#include "driverVk.h"
#include "renderModule/backends/driverFactory.h"
#include "renderModule/backends/interface/pipelineCacheStorage.h"
#include "traceModule/trace.h"
#include "utilsModule/time/loadTimer.h"
#include "vertexFormatsVk.h"
#ifdef IKIGAI_USE_STREAMLINE
#include "../streamlineRuntime.h"
#include <SDL3/SDL_properties.h>
#include <vulkan/vulkan_win32.h>
#endif
#include "vulkanLoader.h"
#if defined(__APPLE__)
#include <dlfcn.h>
#endif
// #include "Render/vk/raytracing/dw/include/macros.h"
#ifdef VULKAN_BACKEND
#ifndef OCULUS
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_vulkan.h>
#endif
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#ifndef OCULUS
#include "backends/imgui_impl_vulkan.h"
#endif
#include "renderModule/backends/imgui/imguiBackend.h"
#include "renderModule/backends/interface/pixelFormatConversion.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
#include "utilsModule/crashReport.h"
#include "utilsModule/log/loggerDefine.h"

// #include "raytracing/dw/include/extensions_vk.h"

#include <algorithm>
#include <array>
#include <assimp/Importer.hpp>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

#include "frameBufferVk.h"
#include "materialVk.h"
#include "modelVk.h"
#include "resourceModule/materialManager.h"
#include "resourceModule/modelManager.h"
#include "resourceModule/serviceManager.h"
#include "shaderVk.h"
#include "storageBufferVk.h"
#include "textureVk.h"
#include "uniformBufferVk.h"
#ifndef OCULUS
#include <../../3rd/imgui/imgui/imgui.h>
#endif
#include <assimp/postprocess.h>
// #include "../../GUI.h"

#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <windowModule/window/window.h>

using namespace IKIGAI;
using namespace IKIGAI::RENDER;

#if defined(DEBUG) || defined(_DEBUG)
VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity, VkDebugUtilsMessageTypeFlagsEXT messageTypes,
	VkDebugUtilsMessengerCallbackDataEXT const* pCallbackData, void* /*pUserData*/) {
#if !defined(NDEBUG)
	if (pCallbackData->messageIdNumber == 648835635) {
		// UNASSIGNED-khronos-Validation-debug-build-warning-message
		return VK_FALSE;
	}
	if (pCallbackData->messageIdNumber == 767975156) {
		// UNASSIGNED-BestPractices-vkCreateInstance-specialuse-extension
		return VK_FALSE;
	}
#endif
	// Vulkan loader noise caused by third-party overlay layers installed on the machine
	// (GOG Galaxy / FPS Monitor / duplicate RenderDoc layer). Not an application problem.
	if (pCallbackData->pMessageIdName && std::string_view(pCallbackData->pMessageIdName) == "Loader Message" && pCallbackData->pMessage) {
		const std::string_view msg(pCallbackData->pMessage);
		if (msg.find("does not conform to naming standard") != std::string_view::npos
			|| msg.find("because it is a duplicate of") != std::string_view::npos) {
			return VK_FALSE;
		}
	}

	std::cerr << vk::to_string(static_cast<vk::DebugUtilsMessageSeverityFlagBitsEXT>(messageSeverity)) << ": "
			  << vk::to_string(static_cast<vk::DebugUtilsMessageTypeFlagsEXT>(messageTypes)) << ":\n";
	std::cerr << "\t" << "messageIdName   = <" << pCallbackData->pMessageIdName << ">\n";
	std::cerr << "\t" << "messageIdNumber = " << pCallbackData->messageIdNumber << "\n";
	std::cerr << "\t" << "message         = <" << pCallbackData->pMessage << ">\n";
	if (pCallbackData->queueLabelCount > 0) {
		std::cerr << "\t" << "Queue Labels:\n";
		for (uint32_t i = 0; i < pCallbackData->queueLabelCount; i++) {
			std::cerr << "\t\t" << "labelName = <" << pCallbackData->pQueueLabels[i].pLabelName << ">\n";
		}
	}
	if (pCallbackData->cmdBufLabelCount > 0) {
		std::cerr << "\t" << "CommandBuffer Labels:\n";
		for (uint32_t i = 0; i < pCallbackData->cmdBufLabelCount; i++) {
			std::cerr << "\t\t" << "labelName = <" << pCallbackData->pCmdBufLabels[i].pLabelName << ">\n";
		}
	}
	if (pCallbackData->objectCount > 0) {
		std::cerr << "\t" << "Objects:\n";
		for (uint32_t i = 0; i < pCallbackData->objectCount; i++) {
			std::cerr << "\t\t" << "Object " << i << "\n";
			std::cerr << "\t\t\t" << "objectType   = " << vk::to_string(static_cast<vk::ObjectType>(pCallbackData->pObjects[i].objectType)) << "\n";
			std::cerr << "\t\t\t" << "objectHandle = " << pCallbackData->pObjects[i].objectHandle << "\n";
			if (pCallbackData->pObjects[i].pObjectName) {
				std::cerr << "\t\t\t" << "objectName   = <" << pCallbackData->pObjects[i].pObjectName << ">\n";
			}
		}
	}

	if (vk::DebugUtilsMessageSeverityFlagBitsEXT::eError == static_cast<vk::DebugUtilsMessageSeverityFlagBitsEXT>(messageSeverity)) {
		int a = 0;
	}
	return VK_TRUE;
}
#endif

static const std::unordered_map<PixelFormat, vk::Format> FormatMap = {
	{ PixelFormat::R_FLOAT, vk::Format::eR32Sfloat },
	{ PixelFormat::RG_FLOAT, vk::Format::eR32G32Sfloat },
	{ PixelFormat::RGB_FLOAT, vk::Format::eR32G32B32Sfloat },
	{ PixelFormat::RGBA_FLOAT, vk::Format::eR32G32B32A32Sfloat },
	{ PixelFormat::R_INT, vk::Format::eR8Unorm },
	{ PixelFormat::RG_INT, vk::Format::eR8G8Unorm },
	{ PixelFormat::RGB_INT, vk::Format::eR8G8B8Unorm },
	{ PixelFormat::RGBA_INT, vk::Format::eR8G8B8A8Unorm },
	{ PixelFormat::R32_INT, vk::Format::eR32Sint },
	{ PixelFormat::RG32_INT, vk::Format::eR32G32Sint },
	{ PixelFormat::RGB32_INT, vk::Format::eR32G32B32Sint },
	{ PixelFormat::RGBA32_INT, vk::Format::eR32G32B32A32Sint },
	{ PixelFormat::BGRA_INT, vk::Format::eB8G8R8A8Unorm },
	{ PixelFormat::DEPTH_24_UNORM_STENCIL_8_UINT, vk::Format::eD24UnormS8Uint },
	{ PixelFormat::DEPTH32_FLOAT, vk::Format::eD32Sfloat },
	{ PixelFormat::DEPTH_32_FLOAT_STENCIL_8_UINT, vk::Format::eD32SfloatS8Uint },
	{ PixelFormat::RGBA16_FLOAT, vk::Format::eR16G16B16A16Sfloat },
	{ PixelFormat::RG16_FLOAT, vk::Format::eR16G16Sfloat },
	{ PixelFormat::R16_FLOAT, vk::Format::eR16Sfloat },
	{ PixelFormat::R11G11B10_FLOAT, vk::Format::eB10G11R11UfloatPack32 },
};

void DriverVk::retireShaderPipelines(size_t shaderId) {
	if (mBoundPipelineKey && mBoundPipelineKey->shaderId == shaderId) {
		mBoundPipelineKey.reset();
	}
	if (mBoundComputePipelineKey && mBoundComputePipelineKey->shaderId == shaderId) {
		mBoundComputePipelineKey.reset();
	}
	for (auto state = mStates.begin(); state != mStates.end();) {
		if (state->first.shaderId == shaderId) {
#if IKIGAI_ENABLE_MEMORY_TRACKING
			const auto handle = PROFILER::GpuHandleValue(static_cast<VkPipeline>(*state->second));
			if (auto token = mGpuPipelines.extract(handle); !token.empty()) {
				token.mapped().markPending();
				destroyDeferred(std::make_shared<PROFILER::GpuAllocationToken>(std::move(token.mapped())));
			}
#endif
			destroyDeferred(std::move(state->second));
			state = mStates.erase(state);
		}
		else {
			++state;
		}
	}
}

DriverVk::VolkInitializer::VolkInitializer() {
#ifdef IKIGAI_USE_STREAMLINE
	try {
		Runtime = AcquireStreamline(sl::RenderAPI::eVulkan);
	} catch (const std::exception& e) {
		std::cerr << "STREAMLINE_UNAVAILABLE " << e.what() << '\n';
	}
#endif
#if defined(__APPLE__)
	if (const char* path = FindVulkanLoaderPath()) {
		void* module = dlopen(path, RTLD_NOW | RTLD_LOCAL);
		auto* getInstanceProcAddr = module ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(module, "vkGetInstanceProcAddr")) : nullptr;
		if (getInstanceProcAddr) {
			volkInitializeCustom(getInstanceProcAddr);
			return;
		}
	}
#endif
	if (volkInitialize() != VK_SUCCESS) {
		throw std::runtime_error("Failed to initialize volk. On macOS install the loader and MoltenVK: brew install vulkan-loader molten-vk");
	}
}

DriverVk::DriverVk() {
#ifdef IKIGAI_USE_STREAMLINE
	mDlssRuntime = mVolkInit.Runtime;
#endif
	UtilityVk::mDriver = this;
#ifdef OCULUS
	try {
		DriverVk::init();
	} catch (...) {
		RESOURCES::ServiceManager::Get<WINDOW::Window>().unbindVulkan();
		throw;
	}
#else
	DriverVk::init();
#endif
	initializePipelineCache();
}

void DriverVk::initializePipelineCache() noexcept {
	try {
		VkPhysicalDeviceProperties properties {};
		vkGetPhysicalDeviceProperties(*mPhysicalDevice, &properties);
		mPipelineCacheFeedback = std::getenv("IKIGAI_PROFILE_PIPELINE_CACHE") && mInstanceApiVersion >= VK_API_VERSION_1_3
			&& properties.apiVersion >= VK_API_VERSION_1_3;
		std::ostringstream key;
		key << std::hex << properties.vendorID << '-' << properties.deviceID << '-' << properties.driverVersion << '-';
		for (const auto byte : properties.pipelineCacheUUID) {
			key << std::setw(2) << std::setfill('0') << static_cast<unsigned>(byte);
		}
		mPipelineCacheDeviceKey = key.str();
		auto bytes = PIPELINE_CACHE::Read(PIPELINE_CACHE::Backend::Vulkan, mPipelineCacheDeviceKey);
		VkPipelineCacheHeaderVersionOne header {};
		bool valid = bytes.size() >= sizeof(header);
		if (valid) {
			std::memcpy(&header, bytes.data(), sizeof(header));
			valid = header.headerSize >= sizeof(header) && header.headerSize <= bytes.size()
				&& header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && header.vendorID == properties.vendorID
				&& header.deviceID == properties.deviceID && std::memcmp(header.pipelineCacheUUID, properties.pipelineCacheUUID, VK_UUID_SIZE) == 0;
		}
		VkPipelineCacheCreateInfo info { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
		if (valid) {
			info.initialDataSize = bytes.size();
			info.pInitialData = bytes.data();
		}
		VkPipelineCache cache = VK_NULL_HANDLE;
		auto result = vkCreatePipelineCache(*mDevice, &info, nullptr, &cache);
		bool accepted = valid && result == VK_SUCCESS;
		if (result != VK_SUCCESS && valid) {
			info.initialDataSize = 0;
			info.pInitialData = nullptr;
			result = vkCreatePipelineCache(*mDevice, &info, nullptr, &cache);
		}
		if (result == VK_SUCCESS) {
			mPipelineCache = vk::raii::PipelineCache(mDevice, cache);
		}
		if (std::getenv("IKIGAI_PROFILE_PIPELINE_CACHE")) {
			std::cerr << "PSO_DISK_CACHE backend=vulkan load=" << (accepted ? "valid" : "empty-or-invalid") << " result=" << static_cast<int>(result)
					  << '\n';
		}
	} catch (...) {
		// The cache is optional; pipeline creation can proceed without it.
	}
}

void DriverVk::savePipelineCache() noexcept {
	if (!*mPipelineCache || hasGpuFailure()) {
		return;
	}
	try {
		size_t size = 0;
		auto result = vkGetPipelineCacheData(*mDevice, *mPipelineCache, &size, nullptr);
		if (result != VK_SUCCESS || size == 0 || size > PIPELINE_CACHE::MaxBlobBytes) {
			return;
		}
		std::vector<uint8_t> bytes(size);
		result = vkGetPipelineCacheData(*mDevice, *mPipelineCache, &size, bytes.data());
		const bool saved = result == VK_SUCCESS && size <= bytes.size()
			&& PIPELINE_CACHE::Write(PIPELINE_CACHE::Backend::Vulkan, mPipelineCacheDeviceKey, std::span<const uint8_t>(bytes.data(), size));
		if (std::getenv("IKIGAI_PROFILE_PIPELINE_CACHE")) {
			std::cerr << "PSO_DISK_CACHE backend=vulkan save=" << (saved ? "ok" : "failed") << " bytes=" << size << '\n';
		}
	} catch (...) {
		// Preserve any previous cache when serialization fails.
	}
}

DriverVk::~DriverVk() {
#if IKIGAI_ENABLE_MEMORY_TRACKING
	if (mMemorySampler) {
		mMemorySampler->disable();
	}
#endif
	try {
		if (!mShuttingDown && working && !hasGpuFailure() && std::uncaught_exceptions() == 0) {
			DriverVk::end();
		}
	} catch (const std::exception& error) {
		std::cerr << "Vulkan final submission failed: " << error.what() << '\n';
	}
	drainForShutdown();
	savePipelineCache();
	mPipelineCache.clear();
	// Readback staging buffers are VMA allocations: release them while the allocator exists.
	mPendingReadbacks.clear();

	mShuttingDown = true;
	mFrameGeneration.reset();
#ifdef IKIGAI_USE_STREAMLINE
	for (auto& [_, ctx] : mSwapchains) {
		if (ctx.sdkDestroy) {
			mCurrentState.mFrameBuffer.reset();
			for (auto& frame : ctx.frames) {
				frame.mFrameBuffer.reset();
			}
			for (auto& frame : ctx.frames) {
				frame.destroyDeferred.clear();
			}
			ctx.frames.clear();
			ctx.sdkDestroy();
			ctx.sdkDestroy = {};
		}
		if (ctx.sdkDestroySurface && *ctx.surface) {
			mCurrentState.mFrameBuffer.reset();
			for (auto& frame : ctx.frames) {
				frame.mFrameBuffer.reset();
			}
			for (auto& frame : ctx.frames) {
				frame.destroyDeferred.clear();
			}
			ctx.frames.clear();
			ctx.swapchain = nullptr;
			auto surface = ctx.surface.release();
			ctx.sdkDestroySurface(surface);
			ctx.sdkDestroySurface = {};
		}
	}
	if (mDlssRuntime) {
		std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime)->close();
	}
#endif
	mVertexBuffer.reset();
	mBindlessFrameResources.clear();
	mBindlessTables.clear();
	mVertexStreams.clear();
	mIndexBuffer.reset();
	mUniformBuffers.clear();
	mRecordedUniformSnapshots.clear();
	mStorageBuffers.clear();
	mTextures.clear();
	mStorageImageBindings.clear();
	mCurrentState = {};
	mStates.clear();
#if IKIGAI_ENABLE_MEMORY_TRACKING
	mGpuPipelines.clear();
#endif
	mRayTracingFrameResources.clear();
	for (auto& [_, ctx] : mSwapchains) {
		for (auto& frame : ctx.frames) {
			frame.destroyDeferred.clear();
		}
	}
	mSwapchains.clear();
#ifdef OCULUS
	mEyeTargets.clear();
	RESOURCES::ServiceManager::Get<WINDOW::Window>().unbindVulkan();
#endif
	mDlssRuntime.reset();

#if defined(DEBUG) || defined(_DEBUG)
	if (mAllocator) {
		VmaTotalStatistics stats {};
		vmaCalculateStatistics(mAllocator, &stats);
		std::cerr << "VMA shutdown: allocations=" << stats.total.statistics.allocationCount << " bytes=" << stats.total.statistics.allocationBytes
				  << std::endl;
		LOG_INFO << "VMA shutdown: allocations=" << stats.total.statistics.allocationCount << " bytes=" << stats.total.statistics.allocationBytes;
	}
#endif
	if (mAllocator) {
#if IKIGAI_ENABLE_MEMORY_TRACKING
		const auto snapshot = PROFILER::GpuMemoryProfiler::instance().captureSnapshot();
		const auto live = std::count_if(snapshot.allocations.begin(), snapshot.allocations.end(), [this](const auto& record) {
			return record.info.backend == PROFILER::GpuBackend::Vulkan && record.info.device == reinterpret_cast<uintptr_t>(mAllocator);
		});
		LOG_INFO << "GPU_MEMORY_SHUTDOWN backend=vulkan records=" << live;
		std::cerr << "GPU_MEMORY_SHUTDOWN backend=vulkan records=" << live << std::endl;
#endif
		vmaDestroyAllocator(mAllocator);
		mAllocator = nullptr;
	}
}

vk::raii::DescriptorPool DriverVk::createDrawDescriptorPool() {
	const std::array<vk::DescriptorPoolSize, 4> sizes
		= { { { vk::DescriptorType::eUniformBuffer, 2048 }, { vk::DescriptorType::eStorageBuffer, 1024 },
		{ vk::DescriptorType::eCombinedImageSampler, 4096 }, { vk::DescriptorType::eStorageImage, 4096 } } };
	return mDevice.createDescriptorPool(
		vk::DescriptorPoolCreateInfo().setFlags(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet).setMaxSets(512).setPoolSizes(sizes));
}

void DriverVk::init() {
	// auto all_extensions = mContext.enumerateInstanceExtensionProperties();
	//
	// for (auto extension : all_extensions) {
	//	//	std::cout << extension.extensionName << std::endl;
	// }
	//
	// auto all_layers = mContext.enumerateInstanceLayerProperties();
	//
	// for (auto layer : all_layers) {
	//	//	std::cout << layer.layerName << std::endl;
	// }
	auto& win = RESOURCES::ServiceManager::Get<WINDOW::Window>();
	bool enableValidation = false;
#if defined(DEBUG) || defined(_DEBUG)
	std::vector validationLayers = { "VK_LAYER_KHRONOS_validation" };
	enableValidation = checkValidationLayerSupport(validationLayers);
	if (!enableValidation) {
		std::cerr << "VK_LAYER_KHRONOS_validation is not installed; continuing without it. "
				  << "brew install vulkan-validationlayers\n";
	}
#endif

	//	auto extensions = {
	//		VK_KHR_SURFACE_EXTENSION_NAME,
	// #if defined(DEBUG) || defined(_DEBUG)
	//		VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
	// #endif
	//	};

	std::vector<const char*> extensions;
#ifndef OCULUS
	Uint32 extensionCount = 0;
	if (const char* const* names = SDL_Vulkan_GetInstanceExtensions(&extensionCount)) {
		extensions.assign(names, names + extensionCount);
	}
	extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
#endif
	configureUpscalerInstanceExtensions(extensions);
	if (enableValidation) {
		extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
	}
	// MoltenVK is a portability driver. The loader hides it unless this extension
	// and VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR are both set.
	const bool portabilityEnumeration = checkInstanceExtensionSupport({ VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME });
	if (portabilityEnumeration) {
		extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
	}
	if (!checkInstanceExtensionSupport(extensions)) {
		throw std::runtime_error("VkInstance doesn't support the required extensions");
	}

	vk::ApplicationInfo applicationInfo {};
	mInstanceApiVersion = std::min(mContext.enumerateInstanceVersion(), uint32_t(VK_API_VERSION_1_4));
#ifdef OCULUS
	mInstanceApiVersion = win.vulkanApiVersion(mInstanceApiVersion);
#endif
	if (mInstanceApiVersion < VK_API_VERSION_1_3) {
		throw std::runtime_error("Vulkan 1.3 or newer is required for dynamic rendering");
	}
	applicationInfo.setApiVersion(mInstanceApiVersion);

	vk::InstanceCreateInfo instanceInfo {};
	instanceInfo.setPEnabledExtensionNames(extensions);
	instanceInfo.setPApplicationInfo(&applicationInfo);
	if (portabilityEnumeration) {
		instanceInfo.setFlags(vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR);
	}

#if defined(DEBUG) || defined(_DEBUG)
	if (enableValidation) {
		instanceInfo.setPEnabledLayerNames(validationLayers);
	}

	vk::DebugUtilsMessengerCreateInfoEXT debugMessengerInfo {};
	debugMessengerInfo.setMessageSeverity(vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning | vk::DebugUtilsMessageSeverityFlagBitsEXT::eError);
	debugMessengerInfo.setMessageType(vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral | vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance
		| vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation);
	debugMessengerInfo.setPfnUserCallback(&DebugCallback);

	auto features = { //	vk::ValidationFeatureEnableEXT::eBestPractices,
		// DebugPrintf is disabled: shaders don't use debugPrintfEXT, and enabling it makes the validation layer
		// emit "DebugPrintf logs to the Information severity" and several "Adding Vk...Features to pNext" warnings.
		//	vk::ValidationFeatureEnableEXT::eDebugPrintf,
		//	vk::ValidationFeatureEnableEXT::eGpuAssisted,
		//	vk::ValidationFeatureEnableEXT::eGpuAssistedReserveBindingSlot,
		vk::ValidationFeatureEnableEXT::eSynchronizationValidation
	};

	vk::ValidationFeaturesEXT validationFeatures {};
	validationFeatures.setEnabledValidationFeatures(features);

#endif

#ifdef OCULUS
	mInstance = vk::raii::Instance(mContext, win.createVulkanInstance(instanceInfo));
#else
#if defined(DEBUG) || defined(_DEBUG)
	if (enableValidation) {
		auto structureChain = vk::StructureChain<vk::InstanceCreateInfo, vk::DebugUtilsMessengerCreateInfoEXT, vk::ValidationFeaturesEXT>(
			instanceInfo, debugMessengerInfo, validationFeatures);
		mInstance = mContext.createInstance(structureChain.get<vk::InstanceCreateInfo>());
	}
	else
#endif
	{
		mInstance = mContext.createInstance(instanceInfo);
	}
#endif
	volkLoadInstance(*mInstance);

#if defined(DEBUG) || defined(_DEBUG)
	if (enableValidation) {
		mDebugMessenger = mInstance.createDebugUtilsMessengerEXT(debugMessengerInfo);
	}
#endif

#ifdef OCULUS
	mPhysicalDevice = vk::raii::PhysicalDevice(mInstance, win.vulkanPhysicalDevice(*mInstance));
#else
	auto devices = mInstance.enumeratePhysicalDevices();
	size_t device_index = devices.size();
	auto preferred_device_type
		= vk::PhysicalDeviceType::eDiscreteGpu; // TODO: adapter == Adapter::HighPerformance ? vk::PhysicalDeviceType::eDiscreteGpu :
												// vk::PhysicalDeviceType::eIntegratedGpu;
	for (size_t i = 0; i < devices.size(); i++) {
		auto properties = devices.at(i).getProperties();
		if (properties.apiVersion < VK_API_VERSION_1_3) {
			continue;
		}
		const auto supported = devices.at(i).getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVulkan13Features>();
		const auto& core = supported.get<vk::PhysicalDeviceVulkan13Features>();
		if (!core.dynamicRendering || !core.synchronization2) {
			continue;
		}
		if (device_index == devices.size()) {
			device_index = i;
		}
		if (properties.deviceType == preferred_device_type) {
			device_index = i;
			break;
		}
	}

	if (device_index == devices.size()) {
		throw std::runtime_error("No Vulkan 1.3 device with dynamicRendering and synchronization2");
	}
	mPhysicalDevice = std::move(devices.at(device_index));
#endif
	mDeviceApiVersion = std::min(mInstanceApiVersion, mPhysicalDevice.getProperties().apiVersion);
	if (mDeviceApiVersion < VK_API_VERSION_1_3) {
		throw std::runtime_error("Selected GPU requires Vulkan 1.3 or newer");
	}

	auto properties = mPhysicalDevice.getQueueFamilyProperties();

	for (size_t i = 0; i < properties.size(); i++) {
		if (properties[i].queueFlags & vk::QueueFlagBits::eGraphics) {
			mQueueFamilyIndex = static_cast<uint32_t>(i);
			break;
		}
	}

	if (mQueueFamilyIndex == UINT32_MAX) {
		throw std::runtime_error("Vulkan GPU has no graphics queue");
	}
	auto all_device_extensions = mPhysicalDevice.enumerateDeviceExtensionProperties();

	for (auto device_extension : all_device_extensions) {
		//	std::cout << device_extension.extensionName << std::endl;
	}

	std::vector<const char*> device_extensions;
#ifndef OCULUS
	device_extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
#endif
	const auto supportsExtension = [&](std::string_view name) {
		return std::ranges::any_of(all_device_extensions, [&](const auto& ext) { return name == ext.extensionName.data(); });
	};
	if (supportsExtension(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) {
		device_extensions.push_back(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
	}
#if IKIGAI_ENABLE_MEMORY_TRACKING
	const bool memoryBudget = std::any_of(all_device_extensions.begin(), all_device_extensions.end(),
		[](const auto& extension) { return std::string_view(extension.extensionName) == VK_EXT_MEMORY_BUDGET_EXTENSION_NAME; });
	if (memoryBudget) {
		device_extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
	}
#endif
	for (const auto& device_extension : all_device_extensions) {
		if (std::string_view(device_extension.extensionName) == "VK_KHR_portability_subset") {
			device_extensions.push_back("VK_KHR_portability_subset");
			break;
		}
	}

	// if (features.contains(Feature::Raytracing)) {
	//	device_extensions.push_back(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
	//	device_extensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
	//	device_extensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
	// }

	std::vector<float> queuePriority(1, 1.f);
#if defined(IKIGAI_USE_FSR_FRAME_GENERATION) || defined(IKIGAI_USE_STREAMLINE)
	if (mPhysicalDevice.getQueueFamilyProperties().at(mQueueFamilyIndex).queueCount >= 4) {
		queuePriority.assign(4, 1.f);
	}
#endif

	vk::DeviceQueueCreateInfo queueInfo {};
	queueInfo.setQueueFamilyIndex(mQueueFamilyIndex);
	queueInfo.setQueuePriorities(queuePriority);

	auto deviceFeatures
		= mPhysicalDevice
			  .getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVulkan13Features, vk::PhysicalDeviceExtendedDynamicState3FeaturesEXT>();
	const auto& core13 = deviceFeatures.get<vk::PhysicalDeviceVulkan13Features>();
	if (!core13.dynamicRendering || !core13.synchronization2) {
		throw std::runtime_error("Vulkan requires dynamicRendering and synchronization2");
	}
	const auto& dynamic = deviceFeatures.get<vk::PhysicalDeviceExtendedDynamicState3FeaturesEXT>();
	mDynamicBlend = !std::getenv("IKIGAI_DISABLE_DYNAMIC_BLEND") && supportsExtension(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME)
		&& dynamic.extendedDynamicState3ColorBlendEnable && dynamic.extendedDynamicState3ColorBlendEquation
		&& dynamic.extendedDynamicState3ColorWriteMask;
	if (mDynamicBlend) {
		device_extensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
	}
	std::cout << "Vulkan instance API 1." << VK_API_VERSION_MINOR(mInstanceApiVersion) << ", device API 1." << VK_API_VERSION_MINOR(mDeviceApiVersion)
			  << ", dynamic blend " << mDynamicBlend << '\n';
	configureRayTracing(device_extensions);
	VkPhysicalDeviceVulkan12Features bindlessFeatures { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
	VkPhysicalDeviceFeatures2 bindlessQuery { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
	bindlessQuery.pNext = &bindlessFeatures;
	vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &bindlessQuery);
	const auto& graphicsFamily = properties.at(mQueueFamilyIndex);
	// Presentation SDKs keep their requested queue indices. Use a separate queue for the graph.
	uint32_t graphComputeIndex = 0;
	if (USE_RAY_TRACING && settings.pipelined() && bindlessFeatures.timelineSemaphore) {
		for (uint32_t index = 0; index < properties.size(); ++index) {
			const auto flags = properties[index].queueFlags;
			if ((flags & vk::QueueFlagBits::eCompute) && !(flags & vk::QueueFlagBits::eGraphics) && properties[index].queueCount) {
				mGraphComputeFamily = index;
				break;
			}
		}
		if (mGraphComputeFamily == UINT32_MAX && graphicsFamily.queueCount > queuePriority.size()
			&& (graphicsFamily.queueFlags & vk::QueueFlagBits::eCompute)) {
			mGraphComputeFamily = mQueueFamilyIndex;
			graphComputeIndex = static_cast<uint32_t>(queuePriority.size());
			queuePriority.push_back(1.f);
			queueInfo.setQueuePriorities(queuePriority);
		}
		if (mGraphComputeFamily != UINT32_MAX) {
			mRTCoreFeatures.timelineSemaphore = VK_TRUE;
			if (std::getenv("IKIGAI_PROFILE_GRAPH_QUEUES") && graphicsFamily.timestampValidBits == 64
				&& properties[mGraphComputeFamily].timestampValidBits == 64
				&& std::any_of(all_device_extensions.begin(), all_device_extensions.end(),
					[](const auto& extension) { return std::string_view(extension.extensionName) == VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME; })) {
				device_extensions.push_back(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
				mProfileGraphQueues = true;
			}
		}
	}
	mRTCoreFeatures.runtimeDescriptorArray = bindlessFeatures.runtimeDescriptorArray;
	mRTCoreFeatures.shaderSampledImageArrayNonUniformIndexing = bindlessFeatures.shaderSampledImageArrayNonUniformIndexing;
	mRTCoreFeatures.shaderStorageBufferArrayNonUniformIndexing = bindlessFeatures.shaderStorageBufferArrayNonUniformIndexing;
	// Min/max reduction samplers (HZB); reported by gpuFeatures().SamplerMinMaxReduction.
	mRTCoreFeatures.samplerFilterMinmax = bindlessFeatures.samplerFilterMinmax;
	const auto bindlessLimits = mPhysicalDevice.getProperties().limits;
	// These queried core features are also passed to vkCreateDevice below.
	if (deviceFeatures.get<vk::PhysicalDeviceFeatures2>().features.samplerAnisotropy) {
		mMaxMaterialAnisotropy = static_cast<unsigned>(bindlessLimits.maxSamplerAnisotropy);
	}
	std::cout << "Vulkan material anisotropy limit: " << mMaxMaterialAnisotropy << "x\n";
	mBindlessCapabilities.sampledTextures = bindlessFeatures.shaderSampledImageArrayNonUniformIndexing;
	mBindlessCapabilities.storageBuffers = bindlessFeatures.shaderStorageBufferArrayNonUniformIndexing;
	mBindlessCapabilities.nonUniformIndexing = mBindlessCapabilities.sampledTextures;
	mBindlessCapabilities.runtimeArrays = bindlessFeatures.runtimeDescriptorArray;
	mBindlessCapabilities.maxSampledTextures = std::min({ bindlessLimits.maxPerStageDescriptorSamplers,
		bindlessLimits.maxPerStageDescriptorSampledImages, bindlessLimits.maxDescriptorSetSamplers, bindlessLimits.maxDescriptorSetSampledImages });
	mBindlessCapabilities.maxStorageBuffers
		= std::min(bindlessLimits.maxPerStageDescriptorStorageBuffers, bindlessLimits.maxDescriptorSetStorageBuffers);
	configureGpuFeatures(device_extensions);
	configureUpscalerExtensions(device_extensions);
	configureStreamlineExtensions(device_extensions, false);
	VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT fgAtomics { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT };
#ifdef IKIGAI_USE_FSR_FRAME_GENERATION
	const auto availableFgExtensions = mPhysicalDevice.enumerateDeviceExtensionProperties();
	if (std::any_of(availableFgExtensions.begin(), availableFgExtensions.end(),
			[](const auto& e) { return std::string_view(e.extensionName) == VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME; })) {
		VkPhysicalDeviceFeatures2 fgSupport { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
		fgSupport.pNext = &fgAtomics;
		vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &fgSupport);
		fgAtomics.sparseImageInt64Atomics = VK_FALSE;
		if (fgAtomics.shaderImageInt64Atomics) {
			device_extensions.push_back(VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME);
			auto* tail = reinterpret_cast<VkBaseOutStructure*>(&mRTCoreFeatures);
			while (tail->pNext) {
				tail = tail->pNext;
			}
			tail->pNext = reinterpret_cast<VkBaseOutStructure*>(&fgAtomics);
		}
	}
#endif
	VkPhysicalDeviceOpticalFlowFeaturesNV opticalFlow { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPTICAL_FLOW_FEATURES_NV };
	std::vector<vk::DeviceQueueCreateInfo> queueInfos { queueInfo };
	const float opticalPriority = 1.f;
	const float computePriority = 1.f;
	if (mGraphComputeFamily != UINT32_MAX && mGraphComputeFamily != mQueueFamilyIndex) {
		queueInfos.emplace_back(vk::DeviceQueueCreateFlags {}, mGraphComputeFamily, 1, &computePriority);
	}
#ifdef IKIGAI_USE_DLSS_FRAME_GENERATION
	if (mDlssRuntime && std::any_of(all_device_extensions.begin(), all_device_extensions.end(), [](const auto& e) {
			return std::string_view(e.extensionName) == VK_NV_OPTICAL_FLOW_EXTENSION_NAME;
		})) {
		const auto families = mPhysicalDevice.getQueueFamilyProperties();
		for (uint32_t i = 0; i < families.size(); ++i) {
			if ((families[i].queueFlags & vk::QueueFlagBits::eOpticalFlowNV)
				&& !(families[i].queueFlags & (vk::QueueFlagBits::eGraphics | vk::QueueFlagBits::eCompute))) {
				VkPhysicalDeviceFeatures2 support { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
				support.pNext = &opticalFlow;
				vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &support);
				if (opticalFlow.opticalFlow) {
					mOpticalFlowFamily = i;
					if (std::none_of(device_extensions.begin(), device_extensions.end(),
							[](auto name) { return std::string_view(name) == VK_NV_OPTICAL_FLOW_EXTENSION_NAME; })) {
						device_extensions.push_back(VK_NV_OPTICAL_FLOW_EXTENSION_NAME);
					}
					vk::DeviceQueueCreateInfo extra {};
					extra.setQueueFamilyIndex(i).setQueueCount(1).setPQueuePriorities(&opticalPriority);
					queueInfos.push_back(extra);
					auto* tail = reinterpret_cast<VkBaseOutStructure*>(&mRTCoreFeatures);
					while (tail->pNext) {
						tail = tail->pNext;
					}
					tail->pNext = reinterpret_cast<VkBaseOutStructure*>(&opticalFlow);
				}
				break;
			}
		}
	}
#endif
	if (mRayTracingCapabilities.AccelerationStructure || mRTCoreFeatures.shaderFloat16 || mRTCoreFeatures.timelineSemaphore
		|| mRTCoreFeatures.shaderSampledImageArrayNonUniformIndexing || mRTCoreFeatures.shaderStorageBufferArrayNonUniformIndexing
		|| mRTCoreFeatures.drawIndirectCount || mRTCoreFeatures.shaderBufferInt64Atomics || mRTCoreFeatures.samplerFilterMinmax) {
		deviceFeatures.get<vk::PhysicalDeviceExtendedDynamicState3FeaturesEXT>().pNext = &mRTCoreFeatures;
	}
	VkPhysicalDeviceMeshShaderFeaturesEXT meshFeatures { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT };
	if (mGpuFeatures.MeshShader) {
		meshFeatures.meshShader = VK_TRUE;
		auto& tail = deviceFeatures.get<vk::PhysicalDeviceExtendedDynamicState3FeaturesEXT>();
		meshFeatures.pNext = tail.pNext;
		tail.pNext = &meshFeatures;
	}
#ifdef VK_EXT_device_fault
	VkPhysicalDeviceFaultFeaturesEXT faultFeatures { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT };
	if (std::any_of(all_device_extensions.begin(), all_device_extensions.end(),
			[](const auto& extension) { return std::string_view(extension.extensionName) == VK_EXT_DEVICE_FAULT_EXTENSION_NAME; })) {
		VkPhysicalDeviceFeatures2 query { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &faultFeatures };
		vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &query);
		if (faultFeatures.deviceFault) {
			faultFeatures.deviceFaultVendorBinary = VK_FALSE;
			device_extensions.push_back(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
			auto& tail = deviceFeatures.get<vk::PhysicalDeviceExtendedDynamicState3FeaturesEXT>();
			faultFeatures.pNext = tail.pNext;
			tail.pNext = &faultFeatures;
			mDeviceFaultEnabled = true;
		}
	}
#endif

#ifdef OCULUS
	if (settings.xrSamples != 1 && settings.xrSamples != 2 && settings.xrSamples != 4) {
		throw std::invalid_argument("xrSamples must be 1, 2 or 4");
	}
	VkPhysicalDeviceMultiviewFeatures multiview { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES };
	if (settings.xrMultiview) {
		VkPhysicalDeviceFeatures2 features { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &multiview };
		vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &features);
		if (multiview.multiview) {
			auto& head = deviceFeatures.get<vk::PhysicalDeviceFeatures2>();
			multiview.multiviewGeometryShader = VK_FALSE;
			multiview.multiviewTessellationShader = VK_FALSE;
			multiview.pNext = head.pNext;
			head.pNext = &multiview;
		}
	}
	VkPhysicalDeviceFragmentDensityMapFeaturesEXT density { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT };
	if (win.foveation() != XR_FOVEATION_LEVEL_NONE_FB && supportsExtension(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
		VkPhysicalDeviceFeatures2 features { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &density };
		vkGetPhysicalDeviceFeatures2(*mPhysicalDevice, &features);
		mDensityMaps = density.fragmentDensityMap && density.fragmentDensityMapNonSubsampledImages;
		if (mDensityMaps) {
			device_extensions.push_back(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME);
			auto& head = deviceFeatures.get<vk::PhysicalDeviceFeatures2>();
			density.pNext = head.pNext;
			head.pNext = &density;
		}
	}
#endif
	vk::DeviceCreateInfo deviceInfo {};
	deviceInfo.setQueueCreateInfos(queueInfos);
	deviceInfo.setPEnabledExtensionNames(device_extensions);

	// if (features.contains(Feature::Raytracing))
	//	deviceInfo.setPNext(&raytracing_device_features.get<vk::PhysicalDeviceFeatures2>());
	// else
	deviceInfo.setPNext(&deviceFeatures.get<vk::PhysicalDeviceFeatures2>());

	if (!mDynamicBlend) {
		deviceFeatures.get<vk::PhysicalDeviceVulkan13Features>().pNext = dynamic.pNext;
	}
#ifdef OCULUS
	mDevice = vk::raii::Device(mPhysicalDevice, win.createVulkanDevice(*mPhysicalDevice, deviceInfo));
#else
	mDevice = mPhysicalDevice.createDevice(deviceInfo);
#endif
	volkLoadDevice(*mDevice);
	if (!vkCmdDrawMeshTasksEXT) {
		mGpuFeatures.MeshShader = false;
		mGpuFeatures.MaxMeshWorkGroupCountX = 0;
	}

	mDescriptorPool = createDrawDescriptorPool();

	{
		VmaVulkanFunctions vulkanFunctions {};
		vulkanFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
		vulkanFunctions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

		VmaAllocatorCreateInfo allocatorCreateInfo {};
		allocatorCreateInfo.physicalDevice = *mPhysicalDevice;
		allocatorCreateInfo.device = *mDevice;
		allocatorCreateInfo.instance = *mInstance;
		allocatorCreateInfo.vulkanApiVersion = mDeviceApiVersion;
		allocatorCreateInfo.pVulkanFunctions = &vulkanFunctions;
#if IKIGAI_ENABLE_MEMORY_TRACKING
		if (memoryBudget) {
			allocatorCreateInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
		}
#endif
		if (mRayTracingCapabilities.AccelerationStructure) {
			allocatorCreateInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
		}

		const VkResult allocatorResult = vmaCreateAllocator(&allocatorCreateInfo, &mAllocator);
		if (allocatorResult != VK_SUCCESS) {
			throw std::runtime_error("vmaCreateAllocator failed");
		}

#if IKIGAI_ENABLE_MEMORY_TRACKING
		try {
			const auto allocator = mAllocator;
			mMemorySampler = std::make_shared<PROFILER::GpuMemorySampler>([allocator, memoryBudget, sampleIndex = uint32_t { 0 }]() mutable {
				// VMA refreshes the driver budget here; advance its cache only on demand.
				vmaSetCurrentFrameIndex(allocator, ++sampleIndex);
				const VkPhysicalDeviceMemoryProperties* properties = nullptr;
				vmaGetMemoryProperties(allocator, &properties);
				VmaBudget budgets[VK_MAX_MEMORY_HEAPS] {};
				vmaGetHeapBudgets(allocator, budgets);
				std::vector<PROFILER::GpuHeapSnapshot> result;
				result.reserve(properties->memoryHeapCount);
				for (uint32_t i = 0; i < properties->memoryHeapCount; ++i) {
					PROFILER::GpuHeapSnapshot heap;
					heap.backend = PROFILER::GpuBackend::Vulkan;
					heap.device = reinterpret_cast<uintptr_t>(allocator);
					heap.heap = i;
					heap.deviceLocal = (properties->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
					heap.capacityBytes = properties->memoryHeaps[i].size;
					heap.allocationBytes = budgets[i].statistics.allocationBytes;
					heap.reservedBytes = budgets[i].statistics.blockBytes;
					heap.allocationCount = budgets[i].statistics.allocationCount;
					heap.processUsageBytes = budgets[i].usage;
					heap.budgetBytes = budgets[i].budget;
					heap.driverBudget = memoryBudget;
					result.push_back(heap);
				}
				return result;
			});
			PROFILER::GpuMemoryProfiler::instance().registerSampler(mMemorySampler);
		} catch (...) {
			mMemorySampler.reset();
		}
#endif

#if defined(DEBUG) || defined(_DEBUG)
		VmaTotalStatistics stats {};
		vmaCalculateStatistics(mAllocator, &stats);
		LOG_INFO << "VMA init: allocations=" << stats.total.statistics.allocationCount << " bytes=" << stats.total.statistics.allocationBytes;
#endif
	}

	mQueue = mDevice.getQueue(mQueueFamilyIndex, 0);
	if (mGraphComputeFamily != UINT32_MAX) {
		mGraphComputeQueue = mDevice.getQueue(mGraphComputeFamily, graphComputeIndex);
		mGraphComputePool = mDevice.createCommandPool(vk::CommandPoolCreateInfo(vk::CommandPoolCreateFlagBits::eTransient, mGraphComputeFamily));
		if (enableValidation && vkSetDebugUtilsObjectNameEXT) {
			VkDebugUtilsObjectNameInfoEXT name { VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT };
			name.objectType = VK_OBJECT_TYPE_QUEUE;
			name.objectHandle = reinterpret_cast<uintptr_t>(VkQueue(*mGraphComputeQueue));
			name.pObjectName = "Render Graph Compute";
			vkSetDebugUtilsObjectNameEXT(*mDevice, &name);
		}
		const vk::SemaphoreTypeCreateInfo timeline(vk::SemaphoreType::eTimeline, 0);
		const vk::SemaphoreCreateInfo info({}, &timeline);
		mGraphGraphicsTimeline = mDevice.createSemaphore(info);
		mGraphComputeTimeline = mDevice.createSemaphore(info);
	}
	if (queuePriority.size() >= 4) {
		for (unsigned i = 0; i < 3; ++i) {
			vkGetDeviceQueue(*mDevice, mQueueFamilyIndex, i + 1, &mPresentationQueues[i]);
		}
	}
	bindStreamlineDevice();

	// #if defined(SKYGFX_PLATFORM_WINDOWS)
	//	auto surface_info = vk::Win32SurfaceCreateInfoKHR()
	//		.setHwnd((HWND)window);
	// #elif defined(SKYGFX_PLATFORM_MACOS)
	//	auto surface_info = vk::MacOSSurfaceCreateInfoMVK()
	//		.setPView(window);
	// #elif defined(SKYGFX_PLATFORM_IOS)
	//	auto surface_info = vk::IOSSurfaceCreateInfoMVK()
	//		.setPView(window);
	// #endif

	// TODO: add subscription for it

#ifdef OCULUS
	XrGraphicsBindingVulkan2KHR binding { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
	binding.instance = *mInstance;
	binding.physicalDevice = *mPhysicalDevice;
	binding.device = *mDevice;
	binding.queueFamilyIndex = mQueueFamilyIndex;
	binding.queueIndex = 0;
	settings.xrMultiview = win.bindVulkan(binding, mDensityMaps, multiview.multiview);
#endif
	mWidth = win.getSize().x;
	mHeight = win.getSize().y;

	// mSurface = vk::raii::SurfaceKHR(mInstance, surfaceInfo);
	mCurrentWindowID = win.getId();
#ifndef OCULUS
	VkSurfaceKHR surface = VK_NULL_HANDLE;
#ifdef IKIGAI_USE_STREAMLINE
	std::function<void(VkSurfaceKHR)> destroySurface;
	if (mDlssRuntime) {
		auto runtime = std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime);
		auto get = runtime->symbol<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
		auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(get(*mInstance, "vkCreateWin32SurfaceKHR"));
		auto destroy = reinterpret_cast<PFN_vkDestroySurfaceKHR>(get(*mInstance, "vkDestroySurfaceKHR"));
		VkWin32SurfaceCreateInfoKHR info { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
		info.hinstance = GetModuleHandleW(nullptr);
		info.hwnd
			= static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(win.getSDLWindow()), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
		if (!create || !destroy || create(*mInstance, &info, nullptr, &surface) != VK_SUCCESS) {
			throw std::runtime_error("Streamline Win32 surface creation failed");
		}
		destroySurface = [this, runtime, destroy](VkSurfaceKHR s) { destroy(*mInstance, s, nullptr); };
	}
#endif
	if (surface == VK_NULL_HANDLE && !SDL_Vulkan_CreateSurface(win.getSDLWindow(), *mInstance, nullptr, &surface)) {
		throw std::runtime_error(std::string("Failed to create Vulkan surface: ") + SDL_GetError());
	}

	SwapchainContextVk ctx;
	ctx.surface = vk::raii::SurfaceKHR(mInstance, surface);
#ifdef IKIGAI_USE_STREAMLINE
	ctx.sdkDestroySurface = std::move(destroySurface);
#endif
	mSwapchains[mCurrentWindowID] = std::move(ctx);

	auto formats = mPhysicalDevice.getSurfaceFormatsKHR(*mSwapchains[mCurrentWindowID].surface);

	if ((formats.size() == 1) && (formats.at(0).format == vk::Format::eUndefined)) {
		mSurfaceFormat = { vk::Format::eB8G8R8A8Unorm, formats.at(0).colorSpace };
	}
	else {
		bool found = false;
		for (const auto& format : formats) {
			if (format.format == vk::Format::eB8G8R8A8Unorm) {
				mSurfaceFormat = format;
				found = true;
				break;
			}
		}
		if (!found) {
			mSurfaceFormat = formats.at(0);
		}
	}

#endif
	vk::CommandPoolCreateInfo commandPoolInfo {};
	commandPoolInfo.setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer);
	commandPoolInfo.setQueueFamilyIndex(mQueueFamilyIndex);

	mCommandPool = mDevice.createCommandPool(commandPoolInfo);
	createTimestampQueries();

	// mCurrentState.color_attachment_formats = {mSurfaceFormat.format};
	// mCurrentState.depth_stencil_format = ContextVK::DefaultDepthStencilFormat;

#ifdef OCULUS
	initializeEyeFrames();
#else
	createSwapchain(mCurrentWindowID, mWidth, mHeight);
	nextFrame();
#endif
	begin();
}

bool DriverVk::checkValidationLayerSupport(const std::vector<const char*>& validationLayers) {
	uint32_t nAvailableLayers;
	vkEnumerateInstanceLayerProperties(&nAvailableLayers, nullptr);

	std::vector<VkLayerProperties> availableLayers(nAvailableLayers);
	vkEnumerateInstanceLayerProperties(&nAvailableLayers, availableLayers.data());

	for (const auto& layerName : validationLayers) {
		bool layerFound = false;

		for (const auto& layerProperties : availableLayers) {
			if (strcmp(layerName, layerProperties.layerName) == 0) {
				layerFound = true;
				break;
			}
		}

		if (!layerFound) {
			return false;
		}
	}
	return true;
}

bool DriverVk::checkInstanceExtensionSupport(const std::vector<const char*>& extensionsToCheck) {
	uint32_t nAvailableExt = 0;
	vkEnumerateInstanceExtensionProperties(nullptr, &nAvailableExt, nullptr);

	std::vector<VkExtensionProperties> availableExt(nAvailableExt);
	vkEnumerateInstanceExtensionProperties(nullptr, &nAvailableExt, availableExt.data());

	for (const auto& proposedExt : extensionsToCheck) {
		bool hasExtension = false;
		for (const auto& extension : availableExt) {
			if (strcmp(proposedExt, extension.extensionName) == 0) {
				hasExtension = true;
				break;
			}
		}

		if (!hasExtension) {
			std::cerr << "Missing Vulkan extension: " << proposedExt << std::endl;
			return false;
		}
	}
	return true;
}

void DriverVk::begin() try {
	requireUsableDevice();
	working = true;
	mRayTracingFrameResources.clear();
	// In pipelined mode submitted sets have moved to their owning frame.
	mFrameDescriptorSets.clear();
	mBindlessFrameResources.clear();
	mDescriptorPoolIndex = 0;

	invalidateCommandState();
	vk::CommandBufferBeginInfo beginInfo;
	beginInfo.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
	const auto& command = getCurrentFrame().mCommandBuffer;
	checkFrameResult(command.getDispatcher()->vkBeginCommandBuffer(*command, &static_cast<const VkCommandBufferBeginInfo&>(beginInfo)),
		"vkBeginCommandBuffer (frame)");
	if (settings.pipelined()) {
		// Pipeline attachments and persistent storage may be shared across submissions.
		renderGraphBarrier(false);
	}
	resetTimestampPoolIfNeeded();

#ifndef OCULUS
	auto tex = std::static_pointer_cast<TextureVk>(getCurrentFrame().mFrameBuffer->getTextures()[0]);
	tex->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eColorAttachmentOptimal);

#endif
} catch (const vk::DeviceLostError&) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, "begin frame");
}

void DriverVk::invalidateCommandState() {
	mBoundPipelineKey.reset();
	mBoundComputePipelineKey.reset();
	graphics_pipeline_ignore_bindings.clear();
	setDirty(Dirty::VERTEX_BUFFER);
	setDirty(Dirty::INDEX_BUFFER);
	setDirty(Dirty::VIEWPORT);
	setDirty(Dirty::SCISSOR);
	setDirty(Dirty::RASTERIZATION_MODE);
	setDirty(Dirty::PRIMITIVE_MODE);
	setDirty(Dirty::DEPTH);
	setDirty(Dirty::STENCIL);
	setDirty(Dirty::BLENDING);
	setDirty(Dirty::CULLING);
	setDirty(Dirty::PIPELINE);
	setDirty(Dirty::TRIANGULATION_ORDER);
}

void DriverVk::end() try {
	if (!working) {
		return;
	}
	requireUsableDevice();

	joinGraphCompute();
	deactivateRenderPass();

#ifndef OCULUS
	auto tex = std::static_pointer_cast<TextureVk>(getCurrentFrame().mFrameBuffer->getTextures()[0]);
	const auto& presenting = getCurrentSwapchainContext();
	// FSR exposes virtual backbuffers consumed as sampled images by its
	// presenter; Streamline and native WSI expose presentation images.
	const auto finalLayout = presenting.sdkSwapchain
		? (presenting.streamline ? vk::ImageLayout::eTransferSrcOptimal : vk::ImageLayout::eShaderReadOnlyOptimal)
		: vk::ImageLayout::ePresentSrcKHR;
	tex->setState(getCurrentFrame().mCommandBuffer, finalLayout);

#endif

	const auto& command = getCurrentFrame().mCommandBuffer;
	checkFrameResult(command.getDispatcher()->vkEndCommandBuffer(*command), "vkEndCommandBuffer (frame)");
	working = false;

	auto& frame = getCurrentFrame();

	// An earlier CPU waiter may still own this fence. Preserve its signal.
	if (frame.fence.use_count() != 1) {
		frame.fence = std::make_shared<vk::raii::Fence>(mDevice.createFence({}));
	}
	const VkFence fence = **frame.fence;
	checkFrameResult(mDevice.getDispatcher()->vkResetFences(*mDevice, 1, &fence), "vkResetFences (graphics)");

#ifdef OCULUS
	submitGraphics({}, 0, **frame.fence);
#else
	submitGraphics(*frame.mRenderCompleteSemaphore, 0, **frame.fence);
#endif
	frame.Completion = completionSource()->submitted();
	for (const auto& snapshot : mRecordedUniformSnapshots) {
		snapshot->Recorded = false;
	}
	frame.UniformSnapshots.swap(mRecordedUniformSnapshots);
	if (settings.pipelined()) {
#ifndef OCULUS
		getCurrentSwapchainContext().frames.at(mSemaphoreIndex).AcquireConsumed = frame.Completion;
#endif
		frame.Epoch = mSubmissionEpoch++;
		frame.DescriptorSets.swap(mFrameDescriptorSets);
		frame.RayTracingResources.swap(mRayTracingFrameResources);
		frame.BindlessResources.swap(mBindlessFrameResources);
	}
} catch (const vk::DeviceLostError&) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, "end frame");
}

void DriverVk::submitGraphics(vk::Semaphore renderComplete, uint64_t graphSignal, vk::Fence fence) {
	requireUsableDevice();
	std::array<vk::Semaphore, 2> waits {};
	std::array<uint64_t, 2> waitValues {};
	const std::array<vk::PipelineStageFlags, 2> stages { vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eAllCommands };
	uint32_t waitCount = 0;
	if (mAcquireWaitPending) {
		auto& swapchain = getCurrentSwapchainContext();
		auto& acquire = swapchain.frames.at(mSemaphoreIndex);
		if (!renderComplete && !swapchain.sdkAcquire) {
			// An early submission splits the frame before presentation. Establish
			// WSI ownership before consuming the acquire semaphore in that prefix.
			waitAcquireFence(acquire);
		}
		waits[waitCount++] = *acquire.mImageAcquiredSemaphore;
	}
	if (mGraphGraphicsWait) {
		waits[waitCount] = *mGraphComputeTimeline;
		waitValues[waitCount++] = mGraphGraphicsWait;
	}
	const auto signal = graphSignal ? *mGraphGraphicsTimeline : renderComplete;
	const uint32_t signalCount = signal ? 1 : 0;
	const vk::TimelineSemaphoreSubmitInfo timeline(waitCount, waitValues.data(), signalCount, &graphSignal);
	const auto command = *getCurrentFrame().mCommandBuffer;
	vk::SubmitInfo submit(waitCount, waits.data(), stages.data(), 1, &command, signalCount, &signal);
	if (graphSignal || mGraphGraphicsWait) {
		submit.setPNext(&timeline);
	}
	submitToQueue(mQueue, submit, fence, "vkQueueSubmit (graphics)");
	mAcquireWaitPending = false;
	mGraphGraphicsWait = 0;
}

bool DriverVk::hasGraphComputeQueue() const noexcept {
	return bool(*mGraphComputeQueue);
}

bool DriverVk::supportsGraphComputeImages() const noexcept {
	return hasGraphComputeQueue();
}

void DriverVk::splitGraphGraphics(uint64_t signal) {
	auto& frame = getCurrentFrame();
	frame.TransferLists.reserve(frame.TransferLists.size() + 1);
	auto lists = mDevice.allocateCommandBuffers(vk::CommandBufferAllocateInfo(*mCommandPool, vk::CommandBufferLevel::ePrimary, 1));
	lists.front().begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));
	deactivateRenderPass();
	frame.mCommandBuffer.end();
	submitGraphics({}, signal, {});
	frame.TransferLists.push_back(std::move(frame.mCommandBuffer));
	frame.mCommandBuffer = std::move(lists.front());
	invalidateCommandState();
}

void DriverVk::joinGraphCompute() {
	if (mGraphComputePending) {
		if (mGraphTiming) {
			vkCmdWriteTimestamp2(*getCurrentFrame().mCommandBuffer, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, mGraphTiming, 3);
			mGraphTiming = VK_NULL_HANDLE;
		}
		// Submit independent graphics before making subsequent submissions wait.
		splitGraphGraphics(0);
		mGraphGraphicsWait = std::exchange(mGraphComputePending, 0);
		transferGraphResources(*getCurrentFrame().mCommandBuffer, mGraphComputeFamily, mQueueFamilyIndex, false);
		mGraphComputeBuffers.clear();
		mGraphComputeImages.clear();
	}
}

void DriverVk::transferGraphResources(VkCommandBuffer command, uint32_t source, uint32_t destination, bool release) {
	if (source == destination || (mGraphComputeBuffers.empty() && mGraphComputeImages.empty())) {
		return;
	}
	const auto sourceStage = release ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_2_NONE;
	const auto destinationStage = release ? VK_PIPELINE_STAGE_2_NONE : VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	const auto sourceAccess = release ? VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT : 0;
	const auto destinationAccess = release ? 0 : VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
	std::vector<VkBufferMemoryBarrier2> bufferBarriers;
	bufferBarriers.reserve(mGraphComputeBuffers.size());
	for (auto buffer : mGraphComputeBuffers) {
		VkBufferMemoryBarrier2 barrier { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2 };
		barrier.srcQueueFamilyIndex = source;
		barrier.dstQueueFamilyIndex = destination;
		barrier.srcStageMask = sourceStage;
		barrier.dstStageMask = destinationStage;
		barrier.srcAccessMask = sourceAccess;
		barrier.dstAccessMask = destinationAccess;
		barrier.buffer = buffer;
		barrier.size = VK_WHOLE_SIZE;
		bufferBarriers.push_back(barrier);
	}
	std::vector<VkImageMemoryBarrier2> imageBarriers;
	imageBarriers.reserve(mGraphComputeImages.size());
	for (const auto& image : mGraphComputeImages) {
		VkImageMemoryBarrier2 barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
		barrier.srcQueueFamilyIndex = source;
		barrier.dstQueueFamilyIndex = destination;
		barrier.srcStageMask = sourceStage;
		barrier.dstStageMask = destinationStage;
		barrier.srcAccessMask = sourceAccess;
		barrier.dstAccessMask = destinationAccess;
		// The graphics prefix prepares the layout. Both ownership barriers cover the same descriptor view.
		barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		barrier.image = image.Image;
		barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		imageBarriers.push_back(barrier);
	}
	VkDependencyInfo dependency { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
	dependency.bufferMemoryBarrierCount = static_cast<uint32_t>(bufferBarriers.size());
	dependency.pBufferMemoryBarriers = bufferBarriers.data();
	dependency.imageMemoryBarrierCount = static_cast<uint32_t>(imageBarriers.size());
	dependency.pImageMemoryBarriers = imageBarriers.data();
	vkCmdPipelineBarrier2(command, &dependency);
}

void DriverVk::setPushConstant(ShaderType stage, uint32_t offset, uint32_t size, const void* data) {
	if (mCurrentState.mShader && *mCurrentState.mShader->mPipelineLayout) {
		auto vkStage = stage == ShaderType::VERTEX ? vk::ShaderStageFlagBits::eVertex : vk::ShaderStageFlagBits::eFragment;
		if (stage == ShaderType::MESH) {
			vkStage = vk::ShaderStageFlagBits::eMeshEXT;
		}
		getCurrentFrame().mCommandBuffer.pushConstants(*mCurrentState.mShader->mPipelineLayout, vkStage, offset, size, data);
	}
}

static vk::PrimitiveTopology GraphicsTopology(const ShaderVk& shader, PrimitiveMode mode) {
	if (*shader.mTessellationControlShaderModule || *shader.mTessellationEvaluationShaderModule) {
		return vk::PrimitiveTopology::ePatchList;
	}
	static const std::unordered_map<PrimitiveMode, vk::PrimitiveTopology> TopologyMap = {
		{ PrimitiveMode::POINTS, vk::PrimitiveTopology::ePointList },
		{ PrimitiveMode::LINES, vk::PrimitiveTopology::eLineList },
		{ PrimitiveMode::LINE_STRIP, vk::PrimitiveTopology::eLineStrip },
		{ PrimitiveMode::TRIANGLES, vk::PrimitiveTopology::eTriangleList },
		{ PrimitiveMode::TRIANGLE_STRIP, vk::PrimitiveTopology::eTriangleStrip },
		{ PrimitiveMode::LINES_ADJACENCY, vk::PrimitiveTopology::eLineListWithAdjacency },
		{ PrimitiveMode::LINE_STRIP_ADJACENCY, vk::PrimitiveTopology::eLineStripWithAdjacency },
		{ PrimitiveMode::TRIANGLES_ADJACENCY, vk::PrimitiveTopology::eTriangleListWithAdjacency },
		{ PrimitiveMode::TRIANGLE_STRIP_ADJACENCY, vk::PrimitiveTopology::eTriangleStripWithAdjacency },
		{ PrimitiveMode::PATCHES, vk::PrimitiveTopology::ePatchList },
	};
	return TopologyMap.at(mode);
}

static vk::PipelineColorBlendAttachmentState BlendAttachment(const std::optional<Blending>& blending, PixelFormat format) {
	static const std::unordered_map<BlendMode, vk::BlendFactor> BlendFactorMap
		= { { BlendMode::ONE, vk::BlendFactor::eOne }, { BlendMode::ZERO, vk::BlendFactor::eZero },
			  { BlendMode::SRC_COLOR, vk::BlendFactor::eSrcColor }, { BlendMode::ONE_MINUS_SRC_COLOR, vk::BlendFactor::eOneMinusSrcColor },
			  { BlendMode::SRC_ALPHA, vk::BlendFactor::eSrcAlpha }, { BlendMode::ONE_MINUS_SRC_ALPHA, vk::BlendFactor::eOneMinusSrcAlpha },
			  { BlendMode::DST_COLOR, vk::BlendFactor::eDstColor }, { BlendMode::ONE_MINUS_DST_COLOR, vk::BlendFactor::eOneMinusDstColor },
			  { BlendMode::DST_ALPHA, vk::BlendFactor::eDstAlpha }, { BlendMode::ONE_MINUS_DST_ALPHA, vk::BlendFactor::eOneMinusDstAlpha } };

	static const std::unordered_map<BlendFunction, vk::BlendOp> BlendFuncMap = {
		{ BlendFunction::ADD, vk::BlendOp::eAdd },
		{ BlendFunction::SUB, vk::BlendOp::eSubtract },
		{ BlendFunction::REVERT_SUB, vk::BlendOp::eReverseSubtract },
		{ BlendFunction::MIN, vk::BlendOp::eMin },
		{ BlendFunction::MAX, vk::BlendOp::eMax },
	};

	const auto blend_mode = blending.value_or(Blending(BlendMode::ONE, BlendMode::ZERO));

	auto color_mask = vk::ColorComponentFlags();

	if ((blend_mode.mColorMask & Color::R) != Color::NONE) {
		color_mask |= vk::ColorComponentFlagBits::eR;
	}

	if ((blend_mode.mColorMask & Color::G) != Color::NONE) {
		color_mask |= vk::ColorComponentFlagBits::eG;
	}

	if ((blend_mode.mColorMask & Color::B) != Color::NONE) {
		color_mask |= vk::ColorComponentFlagBits::eB;
	}

	if ((blend_mode.mColorMask & Color::A) != Color::NONE) {
		color_mask |= vk::ColorComponentFlagBits::eA;
	}

	return vk::PipelineColorBlendAttachmentState()
		.setBlendEnable(blending.has_value() && format != PixelFormat::RG32_INT)
		.setColorWriteMask(color_mask)
		.setSrcColorBlendFactor(BlendFactorMap.at(blend_mode.mColorSrc))
		.setDstColorBlendFactor(BlendFactorMap.at(blend_mode.mColorDst))
		.setColorBlendOp(BlendFuncMap.at(blend_mode.mColorFunc))
		.setSrcAlphaBlendFactor(BlendFactorMap.at(blend_mode.mAlphaSrc))
		.setDstAlphaBlendFactor(BlendFactorMap.at(blend_mode.mAlphaDst))
		.setAlphaBlendOp(BlendFuncMap.at(blend_mode.mAlphaFunc));
}

vk::raii::Pipeline DriverVk::createState(const State& pipeline_state) {
	std::vector<vk::PipelineShaderStageCreateInfo> pipeline_shader_stage_create_info;
	const bool mesh = static_cast<bool>(*pipeline_state.mShader->mMeshShaderModule);
	if (mesh) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eMeshEXT)
				.setModule(*pipeline_state.mShader->mMeshShaderModule)
				.setPName("main"));
	}
	if (*pipeline_state.mShader->mVertexShaderModule) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eVertex)
				.setModule(*pipeline_state.mShader->mVertexShaderModule)
				.setPName("main"));
	}
	if (*pipeline_state.mShader->mFragmentShaderModule) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eFragment)
				.setModule(*pipeline_state.mShader->mFragmentShaderModule)
				.setPName("main"));
	}
	if (*pipeline_state.mShader->mGeometryShaderModule) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eGeometry)
				.setModule(*pipeline_state.mShader->mGeometryShaderModule)
				.setPName("main"));
	}
	if (*pipeline_state.mShader->mTessellationControlShaderModule) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eTessellationControl)
				.setModule(*pipeline_state.mShader->mTessellationControlShaderModule)
				.setPName("main"));
	}
	if (*pipeline_state.mShader->mTessellationEvaluationShaderModule) {
		pipeline_shader_stage_create_info.push_back(vk::PipelineShaderStageCreateInfo()
				.setStage(vk::ShaderStageFlagBits::eTessellationEvaluation)
				.setModule(*pipeline_state.mShader->mTessellationEvaluationShaderModule)
				.setPName("main"));
	}

	const auto topology = GraphicsTopology(*pipeline_state.mShader, mPrimitiveMode);

	auto pipeline_input_assembly_state_create_info = vk::PipelineInputAssemblyStateCreateInfo().setTopology(topology);

	vk::PipelineTessellationStateCreateInfo pipeline_tessellation_state_create_info = vk::PipelineTessellationStateCreateInfo().setPatchControlPoints(
		3); // Default to 3, but this can be dynamic via VK_EXT_extended_dynamic_state3 if needed

	auto pipeline_viewport_state_create_info = vk::PipelineViewportStateCreateInfo().setViewportCount(1).setScissorCount(1);

	auto pipeline_rasterization_state_create_info = vk::PipelineRasterizationStateCreateInfo().setPolygonMode(vk::PolygonMode::eFill);

	auto pipeline_multisample_state_create_info = vk::PipelineMultisampleStateCreateInfo().setRasterizationSamples(vk::SampleCountFlagBits::e1);

	auto pipeline_depth_stencil_state_create_info = vk::PipelineDepthStencilStateCreateInfo();

	auto fb = pipeline_state.mFrameBuffer ? pipeline_state.mFrameBuffer : getCurrentFrame().mFrameBuffer;

	// MoltenVK indexes pAttachments while building fragment outputs. A count without
	// the array crashes inside MVKGraphicsPipeline::addFragmentOutputToPipeline.
	std::vector<vk::PipelineColorBlendAttachmentState> blendAttachments(fb->getTextures().size());
	for (size_t index = 0; index < blendAttachments.size(); ++index) {
		blendAttachments[index] = BlendAttachment(mDynamicBlend ? std::nullopt : mBlendMode, fb->getTextures()[index]->getFormat());
	}
	auto pipeline_color_blend_state_create_info = vk::PipelineColorBlendStateCreateInfo().setAttachments(blendAttachments);

	std::vector<vk::VertexInputBindingDescription> vertex_input_binding_descriptions;
	std::vector<vk::VertexInputAttributeDescription> vertex_input_attribute_descriptions;

	validateVertexInputs(*pipeline_state.mShader);
	if (pipeline_state.mShader->vertexFetchMode() == VertexFetchMode::Pulling) {
		if (!pipeline_state.mShader->getReflection().mInputParams.empty()) {
			throw std::runtime_error("Pulling shader must not declare vertex attributes");
		}
	}
	else if (mVertexLayout) {
		for (const auto& stream : mVertexLayout->streams) {
			const auto rate = stream.rate == VertexInputRate::PerInstance ? vk::VertexInputRate::eInstance : vk::VertexInputRate::eVertex;
			vertex_input_binding_descriptions.emplace_back(stream.binding, stream.stride, rate);
		}
		for (const auto& attribute : mVertexLayout->attributes) {
			vertex_input_attribute_descriptions.emplace_back(
				attribute.location, attribute.binding, NativeVertexFormat(attribute.format), attribute.offset);
		}
	}
	else {
		vertex_input_binding_descriptions.emplace_back(0, 0, vk::VertexInputRate::eVertex);
		for (const auto& param : pipeline_state.mShader->getReflection().mInputParams) {
			vertex_input_attribute_descriptions.emplace_back(param.mLocation, 0, FormatMap.at(param.mFormat), param.mOffset);
		}
	}

	// TODO: use dynamic state for InputLayout
	// https://registry.khronos.org/vulkan/specs/1.3-extensions/man/html/VK_EXT_vertex_input_dynamic_state.html

	auto pipeline_vertex_input_state_create_info = vk::PipelineVertexInputStateCreateInfo()
													   .setVertexBindingDescriptions(vertex_input_binding_descriptions)
													   .setVertexAttributeDescriptions(vertex_input_attribute_descriptions);

	std::vector<vk::DynamicState> dynamic_states = { vk::DynamicState::eViewport, vk::DynamicState::eScissor, vk::DynamicState::ePrimitiveTopology,
		vk::DynamicState::eLineWidth, vk::DynamicState::eCullMode, vk::DynamicState::eFrontFace, vk::DynamicState::eVertexInputBindingStride,
		vk::DynamicState::eDepthTestEnable, vk::DynamicState::eDepthCompareOp, vk::DynamicState::eDepthWriteEnable,
		vk::DynamicState::eStencilTestEnable };
	if (mDynamicBlend && !blendAttachments.empty()) {
		dynamic_states.insert(dynamic_states.end(),
			{ vk::DynamicState::eColorWriteMaskEXT, vk::DynamicState::eColorBlendEquationEXT, vk::DynamicState::eColorBlendEnableEXT });
	}
	if (mesh || pipeline_state.mShader->vertexFetchMode() == VertexFetchMode::Pulling) {
		std::erase(dynamic_states, vk::DynamicState::eVertexInputBindingStride);
	}
	if (mesh) {
		std::erase(dynamic_states, vk::DynamicState::ePrimitiveTopology);
	}

	auto pipeline_dynamic_state_create_info = vk::PipelineDynamicStateCreateInfo().setDynamicStates(dynamic_states);

	std::vector<vk::Format> color_attachment_formats;
	for (auto& e : fb->getTextures()) {
		color_attachment_formats.push_back(FormatMap.at(e->getFormat()));
	}
	auto depth_stencil_format = fb->getDepth() ? FormatMap.at(fb->getDepth()->getFormat()) : vk::Format::eUndefined;
	auto pipeline_rendering_create_info
		= vk::PipelineRenderingCreateInfo()
			  .setColorAttachmentFormats(color_attachment_formats)
			  .setDepthAttachmentFormat(depth_stencil_format)
			  .setStencilAttachmentFormat(
				  fb->getDepth() && fb->getDepth()->getFormat() != PixelFormat::DEPTH32_FLOAT ? depth_stencil_format : vk::Format::eUndefined);

	auto graphics_pipeline_create_info
		= vk::GraphicsPipelineCreateInfo()
			  .setLayout(*pipeline_state.mShader->mPipelineLayout)
			  .setFlags(vk::PipelineCreateFlagBits())
			  .setStages(pipeline_shader_stage_create_info)
			  .setPVertexInputState(mesh ? nullptr : &pipeline_vertex_input_state_create_info)
			  .setPInputAssemblyState(mesh ? nullptr : &pipeline_input_assembly_state_create_info)
			  .setPViewportState(&pipeline_viewport_state_create_info)
			  .setPRasterizationState(&pipeline_rasterization_state_create_info)
			  .setPMultisampleState(&pipeline_multisample_state_create_info)
			  .setPDepthStencilState(&pipeline_depth_stencil_state_create_info)
			  .setPColorBlendState(
				  &pipeline_color_blend_state_create_info) // TODO: this can be nullptr
														   // https://registry.khronos.org/vulkan/specs/1.3-extensions/man/html/VkGraphicsPipelineCreateInfo.html
			  .setPDynamicState(&pipeline_dynamic_state_create_info)
			  .setRenderPass(nullptr)
			  .setPNext(&pipeline_rendering_create_info);

	if (topology == vk::PrimitiveTopology::ePatchList) {
		graphics_pipeline_create_info.setPTessellationState(&pipeline_tessellation_state_create_info);
	}
	VkPipelineCreationFeedback feedback {};
	VkPipelineCreationFeedbackCreateInfo feedbackInfo { VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO };
	if (mPipelineCacheFeedback) {
		feedbackInfo.pNext = &pipeline_rendering_create_info;
		feedbackInfo.pPipelineCreationFeedback = &feedback;
		graphics_pipeline_create_info.setPNext(&feedbackInfo);
	}

#ifdef OCULUS
	pipeline_rendering_create_info.viewMask = eyeViewMask();
	if (mEye && !pipeline_state.mFrameBuffer) {
		pipeline_multisample_state_create_info.rasterizationSamples = mEye->samples;
	}
	if (!pipeline_state.mFrameBuffer && mEyeDensityView) {
		graphics_pipeline_create_info.flags |= vk::PipelineCreateFlagBits::eRenderingFragmentDensityMapAttachmentEXT;
	}
#endif
	UTILS::LoadTimer timing("graphics-pipeline", Config::PROFILE_LOADING, pipeline_state.mShader->mPath);
	auto pipeline = mDevice.createGraphicsPipeline(*mPipelineCache ? &mPipelineCache : nullptr, graphics_pipeline_create_info);
	if (mPipelineCacheFeedback && (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT)) {
		std::cerr << "PSO_DISK_CACHE backend=vulkan pipeline=graphics application_hit="
				  << !!(feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) << " duration_ns=" << feedback.duration
				  << '\n';
	}
#if IKIGAI_ENABLE_MEMORY_TRACKING
	const auto handle = PROFILER::GpuHandleValue(static_cast<VkPipeline>(*pipeline));
	try {
		mGpuPipelines.emplace(handle,
			PROFILER::TrackGpuObject(PROFILER::GpuBackend::Vulkan, reinterpret_cast<std::uintptr_t>(static_cast<VkDevice>(*mDevice)), handle,
				PROFILER::GpuResourceKind::Pipeline, "Graphics pipeline"));
	} catch (...) {
		PROFILER::GpuMemoryProfiler::instance().noteDroppedRecord();
	}
#endif
	return pipeline;
}

static vk::IndexType GetIndexTypeFromStride(size_t stride) {
	return stride == 2 ? vk::IndexType::eUint16 : vk::IndexType::eUint32;
}

void DriverVk::EnsureVertexBuffers(vk::raii::CommandBuffer& cmdlist) {
	if (mCurrentState.mShader && mCurrentState.mShader->vertexFetchMode() == VertexFetchMode::Pulling) {
		return;
	}
	if (!isDirty(Dirty::VERTEX_BUFFER)) {
		return;
	}
	clearDirty(Dirty::VERTEX_BUFFER);

	if (mVertexLayout) {
		for (const auto& [binding, buffer] : mVertexStreams) {
			const auto native = std::static_pointer_cast<VertexBufferVk>(buffer);
			const vk::Buffer handle = *native->getBuffer();
			const vk::DeviceSize offset = 0, stride = buffer->getStride();
			cmdlist.bindVertexBuffers2(binding, handle, offset, nullptr, stride);
		}
		return;
	}
	if (!mVertexBuffer || !*mVertexBuffer->getBuffer()) {
		LOG_ERROR << "DriverVk: vertex buffer is not set or empty";
		return;
	}

	std::vector<vk::Buffer> buffers;
	std::vector<vk::DeviceSize> offsets;
	std::vector<vk::DeviceSize> strides;

	// for (auto vertex_buffer : gContext->vertex_buffers) {
	buffers.push_back(*mVertexBuffer->getBuffer());
	offsets.push_back(0);
	strides.push_back(mVertexBuffer->getStride());
	//}

	cmdlist.bindVertexBuffers2(0, buffers, offsets, nullptr, strides);
}

void DriverVk::EnsureIndexBuffer(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::INDEX_BUFFER)) {
		return;
	}
	clearDirty(Dirty::INDEX_BUFFER);

	if (!mIndexBuffer || !*mIndexBuffer->getBuffer()) {
		LOG_ERROR << "DriverVk: index buffer is not set or empty";
		return;
	}

	auto index_type = GetIndexTypeFromStride(mIndexBuffer->getStride());
	cmdlist.bindIndexBuffer(*mIndexBuffer->getBuffer(), 0, index_type);
}

void DriverVk::EnsureTopology(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::PRIMITIVE_MODE)) {
		return;
	}
	clearDirty(Dirty::PRIMITIVE_MODE);

	cmdlist.setPrimitiveTopology(GraphicsTopology(*mCurrentState.mShader, mPrimitiveMode));
}

void DriverVk::EnsureViewport(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::VIEWPORT)) {
		return;
	}
	clearDirty(Dirty::VIEWPORT);

	auto width = static_cast<float>(mWidth);
	auto height = static_cast<float>(mHeight);

	auto value = mViewport.value_or(Viewport { { 0.0f, 0.0f }, { width, height } });

	auto viewport = vk::Viewport()
						.setX(value.mPosition.x)
						.setY(value.mPosition.y + value.mSize.y)
						.setWidth(value.mSize.x)
						.setHeight(-value.mSize.y)
						.setMinDepth(value.mMinDepth)
						.setMaxDepth(value.mMaxDepth);

	cmdlist.setViewport(0, { viewport });
}

void DriverVk::EnsureScissor(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::SCISSOR)) {
		return;
	}
	clearDirty(Dirty::SCISSOR);

	auto width = static_cast<float>(getBackbufferWidth());
	auto height = static_cast<float>(getBackbufferHeight());

	auto value = mScissor.value_or(Scissor { { 0.0f, 0.0f }, { width, height } });

	auto rect = vk::Rect2D()
					.setOffset({ static_cast<int32_t>(value.mPosition.x), static_cast<int32_t>(value.mPosition.y) })
					.setExtent({ static_cast<uint32_t>(value.mSize.x), static_cast<uint32_t>(value.mSize.y) });

	if (rect.offset.x < 0) {
		rect.extent.width -= rect.offset.x;
		rect.offset.x = 0;
	}

	if (rect.offset.y < 0) {
		rect.extent.height -= rect.offset.y;
		rect.offset.y = 0;
	}

	if (rect.extent.width < 0) {
		rect.extent.width = 0;
	}

	if (rect.extent.height < 0) {
		rect.extent.height = 0;
	}

	cmdlist.setScissor(0, { rect });
}

void DriverVk::EnsureCullMode(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::CULLING)) {
		return;
	}
	clearDirty(Dirty::CULLING);

	const static std::unordered_map<CullFace, vk::CullModeFlags> CullModeMap = {
		{ CullFace::NONE, vk::CullModeFlagBits::eNone },
		{ CullFace::FRONT, vk::CullModeFlagBits::eFront },
		{ CullFace::BACK, vk::CullModeFlagBits::eBack },
	};

	cmdlist.setCullMode(CullModeMap.at(mCullFace));
}

void DriverVk::EnsureFrontFace(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::TRIANGULATION_ORDER)) {
		return;
	}
	clearDirty(Dirty::TRIANGULATION_ORDER);

	// The negative viewport height reverses window-space winding.
	const static std::unordered_map<TriangleOrientation, vk::FrontFace> FrontFaceMap = {
		{ TriangleOrientation::CW, vk::FrontFace::eCounterClockwise },
		{ TriangleOrientation::CCW, vk::FrontFace::eClockwise },
	};

	cmdlist.setFrontFace(FrontFaceMap.at(mTriangleOrientation));
}

void DriverVk::EnsureBlendMode(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::BLENDING)) {
		return;
	}
	clearDirty(Dirty::BLENDING);

	if (!mDynamicBlend) {
		return;
	}
	const auto framebuffer = mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer : getCurrentFrame().mFrameBuffer;
	uint32_t index = 0;
	for (const auto& target : framebuffer->getTextures()) {
		const auto state = BlendAttachment(mBlendMode, target->getFormat());
		const vk::ColorBlendEquationEXT equation(state.srcColorBlendFactor, state.dstColorBlendFactor, state.colorBlendOp, state.srcAlphaBlendFactor,
			state.dstAlphaBlendFactor, state.alphaBlendOp);
		cmdlist.setColorBlendEnableEXT(index, state.blendEnable);
		cmdlist.setColorWriteMaskEXT(index, state.colorWriteMask);
		cmdlist.setColorBlendEquationEXT(index, equation);
		++index;
	}
}

const static std::unordered_map<DepthFunction, vk::CompareOp> CompareOpMap = { { DepthFunction::ALWAYS, vk::CompareOp::eAlways },
	{ DepthFunction::NEVER, vk::CompareOp::eNever }, { DepthFunction::LESS, vk::CompareOp::eLess }, { DepthFunction::EQUAL, vk::CompareOp::eEqual },
	{ DepthFunction::NOT_EQUAL, vk::CompareOp::eNotEqual }, { DepthFunction::LESS_EQUAL, vk::CompareOp::eLessOrEqual },
	{ DepthFunction::GREATER, vk::CompareOp::eGreater }, { DepthFunction::GREATER_EQUAL, vk::CompareOp::eGreaterOrEqual } };

void DriverVk::EnsureDepthMode(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::DEPTH)) {
		return;
	}
	clearDirty(Dirty::DEPTH);

	if (mDepthMode) {
		cmdlist.setDepthTestEnable(true);
		cmdlist.setDepthWriteEnable(mDepthMode.value().mWriteMask);
		cmdlist.setDepthCompareOp(CompareOpMap.at(mDepthMode.value().mFunc));
	}
	else {
		cmdlist.setDepthTestEnable(false);
		cmdlist.setDepthWriteEnable(false);
		cmdlist.setDepthCompareOp(vk::CompareOp::eAlways);
	}
}

void DriverVk::EnsureStencilMode(vk::raii::CommandBuffer& cmdlist) {
	if (!isDirty(Dirty::STENCIL)) {
		return;
	}
	clearDirty(Dirty::STENCIL);

	cmdlist.setStencilTestEnable(mStencilMode.has_value());
}

DriverVk::PipelineKey DriverVk::graphicsPipelineKey() {
	PipelineKey key;
	const auto& shader = *mCurrentState.mShader;
	key.shaderId = shader.getId();
	key.shaderGeneration = shader.generation();
	key.layout = PROFILER::GpuHandleValue(static_cast<VkPipelineLayout>(*shader.mPipelineLayout));
	key.topology = GraphicsTopology(shader, mPrimitiveMode);
#ifdef OCULUS
	key.densityMap = !mCurrentState.mFrameBuffer && bool(mEyeDensityView);
	key.viewMask = eyeViewMask();
	if (mEye && !mCurrentState.mFrameBuffer) {
		key.samples = mEye->samples;
	}
#endif
	if (!mDynamicBlend && mBlendMode) {
		const auto& blend = *mBlendMode;
		key.staticBlend.emplace(
			blend.mColorFunc, blend.mColorSrc, blend.mColorDst, blend.mAlphaFunc, blend.mAlphaSrc, blend.mAlphaDst, blend.mColorMask);
	}
	const auto& framebuffer = mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer : getCurrentFrame().mFrameBuffer;
	for (const auto& texture : framebuffer->getTextures()) {
		key.colorFormats.values.push_back(FormatMap.at(texture->getFormat()));
	}
	if (framebuffer->getDepth()) {
		key.depthFormat = FormatMap.at(framebuffer->getDepth()->getFormat());
		if (framebuffer->getDepth()->getFormat() != PixelFormat::DEPTH32_FLOAT) {
			key.stencilFormat = key.depthFormat;
		}
	}
	if (shader.vertexFetchMode() != VertexFetchMode::Pulling && mVertexLayout) {
		key.vertexLayout.emplace(*mVertexLayout);
	}
	return key;
}

void DriverVk::EnsureGraphicsPipelineState(vk::raii::CommandBuffer& cmdlist) {
	const auto key = graphicsPipelineKey();
	if (!isDirty(Dirty::PIPELINE) && mBoundPipelineKey == key) {
		return;
	}
	clearDirty(Dirty::PIPELINE);

	auto state = mStates.find(key);
	if (state == mStates.end()) {
		state = mStates.emplace(key, createState(mCurrentState)).first;
	}
	cmdlist.bindPipeline(vk::PipelineBindPoint::eGraphics, *state->second);
	setDirty(Dirty::VERTEX_BUFFER);
	mBoundPipelineKey = key;

	graphics_pipeline_ignore_bindings.clear();
}

void DriverVk::EnsureGraphicsDescriptors(vk::raii::CommandBuffer& cmdlist) {
	const auto& pipeline_layout = mCurrentState.mShader->mPipelineLayout;

	// Descriptor bindings are built once by ShaderVk::createPipelineLayout():
	// push constants are excluded (they are not descriptors), all stages and sampler types are covered.
	const auto& required_descriptor_bindings = mCurrentState.mShader->mRequiredDescriptorBindings;

	// auto descriptor_set_layout_create_info = vk::DescriptorSetLayoutCreateInfo()
	//	.setFlags(vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR)
	//	.setBindings(required_descriptor_bindings);
	//
	// auto descriptor_set_layout = gContext->device.createDescriptorSetLayout(descriptor_set_layout_create_info);
	//
	// auto pipeline_layout_create_info = vk::PipelineLayoutCreateInfo()
	//	.setSetLayouts(*descriptor_set_layout);
	//
	// auto pipeline_layout = gContext->device.createPipelineLayout(pipeline_layout_create_info);

	auto& ignore_bindings = graphics_pipeline_ignore_bindings;

	PushDescriptors(cmdlist, vk::PipelineBindPoint::eGraphics, pipeline_layout, required_descriptor_bindings, ignore_bindings);

	for (const auto& descriptor_binding : required_descriptor_bindings) {
		ignore_bindings.insert(descriptor_binding.binding);
	}
}

void DriverVk::EnsureGraphicsState(bool draw_indexed) try {
	requireUsableDevice();
	auto& cmdlist = getCurrentFrame().mCommandBuffer;

	EnsureMemoryState(cmdlist, vk::PipelineStageFlagBits2::eAllGraphics);
#ifdef OCULUS
	if (eyeViewMask()) {
		activateRenderPass();
	}
#endif
	EnsureGraphicsPipelineState(cmdlist);
	EnsureGraphicsDescriptors(cmdlist);
#ifdef OCULUS
	// A sampled image transition may have ended the scope while preparing descriptors.
	// Rebind after starting multiview again, before any draw uses cached state.
	if (eyeViewMask() && !render_pass_active) {
		activateRenderPass();
		EnsureGraphicsPipelineState(cmdlist);
		EnsureGraphicsDescriptors(cmdlist);
	}
#endif
	if (!*mCurrentState.mShader->mMeshShaderModule) {
		EnsureVertexBuffers(cmdlist);
		if (draw_indexed) {
			EnsureIndexBuffer(cmdlist);
		}
		EnsureTopology(cmdlist);
	}
	EnsureViewport(cmdlist);
	EnsureScissor(cmdlist);
	EnsureCullMode(cmdlist);
	EnsureFrontFace(cmdlist);
	EnsureBlendMode(cmdlist);
	EnsureDepthMode(cmdlist);
	EnsureStencilMode(cmdlist);
	activateRenderPass();
} catch (const vk::DeviceLostError& error) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, error.what());
}

void DriverVk::drawMeshTasks(uint32_t groupCount) {
	if (!mGpuFeatures.MeshShader || !mCurrentState.mShader || !*mCurrentState.mShader->mMeshShaderModule) {
		throw UnsupportedGpuFeature("drawMeshTasks requires an enabled Vulkan mesh shader");
	}
	if (!groupCount || groupCount > mGpuFeatures.MaxMeshWorkGroupCountX) {
		throw std::invalid_argument("drawMeshTasks: mesh group count outside device limits");
	}
	EnsureGraphicsState(false);
	vkCmdDrawMeshTasksEXT(*getCurrentFrame().mCommandBuffer, groupCount, 1, 1);
}

void DriverVk::wait() {
	requireUsableDevice();
	if (settings.pipelined()) {
		waitForCompletion(completion().lastSubmitted());
		return;
	}
	waitForPresentedFrame();
	releaseCompletedFrame();
}

void DriverVk::waitForPresentedFrame() {
	auto it = mSwapchains.find(mCurrentWindowID);
	if (it == mSwapchains.end() || it->second.frames.empty() || mFrameIndex >= it->second.frames.size()) {
		return;
	}
	waitFrameFence(*it->second.frames.at(mFrameIndex).fence);
}

void DriverVk::waitFrameFence(const vk::raii::Fence& fence, const char* operation) {
	if (isDeviceLost()) {
		requireUsableDevice();
	}
	const VkFence nativeFence = *fence;
	IKIGAI_PROFILE_SCOPE("Vulkan Wait for GPU Fence");
	IKIGAI_PROFILE_ZONE_TEXT(operation, std::strlen(operation));
	checkFrameResult(mDevice.getDispatcher()->vkWaitForFences(*mDevice, 1, &nativeFence, VK_TRUE, GpuWaitTimeoutNs), operation, true);
}

void DriverVk::waitAcquireFence(Frame& frame) {
	if (frame.AcquireFencePending) {
		waitFrameFence(frame.AcquireFence, "vkWaitForFences (acquire)");
		frame.AcquireFencePending = false;
	}
}

void DriverVk::requireUsableDevice() const {
	if (hasGpuFailure()) {
		std::lock_guard lock(mFailureMutex);
		throw std::runtime_error(mFirstFailure);
	}
}

bool DriverVk::isDeviceLost() const noexcept {
	return mDeviceLost.load();
}

bool DriverVk::hasGpuFailure() const noexcept {
	return mGpuFailed.load();
}

[[noreturn]] void DriverVk::rethrowRenderException(std::exception_ptr error) {
	try {
		std::rethrow_exception(error);
	} catch (const vk::DeviceLostError& lost) {
		checkFrameResult(VK_ERROR_DEVICE_LOST, lost.what());
		throw;
	}
}

void DriverVk::reportDeviceFault() const {
#ifdef VK_EXT_device_fault
	if (!mDeviceFaultEnabled) {
		return;
	}
	const auto getFault = mDevice.getDispatcher()->vkGetDeviceFaultInfoEXT;
	if (!getFault) {
		return;
	}
	VkDeviceFaultCountsEXT counts { VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT };
	auto result = getFault(*mDevice, &counts, nullptr);
	if (result != VK_SUCCESS) {
		std::cerr << "Vulkan device fault count query failed (" << result << ")\n";
		return;
	}
	// Cap diagnostic storage so reporting a device loss needs no allocation.
	std::array<VkDeviceFaultAddressInfoEXT, 16> addresses {};
	std::array<VkDeviceFaultVendorInfoEXT, 16> vendorFaults {};
	counts.addressInfoCount = std::min(counts.addressInfoCount, static_cast<uint32_t>(addresses.size()));
	counts.vendorInfoCount = std::min(counts.vendorInfoCount, static_cast<uint32_t>(vendorFaults.size()));
	VkDeviceFaultInfoEXT info { VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT };
	info.pAddressInfos = addresses.data();
	info.pVendorInfos = vendorFaults.data();
	result = getFault(*mDevice, &counts, &info);
	if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
		std::cerr << "Vulkan device fault info query failed (" << result << ")\n";
		return;
	}
	std::cerr << "Vulkan device fault: " << info.description << " (query status " << result << ")\n";
	for (size_t i = 0; i < std::min<size_t>(counts.addressInfoCount, addresses.size()); ++i) {
		const auto& address = addresses[i];
		std::cerr << "  GPU address " << address.reportedAddress << ", type " << address.addressType << ", precision " << address.addressPrecision
				  << '\n';
	}
	for (size_t i = 0; i < std::min<size_t>(counts.vendorInfoCount, vendorFaults.size()); ++i) {
		const auto& fault = vendorFaults[i];
		std::cerr << "  " << fault.description << ", code " << fault.vendorFaultCode << ", data " << fault.vendorFaultData << '\n';
	}
#endif
}

void DriverVk::checkFrameResult(VkResult result, const char* operation, bool completionUnknown) {
	if (result == VK_SUCCESS) {
		return;
	}
	std::lock_guard lock(mFailureMutex);
	const bool firstFailure = !mGpuFailed.exchange(true);
	const bool firstLoss = result == VK_ERROR_DEVICE_LOST && !mDeviceLost.exchange(true);
	if (firstFailure || firstLoss || (completionUnknown && !isDeviceLost())) {
		const auto message = std::string("Vulkan ") + operation + " failed with " + vk::to_string(static_cast<vk::Result>(result)) + " ("
			+ std::to_string(result) + ')';
		if (firstFailure) {
			mFirstFailure = message;
		}
		const auto properties = mPhysicalDevice.getProperties();
		std::cerr << message << " on " << properties.deviceName.data() << ", driver " << properties.driverVersion << ", last submission "
				  << completion().lastSubmitted().Value << '\n';
		if (firstLoss) {
			reportDeviceFault();
		}
		if (completionUnknown && !isDeviceLost()) {
			UTILS::CRASH::terminate(message.c_str());
		}
	}
	throw std::runtime_error(mFirstFailure);
}

void DriverVk::submitToQueue(const vk::raii::Queue& queue, const vk::SubmitInfo& submit, VkFence fence, const char* operation) {
	std::lock_guard lock(mQueueMutex);
	requireUsableDevice();
	IKIGAI_PROFILE_SCOPE("Vulkan Submit Queue");
	IKIGAI_PROFILE_ZONE_TEXT(operation, std::strlen(operation));
	checkFrameResult(queue.getDispatcher()->vkQueueSubmit(*queue, 1, &static_cast<const VkSubmitInfo&>(submit), fence), operation);
}

void DriverVk::waitDeviceIdle() {
	std::lock_guard lock(mQueueMutex);
	// Vulkan has no timed device-idle call. Keep the native drain, including
	// queues used by presentation, and terminate before freeing live objects if it stalls.
	VkResult drainResult = VK_ERROR_UNKNOWN;
	watchGpuWait("Vulkan vkDeviceWaitIdle timed out with GPU completion unknown", [&] {
		IKIGAI_PROFILE_SCOPE("Vulkan Wait for Device Idle");
		drainResult = mDevice.getDispatcher()->vkDeviceWaitIdle(*mDevice);
	});
	checkFrameResult(drainResult, "vkDeviceWaitIdle", true);
	for (auto& [_, swapchain] : mSwapchains) {
		for (auto& frame : swapchain.frames) {
			waitAcquireFence(frame);
		}
	}
}

void DriverVk::drainForShutdown() {
	if (mShuttingDown) {
		return;
	}
	if (*mDevice && !isDeviceLost()) {
		try {
			if (mFrameGeneration) {
				mFrameGeneration->waitForPresents();
			}
			waitDeviceIdle();
			completionSource()->completed(completion().lastSubmitted());
		} catch (const std::exception&) {
			if (!isDeviceLost()) {
				UTILS::CRASH::terminate("Vulkan shutdown could not establish GPU completion");
			}
		}
	}
	working = false;
	mShuttingDown = true;
}

std::function<void()> DriverVk::presentedFrameWait(GpuCompletionToken token) {
	if (completion().isComplete(token)) {
		return [] { };
	}
	const auto& frame = getCurrentFrame();
	if (frame.Completion != token) {
		throw std::logic_error("Vulkan presentation fence does not match the submission");
	}
	return [this, fence = frame.fence, source = completionSource(), token] {
		IKIGAI_PROFILE_SCOPE("Wait for Present GPU Completion");
		IKIGAI_PROFILE_ZONE_VALUE(token.Value);
		waitFrameFence(*fence);
		source->completed(token);
	};
}

void DriverVk::releaseCompletedFrame() {
	auto it = mSwapchains.find(mCurrentWindowID);
	if (it == mSwapchains.end() || it->second.frames.empty() || mFrameIndex >= it->second.frames.size()) {
		return;
	}
	auto& frame = it->second.frames.at(mFrameIndex);
	if (frame.Completion.Value) {
		completionSource()->completed(frame.Completion);
	}
	releaseFrame(frame);
}

void DriverVk::releaseFrame(Frame& frame) {
	mCompletedEpoch = std::max(mCompletedEpoch, frame.Epoch);
	frame.Completion = {};
	frame.DescriptorSets.clear();
	frame.UniformSnapshots.clear();
	frame.RayTracingResources.clear();
	frame.BindlessResources.clear();
	frame.TransferLists.clear();
	// Retiring a TLAS can release BLAS/mesh owners which themselves enqueue
	// buffers for retirement. Do not mutate the vector being destroyed.
	while (!frame.destroyDeferred.empty()) {
		auto retired = std::move(frame.destroyDeferred);
		frame.destroyDeferred.clear();
		retired.clear();
	}
}

void DriverVk::collectCompletedFrames() {
	for (auto& [id, swapchain] : mSwapchains) {
		for (auto& frame : swapchain.frames) {
			if (frame.Completion.Value && completion().isComplete(frame.Completion)) {
				releaseFrame(frame);
			}
		}
	}
}

void DriverVk::waitForCompletion(GpuCompletionToken token) {
	requireOwnerThread();
	requireUsableDevice();
	completionSource()->validate(token);
	if (!completionSource()->isComplete(token)) {
		if (settings.pipelined()) {
			for (auto& [id, swapchain] : mSwapchains) {
				for (auto& frame : swapchain.frames) {
					if (frame.Completion == token) {
						waitFrameFence(*frame.fence);
						completionSource()->completed(token);
						collectCompletedFrames();
						return;
					}
				}
			}
		}
		waitDeviceIdle();
		completionSource()->completed(completionSource()->lastSubmitted());
	}
	if (settings.pipelined()) {
		collectCompletedFrames();
	}
}

namespace {
	vk::PresentModeKHR selectPresentMode(const vk::raii::PhysicalDevice& device, vk::SurfaceKHR surface) {
		const auto requested = DriverInterface::settings.presentMode;
		vk::PresentModeKHR mode = vk::PresentModeKHR::eFifo;
		if (requested == RenderSettings::PresentMode::MAILBOX) {
			mode = vk::PresentModeKHR::eMailbox;
		}
		else if (requested == RenderSettings::PresentMode::IMMEDIATE) {
			mode = vk::PresentModeKHR::eImmediate;
		}
		if (mode != vk::PresentModeKHR::eFifo) {
			const auto modes = device.getSurfacePresentModesKHR(surface);
			if (std::find(modes.begin(), modes.end(), mode) == modes.end()) {
				std::cout << "Vulkan present mode " << vk::to_string(mode) << " unsupported; using FIFO" << std::endl;
				mode = vk::PresentModeKHR::eFifo;
			}
		}
		std::cout << "Vulkan present mode: " << vk::to_string(mode) << std::endl;
		return mode;
	}
}

void DriverVk::createSwapchain(unsigned int windowID, uint32_t width, uint32_t height) {
	auto& ctx = mSwapchains[windowID];
	auto surface_capabilities = mPhysicalDevice.getSurfaceCapabilitiesKHR(*ctx.surface);

	// https://github.com/nvpro-samples/nvpro_core/blob/f2c05e161bba9ab9a8c96c0173bf0edf7c168dfa/nvvk/swapchain_vk.cpp#L143
	// Determine the number of VkImage's to use in the swap chain (we desire to
	// own only 1 image at a time, besides the images being displayed and
	// queued for display):

	uint32_t desired_number_of_swapchain_images = surface_capabilities.minImageCount + 1;
	if (settings.pipelined()) {
		desired_number_of_swapchain_images = std::max(desired_number_of_swapchain_images, settings.framesInFlight + 1);
	}

	if ((surface_capabilities.maxImageCount > 0) && (desired_number_of_swapchain_images > surface_capabilities.maxImageCount)) {
		// Application must settle for fewer images than desired:
		desired_number_of_swapchain_images = surface_capabilities.maxImageCount;
	}

	// On a Retina display the surface extent is in pixels. The window size passed in
	// is in points, and a swapchain smaller than the surface only covers part of the layer.
	if (surface_capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
		ctx.width = surface_capabilities.currentExtent.width;
		ctx.height = surface_capabilities.currentExtent.height;
	}
	else {
		ctx.width = std::clamp(width, surface_capabilities.minImageExtent.width, surface_capabilities.maxImageExtent.width);
		ctx.height = std::clamp(height, surface_capabilities.minImageExtent.height, surface_capabilities.maxImageExtent.height);
	}
	mWidth = ctx.width;
	mHeight = ctx.height;

	auto image_extent = vk::Extent2D().setWidth(ctx.width).setHeight(ctx.height);

	auto format = mSurfaceFormat.format;

	auto swapchain_info = vk::SwapchainCreateInfoKHR()
							  .setSurface(*ctx.surface)
							  .setMinImageCount(desired_number_of_swapchain_images)
							  .setImageFormat(format)
							  .setImageColorSpace(mSurfaceFormat.colorSpace)
							  .setImageExtent(image_extent)
							  .setImageUsage(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc)
							  .setPreTransform(vk::SurfaceTransformFlagBitsKHR::eIdentity)
							  .setImageArrayLayers(1)
							  .setImageSharingMode(vk::SharingMode::eExclusive)
							  .setQueueFamilyIndices(mQueueFamilyIndex)
							  .setPresentMode(selectPresentMode(mPhysicalDevice, *ctx.surface))
							  .setClipped(true)
							  .setCompositeAlpha(vk::CompositeAlphaFlagBitsKHR::eOpaque)
							  .setOldSwapchain(*ctx.swapchain);

	ctx.lastCreateInfo = swapchain_info;
	auto replacement = mDevice.createSwapchainKHR(swapchain_info);
	auto oldSwapchain = std::exchange(ctx.swapchain, std::move(replacement));

	auto backbuffers = ctx.swapchain.getImages();
	createSwapchainFrames(windowID, backbuffers);
}

void DriverVk::createSwapchainFrames(unsigned windowID, const std::vector<vk::Image>& backbuffers) {
	auto& ctx = mSwapchains.at(windowID);
	const auto format = mSurfaceFormat.format;
	mCurrentState.mFrameBuffer.reset();

	// Resize has drained GPU work. Retire frame resources before destroying the
	// queues since releasing a framebuffer or TLAS can enqueue more resources.
	for (auto& frame : ctx.frames) {
		frame.mFrameBuffer.reset();
	}
	for (auto& frame : ctx.frames) {
		releaseFrame(frame);
	}
	if (windowID == mCurrentWindowID && mFrameIndex < ctx.frames.size()) {
		releaseFrame(ctx.frames[mFrameIndex]);
	}
	ctx.frames.clear();

	for (auto& backbuffer : backbuffers) {
		Frame frame;

		auto fence_info = vk::FenceCreateInfo().setFlags(vk::FenceCreateFlagBits::eSignaled);

		frame.fence = std::make_shared<vk::raii::Fence>(mDevice.createFence(fence_info));

		frame.mImageAcquiredSemaphore = mDevice.createSemaphore({});
		frame.AcquireFence = mDevice.createFence(fence_info);
		frame.mRenderCompleteSemaphore = mDevice.createSemaphore({});

		auto command_buffer_allocate_info
			= vk::CommandBufferAllocateInfo().setCommandBufferCount(1).setLevel(vk::CommandBufferLevel::ePrimary).setCommandPool(*mCommandPool);

		auto command_buffers = mDevice.allocateCommandBuffers(command_buffer_allocate_info);

		frame.mCommandBuffer = std::move(command_buffers.at(0));

		auto frameTexture = IKIGAI::MEMORY::MakeShared<TextureVk, IKIGAI::MEMORY::Category::Texture>(ctx.width, ctx.height, format, backbuffer);
		TextureResource depthRes;
		depthRes.width = ctx.width;
		depthRes.height = ctx.height;
		depthRes.depth = 1;
		depthRes.mipMapCount = 1;
		depthRes.useMipmap = false;
		depthRes.texType = TextureType::DEPTH;
		depthRes.pixelType = PixelFormat::DEPTH_32_FLOAT_STENCIL_8_UINT;
		auto frameDepth = IKIGAI::MEMORY::MakeShared<TextureVk, IKIGAI::MEMORY::Category::Texture>(depthRes, std::vector<void*> {});
		frame.mFrameBuffer = std::make_shared<FrameBufferVk>(std::vector<std::shared_ptr<TextureInterface>> { frameTexture }, frameDepth);

		// frame.swapchain_texture = IKIGAI::MEMORY::MakeShared<TextureVk, IKIGAI::MEMORY::Category::Texture>(ctx.width, ctx.height, format,
		// backbuffer); frame.swapchain_target = std::make_shared<RenderTargetVk>(frame.swapchain_texture);

		ctx.frames.push_back(std::move(frame));
	}

	mFrameIndex = 0;
	mSemaphoreIndex = 0;
}

void DriverVk::nextFrame() {
	requireUsableDevice();
	auto& ctx = getCurrentSwapchainContext();
	if (ctx.recreatePending) {
		recreateSwapchain(ctx.width, ctx.height);
	}
	const auto acquireImage = [&]() {
		auto& slot = ctx.frames.at(mSemaphoreIndex);
		if (slot.AcquireConsumed.Value) {
			waitForCompletion(slot.AcquireConsumed);
		}
		if (ctx.sdkAcquire) {
			IKIGAI_PROFILE_SCOPE("Vulkan SDK Acquire Image");
			return ctx.sdkAcquire(*slot.mImageAcquiredSemaphore, &mFrameIndex);
		}
		waitAcquireFence(slot);
		const VkFence fence = *slot.AcquireFence;
		checkFrameResult(mDevice.getDispatcher()->vkResetFences(*mDevice, 1, &fence), "vkResetFences (acquire)");
		IKIGAI_PROFILE_SCOPE("Vulkan Acquire Image");
		const auto result = mDevice.getDispatcher()->vkAcquireNextImageKHR(
			*mDevice, *ctx.swapchain, GpuWaitTimeoutNs, *slot.mImageAcquiredSemaphore, fence, &mFrameIndex);
		slot.AcquireFencePending = result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
		return result;
	};
	auto result = acquireImage();
	if (result == VK_ERROR_OUT_OF_DATE_KHR) {
		// The rejected acquire did not signal its fence. Replace the frame slots
		// with the swapchain before attempting a new acquire.
		recreateSwapchain(ctx.width, ctx.height);
		result = acquireImage();
	}
	if (result == VK_SUBOPTIMAL_KHR) {
		ctx.recreatePending = true;
	}
	else {
		checkFrameResult(result, ctx.sdkAcquire ? "SDK acquire image" : "vkAcquireNextImageKHR");
	}
	mAcquireWaitPending = true;
	if (settings.pipelined() && getCurrentFrame().Completion.Value) {
		waitForCompletion(getCurrentFrame().Completion);
	}
}

uint32_t DriverVk::getBackbufferWidth() {
	return mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer->getWidth() : getCurrentSwapchainContext().width;
}

uint32_t DriverVk::getBackbufferHeight() {
	return mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer->getHeight() : getCurrentSwapchainContext().height;
}

vk::Format DriverVk::getBackbufferFormat() {
	// TODO: wtf when mrt
	return mCurrentState.mFrameBuffer
		? FormatMap.at(std::static_pointer_cast<TextureVk>(mCurrentState.mFrameBuffer->getTextures().at(0))->getFormat())
		: FormatMap.at(PixelFormat::RGBA_INT); // gContext->surface_format.format;
}

void DriverVk::beginRenderPass() {
	// assert(!gContext->render_pass_active);
	render_pass_active = true;

	auto targets = mCurrentState.mFrameBuffer;

	if (!targets) {
		targets = getCurrentFrame().mFrameBuffer;
	}

	std::vector<vk::RenderingAttachmentInfo> color_attachments;
	std::optional<vk::RenderingAttachmentInfo> depth_stencil_attachment;
	const auto mip = targets->getMip();
	const auto layer = targets->getLayer();

	for (auto target : targets->getTextures()) {
		auto* native = static_cast<TextureVk*>(target.get());
		auto view = *native->mImageView;
#ifdef OCULUS
		if (eyeViewMask()) {
			native->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eGeneral);
		}
		else
#endif
			if (target->getType() == TextureType::TEXTURE_3D) {
			native->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eGeneral);
		}
		else {
			native->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eGeneral, mip, layer);
			if (native->getMipCount() > 1 || native->arrayLayerCount() > 1 || target->getType() == TextureType::TEXTURE_2D_ARRAY) {
				view = native->attachmentView(mip, layer);
			}
		}
		const auto load = std::exchange(native->mDiscardAliasContents, false) ? vk::AttachmentLoadOp::eDontCare : vk::AttachmentLoadOp::eLoad;
		auto color_attachment = vk::RenderingAttachmentInfo()
									.setImageView(view)
									.setImageLayout(vk::ImageLayout::eGeneral)
									.setLoadOp(load)
									.setStoreOp(vk::AttachmentStoreOp::eStore);

		color_attachments.push_back(color_attachment);
	}
	if (targets->getDepth()) {
		auto* native = static_cast<TextureVk*>(targets->getDepth().get());
#ifdef OCULUS
		if (eyeViewMask()) {
			native->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eDepthStencilAttachmentOptimal);
		}
		else
#endif
			native->setState(getCurrentFrame().mCommandBuffer, vk::ImageLayout::eDepthStencilAttachmentOptimal, 0, 0);
		const auto view = native->getMipCount() > 1 ? native->attachmentView(0, 0) : *native->mImageView;
		const auto load = std::exchange(native->mDiscardAliasContents, false) ? vk::AttachmentLoadOp::eDontCare : vk::AttachmentLoadOp::eLoad;
		depth_stencil_attachment = vk::RenderingAttachmentInfo()
									   .setImageView(view)
									   .setImageLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal)
									   .setLoadOp(load)
									   .setStoreOp(vk::AttachmentStoreOp::eStore);
	}

	auto width = getBackbufferWidth();
	auto height = getBackbufferHeight();

	auto rendering_info = vk::RenderingInfo().setRenderArea({ { 0, 0 }, { width, height } }).setLayerCount(1).setColorAttachments(color_attachments);

	if (depth_stencil_attachment.has_value()) {
		rendering_info.setPDepthAttachment(&depth_stencil_attachment.value());
		if (targets->getDepth()->getFormat() != PixelFormat::DEPTH32_FLOAT) {
			rendering_info.setPStencilAttachment(&depth_stencil_attachment.value());
		}
	}
#ifdef OCULUS
	rendering_info.viewMask = eyeViewMask();
	if (!mCurrentState.mFrameBuffer && mEye && mEye->resolve) {
		color_attachments.front()
			.setResolveMode(vk::ResolveModeFlagBits::eAverage)
			.setResolveImageView(*mEye->resolve->mImageView)
			.setResolveImageLayout(vk::ImageLayout::eColorAttachmentOptimal);
	}
	vk::RenderingFragmentDensityMapAttachmentInfoEXT density;
	if (!mCurrentState.mFrameBuffer && mEyeDensityView) {
		density.setImageView(mEyeDensityView).setImageLayout(vk::ImageLayout::eFragmentDensityMapOptimalEXT);
		rendering_info.setPNext(&density);
	}
#endif
	getCurrentFrame().mCommandBuffer.beginRendering(rendering_info);
#ifdef OCULUS
	if (rendering_info.viewMask) {
		invalidateCommandState();
	}
#endif
}

void DriverVk::endRenderPass() {
	// assert(gContext->render_pass_active);
	render_pass_active = false;

	getCurrentFrame().mCommandBuffer.endRendering();
#ifdef OCULUS
	// A later stage may resume the same eye after a texture transition. Its LOAD
	// and resolve must wait for the previous depth/color stores even without a layout change.
	if (mEye && !mCurrentState.mFrameBuffer) {
		const auto stages = vk::PipelineStageFlagBits2::eColorAttachmentOutput | vk::PipelineStageFlagBits2::eEarlyFragmentTests
			| vk::PipelineStageFlagBits2::eLateFragmentTests;
		UtilityVk::SetMemoryBarrier(getCurrentFrame().mCommandBuffer, stages, stages);
	}
#endif
}

void DriverVk::activateRenderPass() {
	if (render_pass_active) {
		return;
	}

	beginRenderPass();
}

void DriverVk::deactivateRenderPass() {
	if (!render_pass_active) {
		return;
	}

	endRenderPass();
}

void DriverVk::destroyDeferred(VulkanObject&& object) {
	if (mShuttingDown) {
		return;
	}
	auto it = mSwapchains.find(mCurrentWindowID);
	if (it == mSwapchains.end() || it->second.frames.empty() || mFrameIndex >= it->second.frames.size()) {
		return;
	}
#if IKIGAI_ENABLE_MEMORY_TRACKING
	std::visit(
		[](auto& resource) {
			if constexpr (requires { resource.markPendingRelease(); }) {
				resource.markPendingRelease();
			}
		},
		object);
#endif
	it->second.frames[mFrameIndex].destroyDeferred.push_back(std::move(object));
}

std::vector<DriverVk::VulkanObject>& DriverVk::getDestroyDeferredObjects() {
	return getCurrentFrame().destroyDeferred;
}

void DriverVk::EnsureMemoryState(const vk::raii::CommandBuffer& cmdbuf, vk::PipelineStageFlags2 stage) {
	if (mCurrentMemoryStage == stage) {
		return;
	}

	deactivateRenderPass();
	UtilityVk::SetMemoryBarrier(cmdbuf, mCurrentMemoryStage, stage);

	mCurrentMemoryStage = stage;
}

void DriverVk::PushDescriptorBuffer(vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point,
	const vk::raii::PipelineLayout& pipeline_layout, uint32_t binding, vk::DescriptorType type, vk::Buffer buffer) {
	auto descriptor_buffer_info = vk::DescriptorBufferInfo().setBuffer(buffer).setRange(VK_WHOLE_SIZE);

	auto write_descriptor_set
		= vk::WriteDescriptorSet().setDstBinding(binding).setDescriptorCount(1).setDescriptorType(type).setBufferInfo(descriptor_buffer_info);

	cmdlist.pushDescriptorSetKHR(pipeline_bind_point, *pipeline_layout, 0, write_descriptor_set);
}

void DriverVk::PushDescriptorTexture(
	vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point, const vk::raii::PipelineLayout& pipeline_layout, uint32_t binding) {
	// if (!gContext->sampler_states.contains(gContext->sampler_state)) {
	//	auto sampler = CreateSamplerState(gContext->sampler_state);
	//	gContext->sampler_states.insert({gContext->sampler_state, std::move(sampler)});
	// }

	auto texture = mTextures.at(binding);
	if (!texture->isInState(vk::ImageLayout::eGeneral)) {
		// Image layout transitions (pipeline barriers) are not allowed inside a dynamic rendering scope.
		// The render pass is reactivated at the end of EnsureGraphicsState().
		deactivateRenderPass();
	}
	texture->setState(cmdlist, vk::ImageLayout::eGeneral);

	const auto sampler = texture->samplerForDraw(mMaterialAnisotropy);

	auto descriptor_image_info
		= vk::DescriptorImageInfo().setSampler(sampler).setImageView(*(texture->mImageView)).setImageLayout(vk::ImageLayout::eGeneral);

	auto write_descriptor_set = vk::WriteDescriptorSet()
									.setDstBinding(binding)
									.setDescriptorCount(1)
									.setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
									.setImageInfo(descriptor_image_info);

	cmdlist.pushDescriptorSetKHR(pipeline_bind_point, *pipeline_layout, 0, write_descriptor_set);
}

void DriverVk::retainUniformSnapshot(const std::shared_ptr<UniformSnapshotVk>& snapshot) {
	if (!snapshot->Recorded) {
		mRecordedUniformSnapshots.push_back(snapshot);
		snapshot->Recorded = true;
	}
}

void DriverVk::PushDescriptorUniformBuffer(
	vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point, const vk::raii::PipelineLayout& pipeline_layout, uint32_t binding) {
	auto buffer = mUniformBuffers.at(binding);

	PushDescriptorBuffer(cmdlist, pipeline_bind_point, pipeline_layout, binding, vk::DescriptorType::eUniformBuffer, *buffer->getBuffer());
}

void DriverVk::PushDescriptorStorageImage(
	vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point, const vk::raii::PipelineLayout& pipeline_layout, uint32_t binding) {
	// auto texture = gContext->render_targets.at(0)->getTexture();
	// texture->ensureState(cmdlist, vk::ImageLayout::eGeneral);
	//
	// auto descriptor_image_info = vk::DescriptorImageInfo()
	//	.setImageLayout(vk::ImageLayout::eGeneral)
	//	.setImageView(*texture->getImageView());
	//
	// auto write_descriptor_set = vk::WriteDescriptorSet()
	//	.setDstBinding(binding)
	//	.setDescriptorCount(1)
	//	.setDescriptorType(vk::DescriptorType::eStorageImage)
	//	.setImageInfo(descriptor_image_info);
	//
	// cmdlist.pushDescriptorSetKHR(pipeline_bind_point,
	//	*pipeline_layout, 0, write_descriptor_set);
}

void DriverVk::PushDescriptorStorageBuffer(
	vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point, const vk::raii::PipelineLayout& pipeline_layout, uint32_t binding) {
	auto buffer = mStorageBuffers.at(binding);

	PushDescriptorBuffer(cmdlist, pipeline_bind_point, pipeline_layout, binding, vk::DescriptorType::eStorageBuffer, *buffer->getBuffer());
}

void DriverVk::PushDescriptors(vk::raii::CommandBuffer& cmdlist, vk::PipelineBindPoint pipeline_bind_point,
	const vk::raii::PipelineLayout& pipeline_layout, const std::vector<vk::DescriptorSetLayoutBinding>& required_descriptor_bindings,
	const std::unordered_set<uint32_t>& ignore_bindings = {}) {

	if (required_descriptor_bindings.empty() || !*mDescriptorPool || !mCurrentState.mShader) {
		return;
	}

	bool needsUpdate = false;
	for (const auto& required : required_descriptor_bindings) {
		if (required.descriptorCount > 1 || !ignore_bindings.contains(required.binding)) {
			needsUpdate = true;
			break;
		}
	}
	if (!needsUpdate) {
		return;
	}

	// A new set starts empty, so every binding is written, not only the dirty ones.
	// Image transitions are illegal inside a dynamic rendering pass.
	const auto prepareSubresource = [&](TextureVk& texture, uint32_t mip, uint32_t layer) {
		if (texture.state(mip, layer) != vk::ImageLayout::eGeneral) {
			deactivateRenderPass();
			texture.setState(cmdlist, vk::ImageLayout::eGeneral, mip, layer);
		}
	};
	for (const auto& required : required_descriptor_bindings) {
		if (required.descriptorType != vk::DescriptorType::eCombinedImageSampler && required.descriptorType != vk::DescriptorType::eStorageImage) {
			continue;
		}
		if (required.descriptorCount > 1) {
			const auto& uniforms = mCurrentState.mShader->getReflection().mUniforms;
			const auto u = std::find_if(uniforms.begin(), uniforms.end(), [&](const auto& v) { return v.mBind == required.binding; });
			const auto& table = bindlessTable(*u, required.descriptorCount);
			for (uint32_t i = 0; i < required.descriptorCount; ++i) {
				auto texture = std::static_pointer_cast<TextureVk>(table.get(i).texture);
				if (!texture) {
					throw std::runtime_error("Bindless texture table contains buffer entries");
				}
				if (!texture->isInState(vk::ImageLayout::eGeneral)) {
					deactivateRenderPass();
				}
				texture->setState(cmdlist, vk::ImageLayout::eGeneral);
			}
			continue;
		}
		auto texture = mTextures.at(required.binding);
		if (required.descriptorType == vk::DescriptorType::eStorageImage) {
			const auto storageImage = mStorageImageBindings.find(required.binding);
			if (storageImage != mStorageImageBindings.end()) {
				prepareSubresource(*texture, storageImage->second.Mip, storageImage->second.Layer);
			}
			else {
				for (uint32_t layer = 0; layer < texture->arrayLayerCount(); ++layer) {
					prepareSubresource(*texture, 0, layer);
				}
			}
		}
		else if (!texture->isInState(vk::ImageLayout::eGeneral)) {
			deactivateRenderPass();
			texture->setState(cmdlist, vk::ImageLayout::eGeneral);
		}
	}

	struct BufferWrite {
		uint32_t binding = 0;
		uint32_t element = 0;
		vk::DescriptorType type = vk::DescriptorType::eUniformBuffer;
		vk::DescriptorBufferInfo info;
	};
	struct ImageWrite {
		uint32_t binding = 0;
		uint32_t element = 0;
		vk::DescriptorType type = vk::DescriptorType::eCombinedImageSampler;
		vk::DescriptorImageInfo info;
	};
	std::vector<BufferWrite> buffers;
	std::vector<ImageWrite> images;
	buffers.reserve(required_descriptor_bindings.size());
	images.reserve(required_descriptor_bindings.size());

	for (const auto& required : required_descriptor_bindings) {
		if (required.descriptorCount > 1) {
			const auto& uniforms = mCurrentState.mShader->getReflection().mUniforms;
			const auto u = std::find_if(uniforms.begin(), uniforms.end(), [&](const auto& v) { return v.mBind == required.binding; });
			const auto& table = bindlessTable(*u, required.descriptorCount);
			for (uint32_t i = 0; i < required.descriptorCount; ++i) {
				const auto entry = table.get(i);
				mBindlessFrameResources.push_back(entry);
				if (required.descriptorType == vk::DescriptorType::eCombinedImageSampler) {
					auto t = std::static_pointer_cast<TextureVk>(entry.texture);
					images.push_back({ required.binding, i, required.descriptorType,
						vk::DescriptorImageInfo(t->samplerForDraw(mMaterialAnisotropy), *t->mImageView, vk::ImageLayout::eGeneral) });
				}
				else {
					auto b = std::static_pointer_cast<StorageBufferVk>(entry.buffer);
					if (!b) {
						throw std::runtime_error("Bindless buffer table contains texture entries");
					}
					buffers.push_back(
						{ required.binding, i, required.descriptorType, vk::DescriptorBufferInfo(*b->getBuffer(), 0, b->getSizeByte()) });
				}
			}
			continue;
		}

		const uint32_t binding = required.binding;
		if (required.descriptorType == vk::DescriptorType::eCombinedImageSampler || required.descriptorType == vk::DescriptorType::eStorageImage) {
			auto texture = mTextures.at(binding);
			vk::ImageView view = *texture->mImageView;
			if (required.descriptorType == vk::DescriptorType::eStorageImage) {
				const auto storageImage = mStorageImageBindings.find(binding);
				view = storageImage != mStorageImageBindings.end() ? texture->attachmentView(storageImage->second.Mip, storageImage->second.Layer)
																   : texture->baseMipStorageView();
			}
			const auto sampler
				= required.descriptorType == vk::DescriptorType::eStorageImage ? vk::Sampler {} : texture->samplerForDraw(mMaterialAnisotropy);
			images.push_back(ImageWrite { binding, 0, required.descriptorType,
				vk::DescriptorImageInfo().setSampler(sampler).setImageView(view).setImageLayout(vk::ImageLayout::eGeneral) });
		}
		else if (required.descriptorType == vk::DescriptorType::eUniformBuffer) {
			auto buffer = mUniformBuffers.at(binding);
			const vk::DeviceSize range = buffer->getSizeByte() > 0 ? buffer->getSizeByte() : VK_WHOLE_SIZE;
			buffers.push_back(BufferWrite { binding, 0, vk::DescriptorType::eUniformBuffer,
				vk::DescriptorBufferInfo().setBuffer(*buffer->getBuffer()).setOffset(0).setRange(range) });
		}
		else if (required.descriptorType == vk::DescriptorType::eStorageBuffer) {
			auto buffer = mStorageBuffers.at(binding);
			const vk::DeviceSize range = buffer->getSizeByte() > 0 ? buffer->getSizeByte() : VK_WHOLE_SIZE;
			buffers.push_back(BufferWrite { binding, 0, vk::DescriptorType::eStorageBuffer,
				vk::DescriptorBufferInfo().setBuffer(*buffer->getBuffer()).setOffset(0).setRange(range) });
		}
	}

	if (buffers.empty() && images.empty()) {
		return;
	}

	const vk::DescriptorSetLayout layout = *mCurrentState.mShader->mDescriptorSetLayout;
	auto allocInfo = vk::DescriptorSetAllocateInfo().setDescriptorPool(*mDescriptorPool).setDescriptorSetCount(1).setPSetLayouts(&layout);
	for (;;) {
		const auto pool = mDescriptorPoolIndex == 0 ? *mDescriptorPool : *mExtraDescriptorPools.at(mDescriptorPoolIndex - 1);
		allocInfo.setDescriptorPool(pool);
		try {
			auto allocated = mDevice.allocateDescriptorSets(allocInfo);
			mFrameDescriptorSets.push_back(std::move(allocated.front()));
			break;
		} catch (const vk::OutOfPoolMemoryError&) {
			// Growing the number of lights grows draws, not shadow textures.
		} catch (const vk::FragmentedPoolError&) { }
		++mDescriptorPoolIndex;
		if (mDescriptorPoolIndex > mExtraDescriptorPools.size()) {
			mExtraDescriptorPools.push_back(createDrawDescriptorPool());
			std::cout << "Vulkan draw descriptor pools=" << mExtraDescriptorPools.size() + 1 << std::endl;
		}
	}
	const vk::DescriptorSet set = *mFrameDescriptorSets.back();

	std::vector<vk::WriteDescriptorSet> writes;
	writes.reserve(buffers.size() + images.size());
	for (const auto& image : images) {
		writes.push_back(vk::WriteDescriptorSet()
				.setDstSet(set)
				.setDstBinding(image.binding)
				.setDstArrayElement(image.element)
				.setDescriptorCount(1)
				.setDescriptorType(image.type)
				.setImageInfo(image.info));
	}
	for (const auto& buffer : buffers) {
		writes.push_back(vk::WriteDescriptorSet()
				.setDstSet(set)
				.setDstBinding(buffer.binding)
				.setDstArrayElement(buffer.element)
				.setDescriptorCount(1)
				.setDescriptorType(buffer.type)
				.setBufferInfo(buffer.info));
	}
	mDevice.updateDescriptorSets(writes, {});
	cmdlist.bindDescriptorSets(pipeline_bind_point, *pipeline_layout, 0, set, {});
}

void DriverVk::resize(size_t width, size_t height) try {
	requireUsableDevice();
	auto found = mSwapchains.find(mCurrentWindowID);
	if (found == mSwapchains.end() || (!*found->second.swapchain && !found->second.sdkSwapchain)) {
		mWidth = static_cast<uint32_t>(width);
		mHeight = static_cast<uint32_t>(height);
		return;
	}
	auto& ctx = found->second;
	auto surface_capabilities = mPhysicalDevice.getSurfaceCapabilitiesKHR(*ctx.surface);
	uint32_t targetWidth = static_cast<uint32_t>(width);
	uint32_t targetHeight = static_cast<uint32_t>(height);
	if (surface_capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
		targetWidth = surface_capabilities.currentExtent.width;
		targetHeight = surface_capabilities.currentExtent.height;
	}
	if (targetWidth == ctx.width && targetHeight == ctx.height && !ctx.recreatePending) {
		mWidth = targetWidth;
		mHeight = targetHeight;
		return;
	}
	end();
	recreateSwapchain(targetWidth, targetHeight);
	nextFrame();
	begin();
} catch (const vk::DeviceLostError&) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, "resize frame");
}

void DriverVk::recreateSwapchain(uint32_t width, uint32_t height) try {
	auto& ctx = getCurrentSwapchainContext();
	if (mFrameGeneration) {
		mFrameGeneration->suspend();
		mFrameGeneration->waitForPresents();
	}
	waitDeviceIdle();
	completionSource()->completed(completionSource()->lastSubmitted());
	mWidth = width;
	mHeight = height;
	if (ctx.sdkResize) {
		auto resize = ctx.sdkResize;
		resize(mWidth, mHeight);
	}
	else {
		createSwapchain(mCurrentWindowID, mWidth, mHeight);
	}
	ctx.recreatePending = false;
} catch (const vk::DeviceLostError&) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, "swapchain recreation");
}

// void DriverVk::setVsync(bool value) {
//	// TODO: implement
// }

void DriverVk::setPrimitiveMode(PrimitiveMode topology) {
	setDirty(Dirty::PRIMITIVE_MODE);
	mPrimitiveMode = topology;
}

void DriverVk::setRasterization(RasterizationMode mode) {
	setDirty(Dirty::PRIMITIVE_MODE);
	mRasterizationMode = mode;
}

void DriverVk::setViewport(const Viewport& viewport) {
	setDirty(Dirty::VIEWPORT);
	mViewport = viewport;
}

void DriverVk::setScissor(const Scissor& scissor) {
	setDirty(Dirty::SCISSOR);
	mScissor = scissor;
}

void DriverVk::setTexture(size_t binding, std::shared_ptr<TextureInterface> handle) {
	mTextures[binding] = std::static_pointer_cast<TextureVk>(handle);
	mStorageImageBindings.erase(binding);
	graphics_pipeline_ignore_bindings.erase(binding);
}

void DriverVk::setShader(std::shared_ptr<ShaderInterface> shader) {
	mMaterialAnisotropy = 1;
	mCurrentState.mShader = std::static_pointer_cast<ShaderVk>(shader);
	// Topology depends on the shader (tessellation -> patch list)
	setDirty(Dirty::PRIMITIVE_MODE);
}

void DriverVk::setDrawShader(std::shared_ptr<ShaderInterface> shader, unsigned materialAnisotropy) {
	setShader(std::move(shader));
	mMaterialAnisotropy = std::min(materialAnisotropy, mMaxMaterialAnisotropy);
}

void DriverVk::setVertexBuffer(const std::shared_ptr<VertexBufferInterface> buffer) {
	setDirty(Dirty::VERTEX_BUFFER);
	resetVertexStreams();
	mVertexBuffer = std::static_pointer_cast<VertexBufferVk>(buffer);
}

void DriverVk::setIndexBuffer(const std::shared_ptr<IndexBufferInterface> buffer) {
	setDirty(Dirty::INDEX_BUFFER);
	mIndexBuffer = std::static_pointer_cast<IndexBufferVk>(buffer);
	;
}

void DriverVk::setUniformBuffer(size_t binding, std::shared_ptr<UniformBufferInterface> handle) {
	mUniformBuffers[binding] = std::static_pointer_cast<UniformBufferVk>(handle);
	graphics_pipeline_ignore_bindings.erase(binding);
}

void DriverVk::setStorageBuffer(size_t binding, std::shared_ptr<StorageBufferInterface> handle) {
	mStorageBuffers[binding] = std::static_pointer_cast<StorageBufferVk>(handle);
	// graphics_pipeline_ignore_bindings.erase(binding);
}

void DriverVk::setTexture(const std::string& name, std::shared_ptr<TextureInterface> data) {
	if (!mCurrentState.mShader) {
		return;
	}
	const auto& ref = mCurrentState.mShader->getReflection();
	if (ref.mNameToUniforms.contains(name)) {
		size_t idx = ref.mNameToUniforms.at(name);
		setTexture(ref.mUniforms[idx].mBind, data);
	}
}

void DriverVk::setUniformBuffer(const std::string& name, std::shared_ptr<UniformBufferInterface> data) {
	if (!mCurrentState.mShader) {
		return;
	}
	const auto& ref = mCurrentState.mShader->getReflection();
	if (ref.mNameToUniforms.contains(name)) {
		size_t idx = ref.mNameToUniforms.at(name);
		setUniformBuffer(ref.mUniforms[idx].mBind, data);
	}
}

void DriverVk::setStorageBuffer(const std::string& name, std::shared_ptr<StorageBufferInterface> data) {
	if (!mCurrentState.mShader) {
		return;
	}
	const auto& ref = mCurrentState.mShader->getReflection();
	if (ref.mNameToUniforms.contains(name)) {
		size_t idx = ref.mNameToUniforms.at(name);
		setStorageBuffer(ref.mUniforms[idx].mBind, data);
	}
}

void DriverVk::setMSAA(bool value) {
	mMSAA = value;
}

void DriverVk::setBlending(const Blending& value) {
	setDirty(Dirty::BLENDING);
	mBlendMode = value;
}

void DriverVk::setDepth(const Depth& depth_mode) {
	setDirty(Dirty::DEPTH);
	mDepthMode = depth_mode;
}

void DriverVk::setStencil(const Stencil& stencil_mode) {
	setDirty(Dirty::STENCIL);
	mStencilMode = stencil_mode;
}

void DriverVk::setCull(CullFace cull_mode) {
	setDirty(Dirty::CULLING);
	mCullFace = cull_mode;
}

// void DriverVk::setTextureAddress(TextureAddress value) {
//	gContext->sampler_state.texture_address = value;
// }

void DriverVk::setTriangleOrientation(TriangleOrientation value) {
	setDirty(Dirty::TRIANGULATION_ORDER);
	mTriangleOrientation = value;
}

void DriverVk::clear(bool clearColor, bool clearDepth, bool clearStencil) {
	const auto targets = mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer : getCurrentFrame().mFrameBuffer;
	if (clearColor
		&& std::ranges::any_of(targets->getTextures(), [](const auto& texture) { return texture->getFormat() == PixelFormat::RG32_INT; })) {
		throw std::invalid_argument("RG32_INT attachments need clearIntColorAttachment");
	}
	activateRenderPass();
	// vkCmdClearAttachments is clipped by the scissor. Set it before the clear,
	// otherwise MoltenVK keeps a stale rect and only part of the image is cleared.
	EnsureViewport(getCurrentFrame().mCommandBuffer);
	EnsureScissor(getCurrentFrame().mCommandBuffer);

	auto width = getBackbufferWidth();
	auto height = getBackbufferHeight();

	auto clear_rect = vk::ClearRect().setBaseArrayLayer(0).setLayerCount(1).setRect({ { 0, 0 }, { width, height } });

	if (clearColor) {

		auto clear_color_value = vk::ClearColorValue().setFloat32({ mClearColor.x, mClearColor.y, mClearColor.z, mClearColor.w });

		auto clear_value = vk::ClearValue().setColor(clear_color_value);

		std::vector<vk::ClearAttachment> attachments;
		for (uint32_t i = 0; i < targets->getTextures().size(); ++i) {
			attachments.push_back(
				vk::ClearAttachment().setAspectMask(vk::ImageAspectFlagBits::eColor).setColorAttachment(i).setClearValue(clear_value));
		}
		if (!attachments.empty()) {
			getCurrentFrame().mCommandBuffer.clearAttachments(attachments, { clear_rect });
		}
	}

	if (clearDepth || clearStencil) {
		auto clear_depth_stencil_value = vk::ClearDepthStencilValue()
											 .setDepth(mDepthValue)
											 .setStencil((uint32_t)mStencilValue); // TODO: maybe we should change argument uint8_t -> uint32_t

		auto clear_value = vk::ClearValue().setDepthStencil(clear_depth_stencil_value);

		auto aspect_mask = vk::ImageAspectFlags();

		if (clearDepth) {
			aspect_mask |= vk::ImageAspectFlagBits::eDepth;
		}

		if (clearStencil) {
			aspect_mask |= vk::ImageAspectFlagBits::eStencil;
		}

		auto attachment = vk::ClearAttachment().setAspectMask(aspect_mask).setColorAttachment(0).setClearValue(clear_value);

		getCurrentFrame().mCommandBuffer.clearAttachments({ attachment }, { clear_rect });
	}
}

void DriverVk::clearIntColorAttachment(uint32_t attachment, int32_t red, int32_t green) {
	requireOwnerThread();
	const auto targets = mCurrentState.mFrameBuffer ? mCurrentState.mFrameBuffer : getCurrentFrame().mFrameBuffer;
	const auto& textures = targets->getTextures();
	if (attachment >= textures.size() || textures[attachment]->getFormat() != PixelFormat::RG32_INT) {
		throw std::invalid_argument("Integer clear requires an RG32_INT color attachment");
	}
	activateRenderPass();
	auto& commandBuffer = getCurrentFrame().mCommandBuffer;
	EnsureViewport(commandBuffer);
	EnsureScissor(commandBuffer);
	const auto clearRect
		= vk::ClearRect().setBaseArrayLayer(0).setLayerCount(1).setRect({ { 0, 0 }, { getBackbufferWidth(), getBackbufferHeight() } });
	const auto color = vk::ClearColorValue().setInt32({ red, green, 0, 0 });
	const auto clear = vk::ClearAttachment()
						   .setAspectMask(vk::ImageAspectFlagBits::eColor)
						   .setColorAttachment(attachment)
						   .setClearValue(vk::ClearValue().setColor(color));
	commandBuffer.clearAttachments({ clear }, { clearRect });
}

void DriverVk::draw(uint32_t vertex_count, uint32_t vertex_offset, uint32_t instance_count) {
	if (!vertex_count || !instance_count) {
		return;
	}
	validateVertexDraw({ vertex_count, vertex_offset, instance_count });
	EnsureGraphicsState(false);
	getCurrentFrame().mCommandBuffer.draw(vertex_count, instance_count, vertex_offset, 0);
}

VmaBuffer DriverVk::copyTextureToReadback(TextureVk& texture, unsigned mip, unsigned layer, size_t bytes) {
	const uint32_t width = std::max<size_t>(1, texture.getWidth() >> mip);
	const uint32_t height = std::max<size_t>(1, texture.getHeight() >> mip);
	const bool depth = texture.getType() == TextureType::DEPTH;
	const bool arrayed = texture.getType() == TextureType::TEXTURE_CUBE || texture.getType() == TextureType::TEXTURE_2D_ARRAY;
	auto buffer = UtilityVk::CreateBuffer(bytes, vk::BufferUsageFlagBits::eTransferDst, UtilityVk::MemoryUsage::Staging);
	const auto arrayLayer = arrayed ? layer : 0;
	const auto previousLayout = texture.state(mip, arrayLayer);
	if (previousLayout == vk::ImageLayout::eUndefined) {
		throw std::invalid_argument("Vulkan texture readback requires initialized contents");
	}
	UtilityVk::OneTimeSubmit([&](const auto& commandBuffer) {
		texture.setState(commandBuffer, vk::ImageLayout::eTransferSrcOptimal, mip, arrayLayer);
		const auto layers = vk::ImageSubresourceLayers()
								.setAspectMask(depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor)
								.setMipLevel(mip)
								.setBaseArrayLayer(arrayLayer)
								.setLayerCount(1);
		const auto copy = vk::BufferImageCopy()
							  .setImageSubresource(layers)
							  .setImageOffset({ 0, 0, texture.getType() == TextureType::TEXTURE_3D ? static_cast<int>(layer) : 0 })
							  .setImageExtent({ width, height, 1 });
		commandBuffer.copyImageToBuffer(texture.mImagePtr, vk::ImageLayout::eTransferSrcOptimal, *buffer, copy);
		texture.setState(commandBuffer, previousLayout, mip, arrayLayer);
	});
	return buffer;
}

std::vector<int32_t> DriverVk::readIntTexture(std::shared_ptr<TextureInterface> texture, unsigned mip, unsigned layer) {
	requireOwnerThread();
	const auto native = std::dynamic_pointer_cast<TextureVk>(texture);
	if (!native || native->getFormat() != PixelFormat::RG32_INT || mip != 0 || layer != 0) {
		throw std::invalid_argument("Vulkan integer readback requires an RG32_INT texture at mip and layer zero");
	}
	std::vector<int32_t> values(native->getWidth() * native->getHeight() * 2);
	const auto bytes = values.size() * sizeof(int32_t);
	auto buffer = copyTextureToReadback(*native, mip, layer, bytes);
	void* mapped = nullptr;
	if (vmaMapMemory(mAllocator, buffer.allocation(), &mapped) != VK_SUCCESS) {
		throw std::runtime_error("Integer texture readback map failed");
	}
	const auto result = vmaInvalidateAllocation(mAllocator, buffer.allocation(), 0, VK_WHOLE_SIZE);
	if (result == VK_SUCCESS) {
		std::memcpy(values.data(), mapped, bytes);
	}
	vmaUnmapMemory(mAllocator, buffer.allocation());
	if (result != VK_SUCCESS) {
		throw std::runtime_error("Integer texture readback invalidate failed");
	}
	return values;
}

std::vector<float> DriverVk::readTexture(std::shared_ptr<TextureInterface> texture, unsigned mip, unsigned layer) {
	const bool unorm = texture->getFormat() == PixelFormat::RGBA_INT || texture->getFormat() == PixelFormat::BGRA_INT;
	const bool packed = IsPackedFloatFormat(texture->getFormat());
	if (!unorm && !packed && texture->getFormat() != PixelFormat::RGBA_FLOAT && texture->getFormat() != PixelFormat::RG_FLOAT
		&& texture->getFormat() != PixelFormat::R_FLOAT && texture->getType() != TextureType::DEPTH) {
		throw std::runtime_error("Unsupported Vulkan readback format");
	}
	auto t = std::static_pointer_cast<TextureVk>(texture);
	const uint32_t w = std::max<size_t>(1, t->getWidth() >> mip), h = std::max<size_t>(1, t->getHeight() >> mip);
	const bool depth = t->getType() == TextureType::DEPTH;
	const bool red = t->getFormat() == PixelFormat::R_FLOAT && !depth;
	const unsigned channels = packed					? static_cast<unsigned>(PackedFloatReadbackChannels(t->getFormat()))
		: depth || red									? 1
		: texture->getFormat() == PixelFormat::RG_FLOAT ? 2
														: 4;
	std::vector<float> values(static_cast<size_t>(w) * h * channels);
	const size_t stagingBytes
		= packed ? static_cast<size_t>(w) * h * PackedFloatTexelBytes(t->getFormat()) : values.size() * (unorm ? 1 : sizeof(float));
	auto buffer = copyTextureToReadback(*t, mip, layer, stagingBytes);
	void* mapped = nullptr;
	if (vmaMapMemory(mAllocator, buffer.allocation(), &mapped) != VK_SUCCESS) {
		throw std::runtime_error("Readback map failed");
	}
	vmaInvalidateAllocation(mAllocator, buffer.allocation(), 0, VK_WHOLE_SIZE);
	if (packed) {
		DecodePackedFloatTexels(t->getFormat(), static_cast<const uint8_t*>(mapped), static_cast<size_t>(w) * h, values.data());
	}
	else if (unorm) {
		const auto* bytes = static_cast<const uint8_t*>(mapped);
		for (size_t i = 0; i < values.size(); ++i) {
			values[i] = bytes[i] / 255.f;
		}
	}
	else {
		std::memcpy(values.data(), mapped, values.size() * sizeof(float));
	}
	vmaUnmapMemory(mAllocator, buffer.allocation());
	if (red) {
		std::vector<float> rgba(static_cast<size_t>(w) * h * 4, 0);
		for (size_t i = 0; i < values.size(); ++i) {
			rgba[i * 4] = values[i];
			rgba[i * 4 + 3] = 1;
		}
		return rgba;
	}
	return values;
}

void DriverVk::dispatchGraphGroups(uint32_t x, uint32_t y, uint32_t z) {
	auto& cmd = getCurrentFrame().mCommandBuffer;
	EnsureComputeState(cmd);
	cmd.dispatch(x, y, z);
}

void DriverVk::dispatch(uint32_t x, uint32_t y, uint32_t z) {
	dispatchGraphGroups(x, y, z);
	finishComputeDispatch();
}

void DriverVk::finishComputeDispatch(vk::Buffer indirectArguments) {
	using Stage = vk::PipelineStageFlagBits2;
	using Access = vk::AccessFlagBits2;
	using Type = vk::DescriptorType;
	auto& cmd = getCurrentFrame().mCommandBuffer;
	const auto& shader = *mCurrentState.mShader;
	const auto fallback = [&] {
		const auto stages = indirectArguments ? Stage::eComputeShader | Stage::eDrawIndirect : vk::PipelineStageFlags2(Stage::eComputeShader);
		UtilityVk::SetMemoryBarrier(cmd, stages, Stage::eAllCommands);
	};
	if (shader.bindingMode() != ShaderBindingMode::Bound) {
		fallback();
		return;
	}

	// Legacy callers do not declare the next consumer. Confine visibility to the views actually bound to this dispatch.
	std::vector<vk::BufferMemoryBarrier2> buffers;
	std::vector<vk::ImageMemoryBarrier2> images;
	const auto addBuffer = [&](vk::Buffer buffer, vk::PipelineStageFlags2 sourceStage, vk::AccessFlags2 sourceAccess) {
		buffers.push_back(vk::BufferMemoryBarrier2()
				.setSrcStageMask(sourceStage)
				.setSrcAccessMask(sourceAccess)
				.setDstStageMask(Stage::eAllCommands)
				.setDstAccessMask(Access::eMemoryRead | Access::eMemoryWrite)
				.setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
				.setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
				.setBuffer(buffer)
				.setSize(VK_WHOLE_SIZE));
	};
	if (indirectArguments) {
		addBuffer(indirectArguments, Stage::eDrawIndirect, Access::eIndirectCommandRead);
	}
	for (const auto& binding : shader.mRequiredDescriptorBindings) {
		if (binding.descriptorCount != 1) {
			fallback();
			return;
		}
		switch (binding.descriptorType) {
		case Type::eStorageBuffer:
			addBuffer(
				*mStorageBuffers.at(binding.binding)->getBuffer(), Stage::eComputeShader, Access::eShaderStorageRead | Access::eShaderStorageWrite);
			break;
		case Type::eUniformBuffer:
			addBuffer(*mUniformBuffers.at(binding.binding)->getBuffer(), Stage::eComputeShader, Access::eUniformRead);
			break;
		case Type::eStorageImage:
		case Type::eCombinedImageSampler: {
			const auto& texture = *mTextures.at(binding.binding);
			if (texture.mImage.isAliased()) {
				fallback();
				return;
			}
			auto range = texture.subresourceRange(0, 0);
			const bool storage = binding.descriptorType == Type::eStorageImage;
			const auto view = mStorageImageBindings.find(binding.binding);
			if (storage && view != mStorageImageBindings.end()) {
				range = texture.subresourceRange(view->second.Mip, view->second.Layer);
			}
			else {
				range.setLevelCount(storage ? 1u : VK_REMAINING_MIP_LEVELS).setLayerCount(VK_REMAINING_ARRAY_LAYERS);
			}
			const vk::AccessFlags2 sourceAccess
				= storage ? Access::eShaderStorageRead | Access::eShaderStorageWrite : vk::AccessFlags2(Access::eShaderSampledRead);
			images.push_back(vk::ImageMemoryBarrier2()
					.setSrcStageMask(Stage::eComputeShader)
					.setSrcAccessMask(sourceAccess)
					.setDstStageMask(Stage::eAllCommands)
					.setDstAccessMask(Access::eMemoryRead | Access::eMemoryWrite)
					.setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
					.setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
					.setOldLayout(vk::ImageLayout::eGeneral)
					.setNewLayout(vk::ImageLayout::eGeneral)
					.setImage(texture.mImagePtr)
					.setSubresourceRange(range));
			break;
		}
		default:
			fallback();
			return;
		}
	}
	if (!buffers.empty() || !images.empty()) {
		cmd.pipelineBarrier2(vk::DependencyInfo().setBufferMemoryBarriers(buffers).setImageMemoryBarriers(images));
	}
}

void DriverVk::dispatchMipCompute(
	uint32_t x, uint32_t y, uint32_t z, const std::shared_ptr<TextureInterface>& texture, uint32_t mip, uint32_t layer) {
	auto& cmd = getCurrentFrame().mCommandBuffer;
	EnsureComputeState(cmd);
	const auto native = std::static_pointer_cast<TextureVk>(texture);
	if (!native || native->state(mip, layer) != vk::ImageLayout::eGeneral) {
		throw std::invalid_argument("Vulkan mip dispatch requires a bound storage image subresource");
	}
	cmd.dispatch(x, y, z);

	// An unchanged layout still needs a memory dependency for the next mip's storage read.
	const auto barrier = vk::ImageMemoryBarrier2()
							 .setSrcStageMask(vk::PipelineStageFlagBits2::eComputeShader)
							 .setSrcAccessMask(vk::AccessFlagBits2::eShaderStorageWrite)
							 .setDstStageMask(vk::PipelineStageFlagBits2::eAllCommands)
							 .setDstAccessMask(vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite)
							 .setOldLayout(vk::ImageLayout::eGeneral)
							 .setNewLayout(vk::ImageLayout::eGeneral)
							 .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
							 .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
							 .setImage(native->mImagePtr)
							 .setSubresourceRange(native->subresourceRange(mip, layer));
	cmd.pipelineBarrier2(vk::DependencyInfo().setImageMemoryBarriers(barrier));
}

void DriverVk::EnsureComputePipelineState(vk::raii::CommandBuffer& cmd, const ShaderVk& shader) {
	PipelineKey key;
	key.compute = true;
	key.shaderId = shader.getId();
	key.shaderGeneration = shader.generation();
	key.layout = PROFILER::GpuHandleValue(static_cast<VkPipelineLayout>(*shader.mPipelineLayout));
	if (mBoundComputePipelineKey == key) {
		return;
	}

	IKIGAI_PROFILE_SCOPE("Vulkan Resolve and Bind Compute Pipeline");
	auto pipeline = mStates.find(key);
	if (pipeline == mStates.end()) {
		auto stage = vk::PipelineShaderStageCreateInfo()
						 .setStage(vk::ShaderStageFlagBits::eCompute)
						 .setModule(*shader.mComputeShaderModule)
						 .setPName("main");
		auto info = vk::ComputePipelineCreateInfo().setStage(stage).setLayout(*shader.mPipelineLayout);
		VkPipelineCreationFeedback feedback {};
		VkPipelineCreationFeedbackCreateInfo feedbackInfo { VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO };
		if (mPipelineCacheFeedback) {
			feedbackInfo.pPipelineCreationFeedback = &feedback;
			info.setPNext(&feedbackInfo);
		}
		UTILS::LoadTimer timing("compute-pipeline", Config::PROFILE_LOADING, shader.mPath);
		pipeline = mStates.emplace(key, mDevice.createComputePipeline(*mPipelineCache ? &mPipelineCache : nullptr, info)).first;
		if (mPipelineCacheFeedback && (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT)) {
			std::cerr << "PSO_DISK_CACHE backend=vulkan pipeline=compute application_hit="
					  << !!(feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) << " duration_ns=" << feedback.duration
					  << '\n';
		}
#if IKIGAI_ENABLE_MEMORY_TRACKING
		const auto handle = PROFILER::GpuHandleValue(static_cast<VkPipeline>(*pipeline->second));
		try {
			mGpuPipelines.emplace(handle,
				PROFILER::TrackGpuObject(PROFILER::GpuBackend::Vulkan, reinterpret_cast<std::uintptr_t>(static_cast<VkDevice>(*mDevice)), handle,
					PROFILER::GpuResourceKind::Pipeline, "Compute pipeline"));
		} catch (...) {
			PROFILER::GpuMemoryProfiler::instance().noteDroppedRecord();
		}
#endif
	}
	cmd.bindPipeline(vk::PipelineBindPoint::eCompute, *pipeline->second);
	static const bool profileBinds = std::getenv("IKIGAI_PROFILE_PIPELINE_BINDS") != nullptr;
	if (profileBinds) {
		std::cout << "PSO_BIND backend=vulkan compute=1 generation=" << key.shaderGeneration << " path=" << shader.mPath << '\n';
	}
	mBoundComputePipelineKey = std::move(key);
}

void DriverVk::EnsureComputeState(vk::raii::CommandBuffer& cmd) try {
	requireUsableDevice();
	// Orders earlier graphics/transfer work (including indirect-argument reads) before compute writes.
	EnsureMemoryState(cmd, vk::PipelineStageFlagBits2::eComputeShader);
	deactivateRenderPass();
	auto shader = mCurrentState.mShader;
	if (!*shader->mComputeShaderModule) {
		throw std::runtime_error("Dispatch requires compute shader");
	}
	EnsureComputePipelineState(cmd, *shader);
	std::unordered_set<uint32_t> ignored;
	PushDescriptors(cmd, vk::PipelineBindPoint::eCompute, shader->mPipelineLayout, shader->mRequiredDescriptorBindings, ignored);
	mBoundPipelineKey.reset();
	graphics_pipeline_ignore_bindings.clear();
	setDirty(Dirty::PIPELINE);
} catch (const vk::DeviceLostError& error) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, error.what());
}

void DriverVk::drawIndexed(uint32_t index_count, uint32_t index_offset, uint32_t instance_count) {
	if (!index_count || !instance_count) {
		return;
	}
	validateVertexDraw({ index_count, index_offset, instance_count, 0, 0, true });
	EnsureGraphicsState(true);
	getCurrentFrame().mCommandBuffer.drawIndexed(index_count, instance_count, index_offset, 0, 0);
}

void DriverVk::setClearColor(const MATH::Vector4f& color) {
	mClearColor = color;
}

void DriverVk::setClearColor(float r, float g, float b, float a) {
	mClearColor = { r, g, b, a };
}

void DriverVk::renderGraphBarrier(bool) {
	deactivateRenderPass();
	UtilityVk::SetMemoryBarrier(getCurrentFrame().mCommandBuffer, vk::PipelineStageFlagBits2::eAllCommands, vk::PipelineStageFlagBits2::eAllCommands);
}

void DriverVk::renderGraphImageBarrier(TextureInterface& texture, const GraphImageBarrier& barrier) {
	constexpr auto depthStages = vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests;
	auto nativeBarrier = vk::ImageMemoryBarrier2().setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED).setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED);
	switch (barrier.Before) {
	case GraphImageAccess::DepthAttachmentWrite:
		nativeBarrier.setSrcStageMask(depthStages).setSrcAccessMask(vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
		break;
	case GraphImageAccess::StorageWrite:
		nativeBarrier.setSrcStageMask(vk::PipelineStageFlagBits2::eComputeShader).setSrcAccessMask(vk::AccessFlagBits2::eShaderStorageWrite);
		break;
	default:
		throw std::invalid_argument("Unsupported Vulkan graph image producer access");
	}

	// Vulkan descriptors in this driver use GENERAL for both sampled and storage images.
	nativeBarrier.setNewLayout(vk::ImageLayout::eGeneral);
	switch (barrier.After) {
	case GraphImageAccess::StorageRead:
		nativeBarrier.setDstStageMask(vk::PipelineStageFlagBits2::eComputeShader).setDstAccessMask(vk::AccessFlagBits2::eShaderStorageRead);
		break;
	case GraphImageAccess::ComputeSampledRead:
		nativeBarrier.setDstStageMask(vk::PipelineStageFlagBits2::eComputeShader).setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
		break;
	case GraphImageAccess::GraphicsSampledRead:
		nativeBarrier.setDstStageMask(vk::PipelineStageFlagBits2::eAllGraphics).setDstAccessMask(vk::AccessFlagBits2::eShaderSampledRead);
		break;
	default:
		throw std::invalid_argument("Unsupported Vulkan graph image consumer access");
	}

	const auto aspect = barrier.Aspect == GraphImageAspect::Depth ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor;
	nativeBarrier.setSubresourceRange(
		vk::ImageSubresourceRange(aspect, barrier.FirstMip, barrier.MipCount ? barrier.MipCount : VK_REMAINING_MIP_LEVELS, barrier.FirstLayer,
			barrier.LayerCount ? barrier.LayerCount : VK_REMAINING_ARRAY_LAYERS));
	deactivateRenderPass();
	static_cast<TextureVk&>(texture).applyImageBarrier(getCurrentFrame().mCommandBuffer, nativeBarrier);
}

void DriverVk::activateAliasedRenderTarget(TextureInterface& texture) {
	// A global barrier covers accesses through the previous image sharing this allocation.
	renderGraphBarrier(false);
	auto& native = static_cast<TextureVk&>(texture);
	native.resetAliasedState(getCurrentFrame().mCommandBuffer);
}

void DriverVk::submit() {
	presentFrame();
	waitForPresentedFrame();
	finishPresent();
}

void DriverVk::presentFrame() try {
	requireUsableDevice();
#ifdef OCULUS
	end();
#else
	if (!mPresentationUIRendered) {
		if (auto* imgui = IKIGAI::IMGUI::Get()) {
			imgui->renderDrawData();
		}
	}
	end();
	const auto& screenshot = IKIGAI::CAPTURE::ScreenshotService::Get();
	auto& readback = screenshotReadback();
	if (screenshot.pending() && (screenshot.textureName().empty() || readback.hasSource())) {
		const bool bgra = mSurfaceFormat.format == vk::Format::eB8G8R8A8Unorm || mSurfaceFormat.format == vk::Format::eB8G8R8A8Srgb;
		readback.captureBackbuffer(*this, getCurrentFrame().mFrameBuffer->getTextures().at(0), bgra);
	}

	const auto& render_complete_semaphore = getCurrentFrame().mRenderCompleteSemaphore;
	latencySubmitEnd();

	vk::PresentInfoKHR presentInfo {};
	presentInfo.setWaitSemaphores(*render_complete_semaphore);
	auto& ctx = getCurrentSwapchainContext();
	const vk::SwapchainKHR presentedSwapchain = ctx.sdkSwapchain ? vk::SwapchainKHR(ctx.sdkSwapchain) : *ctx.swapchain;
	presentInfo.setSwapchains(presentedSwapchain);
	presentInfo.setImageIndices(mFrameIndex);
#ifdef IKIGAI_USE_STREAMLINE
	if (mDlssRuntime && !ctx.streamline) {
		std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime)->commonPresentBefore();
	}
#endif

	VkResult result;
	if (ctx.sdkPresent) {
#ifdef IKIGAI_USE_STREAMLINE
		if (mDlssRuntime) {
			std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime)->marker(sl::PCLMarker::ePresentStart);
		}
#endif
		IKIGAI_PROFILE_SCOPE("Vulkan SDK Present");
		result = ctx.sdkPresent(&static_cast<const VkPresentInfoKHR&>(presentInfo));
	}
	else {
		IKIGAI_PROFILE_SCOPE("Vulkan Queue Present");
		result = mQueue.getDispatcher()->vkQueuePresentKHR(*mQueue, &static_cast<const VkPresentInfoKHR&>(presentInfo));
	}
	if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
		ctx.recreatePending = true;
	}
	else {
		checkFrameResult(result, ctx.sdkPresent ? "SDK present" : "vkQueuePresentKHR");
	}
#ifdef IKIGAI_USE_STREAMLINE
	if (mDlssRuntime && !ctx.streamline) {
		std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime)->commonPresentAfter();
	}
	if (mDlssRuntime) {
		std::static_pointer_cast<StreamlineRuntime>(mDlssRuntime)->marker(sl::PCLMarker::ePresentEnd);
	}
#endif

	mSemaphoreIndex = (mSemaphoreIndex + 1) % getCurrentSwapchainContext().frames.size();
#endif
	if (!settings.pipelined()) {
		++mSubmissionEpoch;
	}
} catch (const vk::DeviceLostError&) {
	checkFrameResult(VK_ERROR_DEVICE_LOST, "present frame");
}

void DriverVk::finishPresent() {
	IKIGAI_PROFILE_SCOPE("Vulkan Finish Present");
	requireUsableDevice();
	if (settings.pipelined()) {
		if (mFrameGeneration) {
			// Vulkan FG consumes the graph's shared inputs on SDK queues. Its
			// present drain follows graphics completion before the next recording.
			waitForCompletion(completion().lastSubmitted());
		}
		else {
			collectCompletedFrames();
		}
	}
	else {
		// The frame fence also covers the readback copies.
		releaseCompletedFrame();
		mCompletedEpoch = mSubmissionEpoch - 1;
	}
	if (mFrameGeneration) {
		IKIGAI_PROFILE_SCOPE("Vulkan Wait for Generated Presents");
		mFrameGeneration->waitForPresents();
		mFrameGeneration->afterPresent();
		mFrameGenerationStatus = mFrameGeneration->status();
	}
#ifdef OCULUS
	mFrameIndex = (mFrameIndex + 1) % getCurrentSwapchainContext().frames.size();
	if (getCurrentFrame().Completion.Value) {
		waitForCompletion(getCurrentFrame().Completion);
	}
#else
	nextFrame();
#endif
	begin();
}

void DriverVk::resetViewport() {
	setDirty(Dirty::VIEWPORT);
	mViewport = std::nullopt;
}

void DriverVk::resetScissor() {
	setDirty(Dirty::SCISSOR);
	mScissor = std::nullopt;
}

void DriverVk::resetBlending() {
	setDirty(Dirty::BLENDING);
	mBlendMode = std::nullopt;
}

void DriverVk::resetDepth() {
	setDirty(Dirty::DEPTH);
	mDepthMode = std::nullopt;
}

void DriverVk::resetStencil() {
	setDirty(Dirty::STENCIL);
	mStencilMode = std::nullopt;
}

std::shared_ptr<TextureInterface> DriverVk::createTexture(
	const std::string& path, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	return TextureVk::Create(path, allocator, deleter);
}
std::shared_ptr<TextureInterface> DriverVk::createTextureAtlas(
	const std::string& path, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	return TextureAtlasVk::CreateAtlas(path, generateMipmap, allocator, deleter);
}
std::shared_ptr<TextureInterface> DriverVk::createTexture(const TextureResource& res, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	return TextureVk::Create(res, allocator, deleter);
}
std::shared_ptr<TextureInterface> DriverVk::createTexture(
	const TextureResource& res, const std::vector<std::vector<uint8_t>>& fileData, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	return TextureVk::Create(res, fileData, allocator, deleter);
}
std::shared_ptr<TextureInterface> DriverVk::createTextureAtlas(
	const TextureResource& res, const std::vector<std::vector<uint8_t>>& fileData, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	return TextureAtlasVk::CreateAtlasFromResource(res, fileData, allocator, deleter);
}
std::shared_ptr<TextureInterface> DriverVk::createTexture(
	const std::string& name, const std::vector<uint8_t>& data, bool generateMipmap, UTILS::IAllocator* allocator, TextureDeleter deleter) {
	// TextureLoader::CreateFromFile() goes through this overload. It used to return nullptr, so every
	// file texture silently fell back to the default (pink) texture.
	TextureResource res;
	res.path = name;
	res.useMipmap = generateMipmap;
	res.pathTexture.push_back(name);
	return TextureVk::Create(res, std::vector<std::vector<uint8_t>> { data }, allocator, deleter);
}

std::shared_ptr<ShaderInterface> DriverVk::createShader(const std::string& vertexPath, const std::string& fragmentPath) {
	std::map<ShaderType, std::string> paths;
	paths[ShaderType::VERTEX] = vertexPath;
	paths[ShaderType::FRAGMENT] = fragmentPath;
	return ShaderVk::CreateFromPath(paths);
}

std::shared_ptr<ShaderInterface> DriverVk::createShader(const ShaderResource& res, UTILS::IAllocator* allocator, ShaderDeleter deleter) {
	return AllocateShader<ShaderVk>(allocator, deleter, res);
}

std::shared_ptr<ModelInterface> DriverVk::createModel(const std::string& path, UTILS::IAllocator* allocator, ModelDeleter deleter) {
	ModelDeleter finalDeleter = [deleter](ModelInterface* m) {
		if (deleter) {
			deleter(m);
		}
	};
	return AllocateModel<ModelVk>(allocator, std::move(finalDeleter), path);
}

std::shared_ptr<MaterialInterface> DriverVk::createMaterial(const MaterialResource& res, UTILS::IAllocator* allocator, MaterialDeleter deleter) {
	MaterialDeleter finalDeleter = [deleter](MaterialInterface* m) {
		if (deleter) {
			deleter(m);
		}
	};
	return AllocateMaterial<MaterialVk>(allocator, std::move(finalDeleter), res);
}

std::shared_ptr<FrameBufferInterface> DriverVk::createFrameBuffer(
	const std::vector<std::shared_ptr<TextureInterface>>& textures, std::shared_ptr<TextureInterface> depth, unsigned mip, unsigned layer) {
	return std::make_shared<FrameBufferVk>(textures, depth, mip, layer);
}

void DriverVk::draw(const MeshInterface& mesh, PrimitiveMode primitive, uint32_t instances) {
	if (instances > 0) {
		setPrimitiveMode(primitive);
		mesh.bind();
		if (mesh.getIndexCount() > 0) {
			drawIndexed(static_cast<uint32_t>(mesh.getIndexCount()), 0, instances);
		}
		else {
			draw(static_cast<uint32_t>(mesh.getVertexCount()), 0, instances);
		}
		mesh.unbind();
	}
}

std::shared_ptr<UniformBufferInterface> DriverVk::createUniformBuffer(const void* data, size_t size) {
	return std::make_shared<UniformBufferVk>(const_cast<void*>(data), size);
}

std::shared_ptr<StorageBufferInterface> DriverVk::createStorageBuffer(const void* data, size_t size, size_t stride) {
	return std::make_shared<StorageBufferVk>(const_cast<void*>(data), size, stride);
}

void DriverVk::setFrameBuffer(std::shared_ptr<FrameBufferInterface> frameBuffer) {
	deactivateRenderPass();
	UtilityVk::SetMemoryBarrier(getCurrentFrame().mCommandBuffer, vk::PipelineStageFlagBits2::eAllGraphics, vk::PipelineStageFlagBits2::eAllGraphics);
	if (mCurrentState.mFrameBuffer != frameBuffer) {
		setDirty(Dirty::BLENDING);
	}
	mCurrentState.mFrameBuffer = std::static_pointer_cast<FrameBufferVk>(frameBuffer);
}

void DriverVk::resetFrameBuffer() {
	setFrameBuffer(nullptr);
}

void IKIGAI::RENDER::DriverVk::draw(const DrawArguments& args) {
	if (!args.count || !args.instanceCount) {
		return;
	}
	validateVertexDraw(args);
	EnsureGraphicsState(args.indexed);
	auto& cmd = getCurrentFrame().mCommandBuffer;
	if (args.indexed) {
		cmd.drawIndexed(args.count, args.instanceCount, args.first, args.baseVertex, args.firstInstance);
	}
	else {
		cmd.draw(args.count, args.instanceCount, args.first, args.firstInstance);
	}
}

IKIGAI::RENDER::BindlessCapabilities IKIGAI::RENDER::DriverVk::bindlessCapabilities() const {
	return mBindlessCapabilities;
}
uint32_t IKIGAI::RENDER::DriverVk::maxFragmentSampledTextures() const {
	const auto limits = mPhysicalDevice.getProperties().limits;
	return std::min(limits.maxPerStageDescriptorSampledImages, limits.maxPerStageDescriptorSamplers);
}
namespace {
const bool kRegisterVkBackend = [] {
	IKIGAI::RENDER::RegisterRenderBackend(IKIGAI::RENDER::RenderSettings::Backend::VULKAN,
		[] { return std::make_unique<IKIGAI::RENDER::DriverVk>(); });
	return true;
}();
}
#endif
