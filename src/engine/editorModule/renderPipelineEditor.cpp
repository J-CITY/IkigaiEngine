#include "renderPipelineEditor.h"

#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "renderModule/gameRenderer.h"
#include "resourceModule/fileSystem/fileSystem.h"
#include "resourceModule/jsonLoader.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace IKIGAI::EDITOR {
namespace {
	constexpr const char* Sections[]
		= { "Pipeline", "Graph", "Execution", "Settings", "Textures", "FrameBuffers", "Buffers", "StartStages", "Stages", "LightPasses" };

	bool IsArraySection(const std::string& section) {
		return section == "Textures" || section == "FrameBuffers" || section == "Buffers" || section == "StartStages" || section == "Stages"
			|| section == "LightPasses";
	}
}

RenderPipelineEditor::RenderPipelineEditor() {
	properties.emplace("pipeline.path",
		Property {
		UI::ValueType::String, [this] { return Json(mPathInput); }, [this](const Json& value) { mPathInput = value.get<std::string>(); }, {} });
	properties.emplace("pipeline.status", Property { UI::ValueType::String, [this] { return Json(mStatus); }, {}, {} });
	commands.emplace("pipeline.open", Command { {}, [this](const Json&) { openPath(); } });
	commands.emplace("pipeline.reload", Command { {}, [this](const Json&) { reload(); } });
	commands.emplace("pipeline.save", Command { {}, [this](const Json&) { save(); } });
	commands.emplace("pipeline.validate", Command { {}, [this](const Json&) { validate(); } });
	commands.emplace("pipeline.undo", Command { {}, [this](const Json&) { undo(); } });
	commands.emplace("pipeline.redo", Command { {}, [this](const Json&) { redo(); } });
}

bool RenderPipelineEditor::hasDocument() const {
	return !mHistory.empty();
}

const RenderPipelineEditor::Json& RenderPipelineEditor::document() const {
	return mHistory.at(mHistoryIndex);
}

void RenderPipelineEditor::validateDocument(const Json& source) {
	mSchedule.clear();
	auto parsed = UTILS::FromJsonStr<RENDER::RenderGraphPipeline::Descriptor>(source.dump(), mPath);
	if (parsed.isErr()) {
		throw std::runtime_error(parsed.unwrapErr().text);
	}
	const auto& descriptor = parsed.unwrap();
	const auto names = [](const auto& entries, const char* kind) {
		std::set<std::string> result;
		for (const auto& entry : entries) {
			if (entry.Name.empty() || !result.insert(entry.Name).second) {
				throw std::runtime_error(std::string("Empty or duplicate ") + kind + " name: " + entry.Name);
			}
		}
		return result;
	};
	const auto textures = names(descriptor.Textures, "texture");
	const auto frameBuffers = names(descriptor.FrameBuffers, "framebuffer");
	(void)names(descriptor.Buffers, "buffer");
	(void)names(descriptor.Stages, "stage");
	(void)names(descriptor.StartStages, "startup stage");
	(void)names(descriptor.LightPasses, "light pass");
	for (const auto& frame : descriptor.FrameBuffers) {
		for (const auto& texture : frame.Textures) {
			if (!textures.contains(texture)) {
				throw std::runtime_error("Unknown texture " + texture + " in framebuffer " + frame.Name);
			}
		}
		if (!frame.Depth.empty() && !textures.contains(frame.Depth)) {
			throw std::runtime_error("Unknown depth texture " + frame.Depth + " in framebuffer " + frame.Name);
		}
	}
	const auto checkStages = [&](const auto& stages) {
		for (const auto& stage : stages) {
			if (!stage.FrameBuffer.empty() && !frameBuffers.contains(stage.FrameBuffer)) {
				throw std::runtime_error("Unknown framebuffer " + stage.FrameBuffer + " in stage " + stage.Name);
			}
		}
	};
	checkStages(descriptor.StartStages);
	checkStages(descriptor.Stages);
	for (const auto& lightPass : descriptor.LightPasses) {
		checkStages(lightPass.InitStages);
		checkStages(lightPass.CaptureStages);
		checkStages(lightPass.PrepareStages);
		checkStages(lightPass.ResolveStages);
	}
	const auto plan = RENDER::RenderGraphPipeline::compileGraph(descriptor);
	for (const auto& pass : plan.Schedule) {
		mSchedule.push_back(descriptor.Stages.at(pass.Id).Name);
	}
}

