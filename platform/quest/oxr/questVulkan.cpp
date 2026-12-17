#include "windowModule/window/window.h"
#include <algorithm>
#include <stdexcept>
#include <volk.h>

namespace IKIGAI::WINDOW {
namespace {
	template <class Function> Function loadXr(XrInstance instance, const char* name) {
		PFN_xrVoidFunction address = nullptr;
		if (XR_FAILED(xrGetInstanceProcAddr(instance, name, &address)) || !address) {
			throw std::runtime_error(std::string("OpenXR missing ") + name);
		}
		return reinterpret_cast<Function>(address);
	}

	void checkCreation(const char* operation, XrResult xr, VkResult vk) {
		if (XR_FAILED(xr) || vk != VK_SUCCESS) {
			throw std::runtime_error(std::string(operation) + " failed, XR=" + std::to_string(xr) + ", Vulkan=" + std::to_string(vk));
		}
	}
}

uint32_t Window::vulkanApiVersion(uint32_t available) const {
	XrGraphicsRequirementsVulkan2KHR requirements { XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR };
	auto query = loadXr<PFN_xrGetVulkanGraphicsRequirements2KHR>(m_instance, "xrGetVulkanGraphicsRequirements2KHR");
	if (XR_FAILED(query(m_instance, m_systemId, &requirements))) {
		throw std::runtime_error("Cannot query OpenXR Vulkan requirements");
	}
	auto version = [](XrVersion value) { return VK_MAKE_API_VERSION(0, XR_VERSION_MAJOR(value), XR_VERSION_MINOR(value), 0); };
	// OpenXR reports its highest tested instance version. A newer compatible loader may still work.
	const uint32_t tested = version(requirements.maxApiVersionSupported);
	const uint32_t effective = std::min(available, std::max(tested, uint32_t(VK_API_VERSION_1_3)));
	if (effective > tested) {
		LOGW("OpenXR tested up to Vulkan %u.%u, trying Vulkan 1.3", VK_API_VERSION_MAJOR(tested), VK_API_VERSION_MINOR(tested));
	}
	if (effective < version(requirements.minApiVersionSupported)) {
		throw std::runtime_error("OpenXR requires a newer Vulkan version");
	}
	return effective;
}

VkInstance Window::createVulkanInstance(const VkInstanceCreateInfo& info) const {
	XrVulkanInstanceCreateInfoKHR create { XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR };
	create.systemId = m_systemId;
	create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
	create.vulkanCreateInfo = &info;
	auto fn = loadXr<PFN_xrCreateVulkanInstanceKHR>(m_instance, "xrCreateVulkanInstanceKHR");
	VkInstance instance = VK_NULL_HANDLE;
	VkResult result = VK_ERROR_INITIALIZATION_FAILED;
	const auto xr = fn(m_instance, &create, &instance, &result);
	checkCreation("xrCreateVulkanInstanceKHR", xr, result);
	return instance;
}

VkPhysicalDevice Window::vulkanPhysicalDevice(VkInstance instance) const {
	XrVulkanGraphicsDeviceGetInfoKHR info { XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR };
	info.systemId = m_systemId;
	info.vulkanInstance = instance;
	auto fn = loadXr<PFN_xrGetVulkanGraphicsDevice2KHR>(m_instance, "xrGetVulkanGraphicsDevice2KHR");
	VkPhysicalDevice physical = VK_NULL_HANDLE;
	if (XR_FAILED(fn(m_instance, &info, &physical)) || !physical) {
		throw std::runtime_error("OpenXR did not select a Vulkan GPU");
	}
	return physical;
}

VkDevice Window::createVulkanDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo& info) const {
	XrVulkanDeviceCreateInfoKHR create { XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR };
	create.systemId = m_systemId;
	create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
	create.vulkanPhysicalDevice = physical;
	create.vulkanCreateInfo = &info;
	auto fn = loadXr<PFN_xrCreateVulkanDeviceKHR>(m_instance, "xrCreateVulkanDeviceKHR");
	VkDevice device = VK_NULL_HANDLE;
	VkResult result = VK_ERROR_INITIALIZATION_FAILED;
	const auto xr = fn(m_instance, &create, &device, &result);
	checkCreation("xrCreateVulkanDeviceKHR", xr, result);
	return device;
}

bool Window::bindVulkan(const XrGraphicsBindingVulkan2KHR& binding, bool densityMaps, bool multiview) {
	mMultiview = multiview;
	try {
		initializeSession(&binding, densityMaps);
		return mMultiview;
	} catch (...) {
		shutdownXr();
		throw;
	}
}

void Window::unbindVulkan() {
	shutdownXr();
}
}
