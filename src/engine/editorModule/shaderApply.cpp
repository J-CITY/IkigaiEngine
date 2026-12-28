#include "shaderApply.h"

#ifdef USE_EDITOR
#include "renderModule/backends/interface/shaderInterface.h"
#include "renderModule/gameRendererInterface.h"
#include "renderModule/render.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/serviceManager.h"
#include "resourceModule/shaderManager.h"
#include <algorithm>
#include <set>
#include <tuple>

namespace IKIGAI::EDITOR {
namespace {
	using RESOURCES::ShaderLoader;
	using Shader = std::shared_ptr<RENDER::ShaderInterface>;

	struct Replacement {
		Shader current {};
		Shader prepared {};

		bool swap() noexcept {
			if (!current->adoptReloadedShader(*prepared)) {
				return false;
			}
			current->mSourceDependencies.swap(prepared->mSourceDependencies);
			return true;
		}
	};

	void waitForFrame(RENDER::Renderer& renderer) {
		if (renderer.hasActiveFrame()) {
			throw std::logic_error("Apply requires a frame boundary");
		}
		renderer.flush();
		renderer.waitForPendingPresent();
		auto* driver = renderer.getDriver();
		driver->requireOwnerThread();
		driver->waitForCompletion(driver->completion().lastSubmitted());
		if (driver->mFrameGeneration) {
			driver->mFrameGeneration->waitForPresents();
		}
	}
}

ShaderApplyResult ApplyShaderProgram(RENDER::Renderer& renderer, RENDER::GameRendererInterface& game, const std::string& program, unsigned layers,
	const std::string& activeSource, ShaderBuffers buffers, const std::vector<std::string>& changedSources) {
	ShaderApplyResult result;
	auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
	auto& loader = RESOURCES::ServiceManager::Get<ShaderLoader>();
	const auto generation = files.generation();
	std::map<std::string, ShaderProgram> descriptors;
	std::set<std::pair<std::string, unsigned>> variants;
	std::unordered_set<std::string> affected;
	// Cached and pass-private instances can fail with the same diagnostic.
	const auto report = [&](ShaderIssue issue) {
		const auto fields = [](const ShaderIssue& value) { return std::tie(value.stage, value.path, value.line, value.message); };
		if (std::ranges::find(result.errors, fields(issue), fields) == result.errors.end()) {
			result.errors.push_back(std::move(issue));
		}
	};
	const auto build = [&](const std::string& path, unsigned count) -> Shader {
		const auto [entry, inserted] = descriptors.try_emplace(path);
		if (inserted) {
			entry->second = ReadShaderProgram(path);
		}
		auto candidate = CompileShaderProgram(renderer, entry->second, count, buffers);
		if (!candidate.shader) {
			if (candidate.errors.empty()) {
				candidate.errors.push_back({ "Program", path, 0, "Named modules must be rebuilt by their render graph step" });
			}
			for (auto& issue : candidate.errors) {
				issue.stage = path + " [layers " + std::to_string(count) + "] " + issue.stage;
				report(std::move(issue));
			}
			return {};
		}
		for (const auto& source : changedSources) {
			if (candidate.shader->mSourceDependencies.contains(source)) {
				affected.insert(source);
			}
		}
		return std::move(candidate.shader);
	};

	std::vector<Replacement> batch;
	std::vector<const RENDER::ShaderInterface*> changed;
	Shader preview;
	try {
		waitForFrame(renderer);
		preview = build(program, layers);
		if (!preview) {
			return result;
		}
		if (!preview->mSourceDependencies.contains(activeSource)) {
			throw std::runtime_error("Active source no longer belongs to the selected program. Refresh files and select it again.");
		}
		affected.insert(activeSource);
		auto live = loader.liveShaders();
		// A second program using a shared include can itself consume another open draft.
		// Expand until every loaded user of those edits has a separate replacement.
		size_t previous = 0;
		do {
			previous = affected.size();
			for (auto& target : live) {
				if (!target) {
					continue;
				}
				const auto path = ShaderLoader::NormalizePath(target->mPath);
				if (path != program && !std::ranges::any_of(target->mSourceDependencies, [&](const auto& source) {
						return affected.contains(ShaderLoader::NormalizePath(source));
					})) {
					continue;
				}
				const auto count = target->compiledPbrLayerCount();
				auto prepared = build(path, count);
				if (prepared) {
					try {
						target->validateReloadedShader(prepared);
					} catch (const std::invalid_argument& error) {
						report({ "Apply [layers " + std::to_string(count) + "]", path, 0, error.what() });
						target.reset();
						continue;
					}
					variants.emplace(path, count);
					changed.push_back(target.get());
					batch.push_back({ std::move(target), std::move(prepared) });
				}
				else {
					target.reset();
				}
			}
		} while (affected.size() != previous);
		if (!result.errors.empty()) {
			return result;
		}
		if (batch.empty()) {
			throw std::runtime_error("No loaded programs use this source. Use Compile for preview.");
		}

		// Retirement may allocate. Complete it for the entire validated batch before publishing any shader.
		for (const auto& replacement : batch) {
			replacement.current->prepareReloadedShader(replacement.prepared);
		}
		auto mountLock = files.lockGeneration(generation);
		if (!mountLock.owns_lock()) {
			throw std::runtime_error("Resource mounts changed during compilation. Retry Apply.");
		}
		for (size_t i = 0; i < batch.size(); ++i) {
			if (!batch[i].swap()) {
				// Defensive rollback for a backend rejecting a prevalidated replacement.
				while (i > 0) {
					batch[--i].swap();
				}
				throw std::runtime_error("Backend rejected shader replacement");
			}
		}
	} catch (const std::exception& error) {
		result.errors.push_back({ "Apply", program, 0, error.what() });
		return result;
	}

	game.shadersReloaded(changed);
	result.instances = batch.size();
	result.variants = variants.size();
	result.preview = std::move(preview);
	result.sources = std::move(affected);
	try {
		loader.refreshShaderWatches(changed);
	} catch (const std::exception& error) {
		result.warning = std::string("Could not update file watches: ") + error.what();
	}
	return result;
}
}
#endif
