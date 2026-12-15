#pragma once
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "resourceManager.h"
#include "utilsModule/event.h"
#include "utilsModule/idGenerator.h"
#include <string>

namespace IKIGAI::RENDER {
class MaterialInterface;
}

namespace IKIGAI {
namespace RESOURCES {
	class MaterialLoader : public ResourceManager<RENDER::MaterialInterface, RENDER::MaterialResource> {
	public:
		static ResourcePtr<RENDER::MaterialInterface> Create(
			const std::string& path, UTILS::IAllocator* allocator = nullptr, RENDER::MaterialDeleter deleter = nullptr);
		// A detached snapshot, never registered under the source asset's cache key.
		static ResourcePtr<RENDER::MaterialInterface> CreateInstance(RENDER::MaterialInterface& source);
		// Keep only explicit differences from the typed parent, excluding implicit defaults.
		static nlohmann::json Serialize(const RENDER::MaterialResource& descriptor);
		static nlohmann::json ResetOperations(const RENDER::MaterialResource& descriptor, const RENDER::MaterialResource& parent);

	private:
		COROUTINE::Task<ResourcePtr<RENDER::MaterialInterface>> createResourceTask(
			std::string path, ELoadingType type, std::shared_ptr<ResourceLoadControl> control) override;
		// Вспомогательные: с кэшем и filewatcher
		ResourcePtr<RENDER::MaterialInterface> createFromResource(const std::string& path);

		ResourcePtr<RENDER::MaterialInterface> createResource(const std::string& path) override;
		ResourcePtr<RENDER::MaterialInterface> createResource(const std::string& path, ELoadingType type) override;
		ResourcePtr<RENDER::MaterialInterface> createResource(const std::string& path, ELoadingType type, std::any data) override;

		virtual bool reloadResource(std::weak_ptr<RENDER::MaterialInterface> weakRes, const std::string& config) override;
	};
}
}