bool RenderPipelineEditor::openResource(const std::string& path) {
	try {
		auto file = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().getLiveFile(path);
		if (!file || !file->isValid()) {
			throw std::runtime_error("Cannot read " + path);
		}
		auto next = Json::parse(file->readStr());
		if (!next.is_object()) {
			throw std::runtime_error("Pipeline root must be an object");
		}
		const auto writeTime = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>().lastWriteTime(path);
		mPath = path;
		mWriteTime = writeTime;
		mPathInput = path;
		mHistory = { next };
		mHistoryIndex = 0;
		mSavedDocument = std::move(next);
		select("Pipeline");
		validate();
		if (mStatus == "Valid") {
			mStatus = "Ready";
		}
		return true;
	} catch (const std::exception& error) {
		mStatus = path + ": " + error.what();
		return false;
	}
}

void RenderPipelineEditor::openPath() {
	if (!mPathInput.empty()) {
		openResource(mPathInput);
	}
}

void RenderPipelineEditor::reload() {
	if (!mPath.empty()) {
		openResource(mPath);
	}
}

void RenderPipelineEditor::record(Json next) {
	if (!hasDocument() || next == document()) {
		return;
	}
	mHistory.resize(mHistoryIndex + 1);
	mHistory.push_back(std::move(next));
	++mHistoryIndex;
	mStatus = "Unsaved changes";
}

void RenderPipelineEditor::undo() {
	if (hasDocument() && mHistoryIndex > 0) {
		--mHistoryIndex;
		syncSelection();
		validate();
		if (mStatus == "Valid") {
			mStatus = "Ready";
		}
	}
}

void RenderPipelineEditor::redo() {
	if (hasDocument() && mHistoryIndex + 1 < mHistory.size()) {
		++mHistoryIndex;
		syncSelection();
		validate();
		if (mStatus == "Valid") {
			mStatus = "Ready";
		}
	}
}

void RenderPipelineEditor::select(const std::string& section, std::optional<size_t> index) {
	mSection = section;
	mIndex = index;
	syncSelection();
}

RenderPipelineEditor::Json* RenderPipelineEditor::selectedValue(Json& source) const {
	if (mSection == "Pipeline") {
		return &source;
	}
	if (!source.contains(mSection)) {
		return nullptr;
	}
	auto& section = source.at(mSection);
	if (!mIndex) {
		return &section;
	}
	return section.is_array() && *mIndex < section.size() ? &section[*mIndex] : nullptr;
}

const RenderPipelineEditor::Json* RenderPipelineEditor::selectedValue(const Json& source) const {
	if (mSection == "Pipeline") {
		return &source;
	}
	if (!source.contains(mSection)) {
		return nullptr;
	}
	const auto& section = source.at(mSection);
	if (!mIndex) {
		return &section;
	}
	return section.is_array() && *mIndex < section.size() ? &section[*mIndex] : nullptr;
}

void RenderPipelineEditor::syncSelection() {
	const auto* selected = hasDocument() ? selectedValue(document()) : nullptr;
	mEditText = selected ? selected->dump(2) : std::string();
}

void RenderPipelineEditor::validate() {
	if (!hasDocument()) {
		return;
	}
	try {
		validateDocument(document());
		mStatus = document() == mSavedDocument ? "Valid" : "Valid, unsaved changes";
	} catch (const std::exception& error) {
		mSchedule.clear();
		mStatus = std::string("Invalid: ") + error.what();
	}
}

void RenderPipelineEditor::save() {
	if (!hasDocument() || mPath.empty()) {
		return;
	}
	try {
		auto& files = RESOURCES::ServiceManager::Get<RESOURCES::FileSystem>();
		if (files.lastWriteTime(mPath) != mWriteTime) {
			throw std::runtime_error("File changed outside the editor; reload it before saving");
		}
		validateDocument(document());
		files.writeTextAtomic(mPath, document().dump(2)).get();
		mWriteTime = files.lastWriteTime(mPath);
		mSavedDocument = document();
		mStatus = "Saved. Graph/resource/stage changes require pipeline recreation or restart.";
	} catch (const std::exception& error) {
		mStatus = std::string("Save rejected: ") + error.what();
	}
}

