#pragma once

#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/resourceStruct.h"
#include "resourceManager.h"
#include "utilsModule/event.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace IKIGAI {
namespace RENDER {
	class ShaderInterface;
}
}

namespace IKIGAI {
namespace RESOURCES {
	// Optional per-compilation input. Never publish draft bytes through the VFS or resource cache.
	struct ShaderSourceContext {
		struct Location {
			std::string path {};
			int line = 0;
		};
		// Seeded with drafts, filled on first read so every variant sees identical bytes.
		std::unordered_map<std::string, std::string>& buffers;
		std::vector<Location> lines {};
		Location reading {};
	};

	class ShaderLoader : public ResourceManager<RENDER::ShaderInterface, RENDER::ShaderResource> {
	public:
#ifdef USE_EDITOR
		// Includes private programs created by passes without a resource cache key.
		std::vector<ResourcePtr<RENDER::ShaderInterface>> liveShaders();
		void refreshShaderWatches(const std::vector<const RENDER::ShaderInterface*>& changed);
#endif
		ResourcePtr<RENDER::ShaderInterface> loadMaterialShader(const std::string& path, unsigned additionalLayers);
		static RENDER::RayTracingProgramResource LoadProgramResource(const std::string& filePath);
		static std::unordered_set<std::string> ResolveSources(RENDER::ShaderResource& resource);
		static std::string ResolveStage(const RENDER::ShaderResource& resource, const std::string& path,
			std::unordered_set<std::string>& dependencies, ShaderSourceContext* context = nullptr);
		static ResourcePtr<RENDER::ShaderInterface> Create(
			const std::string& filePath, UTILS::IAllocator* allocator = nullptr, RENDER::ShaderDeleter deleter = nullptr);
		static ResourcePtr<RENDER::ShaderInterface> CreateFromResource(
			const RENDER::ShaderResource& res, UTILS::IAllocator* allocator = nullptr, RENDER::ShaderDeleter deleter = nullptr);

		static ResourcePtr<RENDER::ShaderInterface> CreateFromSource(const std::string& vertexShader, const std::string& fragmentShader,
			const std::string& geometryShader = "", const std::string& tessCompShader = "", const std::string& tessEvoluationShader = "",
			const std::string& computeShader = "", UTILS::IAllocator* allocator = nullptr, RENDER::ShaderDeleter deleter = nullptr);
		static void Recompile(RENDER::ShaderInterface& shader, const RENDER::ShaderResource& res);

	protected:
		COROUTINE::Task<ResourcePtr<RENDER::ShaderInterface>> createResourceTask(
			std::string path, ELoadingType type, std::shared_ptr<ResourceLoadControl> control) override;
		virtual std::shared_ptr<RENDER::ShaderInterface> createResource(const std::string& path) override;
		virtual std::shared_ptr<RENDER::ShaderInterface> createResource(const std::string& path, ELoadingType type) override;
		virtual std::shared_ptr<RENDER::ShaderInterface> createResource(const std::string& path, ELoadingType type, std::any data) override;

		bool reloadResource(std::weak_ptr<RENDER::ShaderInterface> weakRes, const std::string& path) override;
		void addFileWatchSubscribe(
			const std::string& path, const std::unordered_set<std::string>& previous, std::weak_ptr<RENDER::ShaderInterface> shader) override;
#ifdef USE_EDITOR
	private:
		std::vector<std::weak_ptr<RENDER::ShaderInterface>> mInstances {};
#endif
	};
}
}