void RenderPipelineEditor::drawSections() {
	if (!hasDocument()) {
		return;
	}
	for (const char* name : Sections) {
		const std::string section(name);
		if (IsArraySection(section)) {
			const auto it = document().find(section);
			if (it == document().end() || !it->is_array()) {
				continue;
			}
			if (ImGui::TreeNode(name)) {
				for (size_t index = 0; index < it->size(); ++index) {
					ImGui::PushID(static_cast<int>(index));
					const auto& item = (*it)[index];
					const auto label = item.is_object() && item.contains("Name") && item.at("Name").is_string() ? item.at("Name").get<std::string>()
																												: std::to_string(index);
					if (ImGui::Selectable(label.c_str(), mSection == section && mIndex == index)) {
						select(section, index);
					}
					ImGui::PopID();
				}
				ImGui::TreePop();
			}
		}
		else if (ImGui::Selectable(name, mSection == section && !mIndex)) {
			select(section);
		}
	}
}

void RenderPipelineEditor::drawDetails() {
	if (!hasDocument()) {
		return;
	}
	ImGui::Text("%s%s", mSection.c_str(), mIndex ? (" [" + std::to_string(*mIndex) + "]").c_str() : "");
	const auto* selected = selectedValue(document());
	if (!selected) {
		ImGui::TextUnformatted("Section is absent in this document");
		return;
	}
	if (mSection == "Pipeline") {
		ImGui::TextUnformatted("Edit the complete JSON document. Other selections edit one section or item.");
	}
	const float buttonHeight = ImGui::GetFrameHeightWithSpacing() * 2.0f;
	ImGui::InputTextMultiline("##pipeline_json", &mEditText, ImVec2(-1, -buttonHeight));
	if (ImGui::Button("Apply JSON")) {
		try {
			auto replacement = Json::parse(mEditText);
			auto next = document();
			if (auto* destination = selectedValue(next)) {
				*destination = std::move(replacement);
			}
			if (!next.is_object()) {
				throw std::runtime_error("Pipeline root must be an object");
			}
			record(std::move(next));
			validate();
		} catch (const std::exception& error) {
			mStatus = std::string("Edit rejected: ") + error.what();
		}
	}
	if (mIndex && IsArraySection(mSection)) {
		const auto move = [this](size_t destination) {
			auto next = document();
			auto& items = next.at(mSection);
			std::swap(items[*mIndex], items[destination]);
			record(std::move(next));
			select(mSection, destination);
			validate();
		};
		ImGui::SameLine();
		if (ImGui::Button("Up") && *mIndex > 0) {
			move(*mIndex - 1);
		}
		ImGui::SameLine();
		if (ImGui::Button("Down") && *mIndex + 1 < document().at(mSection).size()) {
			move(*mIndex + 1);
		}
		ImGui::SameLine();
		if (ImGui::Button("Duplicate")) {
			auto next = document();
			auto duplicate = next.at(mSection).at(*mIndex);
			if (duplicate.is_object() && duplicate.contains("Name") && duplicate.at("Name").is_string()) {
				duplicate["Name"] = duplicate.at("Name").get<std::string>() + "Copy";
			}
			next.at(mSection).push_back(std::move(duplicate));
			const auto index = next.at(mSection).size() - 1;
			record(std::move(next));
			select(mSection, index);
			validate();
		}
		ImGui::SameLine();
		if (ImGui::Button("Remove")) {
			auto next = document();
			next.at(mSection).erase(next.at(mSection).begin() + static_cast<Json::difference_type>(*mIndex));
			record(std::move(next));
			select(mSection);
			validate();
		}
	}
}

void RenderPipelineEditor::drawSchedule() {
	ImGui::TextUnformatted("Compiled pass order");
	for (size_t index = 0; index < mSchedule.size(); ++index) {
		ImGui::Text("%zu. %s", index + 1, mSchedule[index].c_str());
	}
}
}
#endif
