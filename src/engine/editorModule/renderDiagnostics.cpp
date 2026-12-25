#include "renderDiagnostics.h"
#if defined(USE_EDITOR) && USE_JSON_VIEWS && !defined(OCULUS)
#include "imgui.h"
#include "imguiViewsModule/viewHost.h"
#include "renderModule/backends/interface/driverInterface.h"
#include "renderModule/backends/interface/frameBufferInterface.h"
#include "renderModule/backends/interface/textureInterface.h"
#include "renderModule/gameRenderer.h"
#include "resourceModule/serviceManager.h"
#include <algorithm>
#include <deque>
#include <magic_enum.hpp>

namespace IKIGAI::EDITOR {
namespace {
	using namespace RENDER;
	constexpr auto inspectorPath = "/ui/windows/render-pass-inspector.json";
	constexpr auto debuggerPath = "/ui/windows/frame-debugger.json";

	GameRenderer* activeRenderer() {
		if (!RESOURCES::ServiceManager::Check<GameRendererInterface>()) {
			return nullptr;
		}
		return dynamic_cast<GameRenderer*>(&RESOURCES::ServiceManager::Get<GameRendererInterface>());
	}

	const char* queueName(GRAPH::Queue queue) {
		return queue == GRAPH::Queue::ASYNC_COMPUTE ? "Async compute" : "Graphics";
	}
	const char* eventStatus(const RenderPassEvent& event) {
		return event.Status == PassExecutionStatus::Executed ? "Executed" : "Skipped";
	}

	std::string passStatus(const RenderPassInspectionSnapshot& frame, size_t index) {
		if (frame.Passes[index].Culled) {
			return "Culled";
		}
		size_t executed = 0;
		size_t skipped = 0;
		for (const auto& event : frame.Events) {
			if (event.Pass == index) {
				event.Status == PassExecutionStatus::Executed ? ++executed : ++skipped;
			}
		}
		if (executed && skipped) {
			return std::to_string(executed) + " executed / " + std::to_string(skipped) + " skipped";
		}
		if (executed) {
			return "Executed";
		}
		return skipped ? "Skipped" : "Not invoked";
	}

	void drawPassInfo(const RenderPassSnapshot& pass) {
		ImGui::TextWrapped("%s / %s", pass.Group.c_str(), pass.Name.c_str());
		const auto content = magic_enum::enum_name(pass.Content);
		ImGui::Text("Draw type: %.*s", static_cast<int>(content.size()), content.data());
		if (pass.GraphPass) {
			ImGui::Text("Pass ID: %zu", *pass.GraphPass);
		}
		if (pass.ScheduleIndex) {
			ImGui::Text("Schedule position: %zu", *pass.ScheduleIndex);
			ImGui::Text("Planned queue: %s", queueName(pass.PlannedQueue));
			ImGui::Text("Planned compute wait: %s", pass.WaitForCompute ? "Yes" : "No");
		}
		else if (pass.Culled) {
			ImGui::TextDisabled("Culled by the render graph compiler.");
		}
		else {
			ImGui::TextDisabled("Outside the per-frame graph schedule.");
		}
		if (!pass.BarrierResources.empty()) {
			ImGui::SeparatorText("Planned barriers");
			for (const auto& name : pass.BarrierResources) {
				ImGui::BulletText("%s", name.c_str());
			}
		}
	}
	std::string frameLabel(const RenderPassInspectionSnapshot& frame) {
		return "Frame " + std::to_string(frame.Frame) + " | " + frame.Backend + " | " + (frame.ExplicitGraph ? "Explicit graph" : "Stage order")
			+ (frame.Pipeline.empty() ? "" : " | " + frame.Pipeline);
	}

	void drawImage(const std::shared_ptr<TextureInterface>& texture) {
		if (!texture || !texture->getWidth() || !texture->getHeight()) {
			ImGui::TextDisabled("Texture unavailable.");
			return;
		}
		if (texture->getType() != TextureType::TEXTURE_2D && texture->getType() != TextureType::DEPTH) {
			ImGui::TextDisabled("Preview requires a 2D texture.");
			return;
		}
		const auto format = texture->getFormat();
		if (format == PixelFormat::R32_INT || format == PixelFormat::RG32_INT || format == PixelFormat::RGB32_INT
			|| format == PixelFormat::RGBA32_INT) {
			ImGui::TextDisabled("Integer texture sampling is unavailable in ImGui.");
			return;
		}
		const float width = std::min(500.f, ImGui::GetContentRegionAvail().x);
		if (width <= 0.f) {
			return;
		}
		ImGui::Text("Live texture: %zu x %zu", texture->getWidth(), texture->getHeight());
		try {
			const auto id = texture->getImguiId();
			if (!id) {
				ImGui::TextDisabled("Backend preview unavailable.");
				return;
			}
			const bool flip = DriverInterface::settings.backend == RenderSettings::Backend::OPENGL;
			ImGui::Image(reinterpret_cast<ImTextureID>(id), { width, width * texture->getHeight() / texture->getWidth() },
				flip ? ImVec2 { 0, 1 } : ImVec2 { 0, 0 }, flip ? ImVec2 { 1, 0 } : ImVec2 { 1, 1 });
		} catch (const std::exception& error) {
			ImGui::TextWrapped("Preview unavailable: %s", error.what());
		}
	}

	class DiagnosticsController final : public UI::Controller {
	public:
		DiagnosticsController() {
			using UI::Json;
			properties.emplace("passes.status",
				Property { UI::ValueType::String,
				[this] { return Json(mLive ? frameLabel(*mLive) : "Waiting for a rendered scene with a camera..."); }, {}, {} });
			properties.emplace("frame.status",
				Property { UI::ValueType::String,
				[this] {
					if (const auto* renderer = activeRenderer(); renderer && renderer->frameCapturePending()) {
						return Json(mCaptured ? frameLabel(*mCaptured) + " | Next capture pending" : "Waiting for next rendered scene frame...");
					}
					return Json(mCaptured ? frameLabel(*mCaptured) : "Capture a frame to inspect CPU recording events.");
				},
				{}, {} });
			properties.emplace("frame.canCapture",
				Property { UI::ValueType::Boolean,
				[] {
					const auto* renderer = activeRenderer();
					return Json(renderer && !renderer->frameCapturePending());
				},
				{}, {} });
			commands.emplace("frame.capture", Command { {}, [](const Json&) {
														   if (auto* renderer = activeRenderer()) {
															   renderer->requestFrameCapture();
														   }
													   } });
		}

		void beginFrame() {
			const auto current = ImGui::GetFrameCount();
			const auto retention = static_cast<int>(DriverInterface::settings.framesInFlight) + 2;
			while (!mPreviewTextures.empty() && current - mPreviewTextures.front().first > retention) {
				mPreviewTextures.pop_front();
			}
		}

		void refresh() {
			auto* game = activeRenderer();
			auto live = game ? game->latestPassInspection() : nullptr;
			if (!live || !mLive || live->PipelineRevision != mLive->PipelineRevision || live->Pipeline != mLive->Pipeline) {
				mSelectedPass = 0;
				mSelectedOutput = 0;
			}
			mLive = std::move(live);
			auto captured = game ? game->capturedFrame() : nullptr;
			if (captured != mCaptured) {
				mSelectedEvent = 0;
			}
			mCaptured = std::move(captured);
		}

		void drawPassList() {
			if (!mLive) {
				return;
			}
			ImGui::SeparatorText("Passes");
			for (size_t i = 0; i < mLive->Passes.size(); ++i) {
				const auto& pass = mLive->Passes[i];
				ImGui::PushID(static_cast<int>(i));
				const auto label = pass.Name + "  [" + passStatus(*mLive, i) + "]";
				if (ImGui::Selectable(label.c_str(), mSelectedPass == i)) {
					mSelectedPass = i;
					mSelectedOutput = 0;
				}
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("%s", pass.Group.c_str());
				}
				ImGui::PopID();
			}
		}

		void drawPassDetails() {
			if (!mLive || mSelectedPass >= mLive->Passes.size()) {
				return;
			}
			const auto& pass = mLive->Passes[mSelectedPass];
			drawPassInfo(pass);
			ImGui::SeparatorText("Last frame execution");
			ImGui::Text("Status: %s", passStatus(*mLive, mSelectedPass).c_str());
			for (const auto& event : mLive->Events) {
				if (event.Pass == mSelectedPass) {
					ImGui::TextWrapped(
						"%s | %s%s%s", eventStatus(event), queueName(event.Queue), event.Detail.empty() ? "" : " | ", event.Detail.c_str());
				}
			}
			auto* game = activeRenderer();
			if (!game || game->pipelineRevision() != mLive->PipelineRevision) {
				ImGui::TextDisabled("Active pipeline changed. Waiting for new execution data.");
				return;
			}
			if (pass.Group == "StartStages" && passStatus(*mLive, mSelectedPass) == "Not invoked") {
				ImGui::TextDisabled("Start stages run during pipeline initialization.");
			}
			ImGui::SeparatorText("GPU timing");
			const auto profile = game->gpuProfile();
			const auto measurements = std::ranges::find(profile.Stages, pass.Name, &PROFILER::GpuStageTiming::Name);
			const auto duplicate = std::ranges::count(mLive->Passes, pass.Name, &RenderPassSnapshot::Name) > 1;
			const auto async = std::ranges::any_of(
				mLive->Events, [&](const auto& event) { return event.Pass == mSelectedPass && event.Queue == GRAPH::Queue::ASYNC_COMPUTE; });
			if (async) {
				ImGui::TextDisabled("Async queue timing unavailable.");
			}
			else if (duplicate) {
				ImGui::TextDisabled("Timing unavailable: multiple stages share this name.");
			}
			else if (!profile.Supported) {
				ImGui::TextDisabled("Timestamp queries unavailable on this backend.");
			}
			else if (!profile.Enabled) {
				ImGui::TextDisabled("Enable GPU profiling in Render Graph Editor.");
			}
			else if (measurements == profile.Stages.end() || !measurements->Samples) {
				ImGui::TextDisabled("No timing samples available yet.");
			}
			else {
				ImGui::Text(
					"Profile mean: %.3f ms (%llu samples)", measurements->MeanMilliseconds, static_cast<unsigned long long>(measurements->Samples));
				ImGui::TextDisabled("Aggregate samples by name since profiler reset.");
			}
			drawOutputs(*game, pass);
		}

		void drawEventList() {
			if (!mCaptured) {
				return;
			}
			ImGui::SeparatorText("CPU recording events");
			for (size_t i = 0; i < mCaptured->Events.size(); ++i) {
				const auto& event = mCaptured->Events[i];
				const auto& pass = mCaptured->Passes[event.Pass];
				ImGui::PushID(static_cast<int>(i));
				const std::string label = std::to_string(i) + "  " + pass.Name + "  [" + eventStatus(event) + "]";
				if (ImGui::Selectable(label.c_str(), mSelectedEvent == i)) {
					mSelectedEvent = i;
				}
				ImGui::PopID();
			}
		}

		void drawEventDetails() {
			if (!mCaptured || mSelectedEvent >= mCaptured->Events.size()) {
				return;
			}
			const auto& event = mCaptured->Events[mSelectedEvent];
			const auto& pass = mCaptured->Passes[event.Pass];
			ImGui::Text("Event %zu of %zu", mSelectedEvent + 1, mCaptured->Events.size());
			ImGui::TextWrapped("Scene: %s", mCaptured->Scene.c_str());
			drawPassInfo(pass);
			ImGui::SeparatorText("Execution event");
			ImGui::Text("Status: %s", eventStatus(event));
			ImGui::Text("Recording queue: %s", queueName(event.Queue));
			if (!event.Detail.empty()) {
				ImGui::TextWrapped("%s", event.Detail.c_str());
			}
			ImGui::SeparatorText("Declared outputs");
			for (const auto& output : pass.Outputs) {
				ImGui::BulletText("%s", output.c_str());
			}
			if (pass.PresentationOutput) {
				ImGui::BulletText("Presentation target");
			}
			ImGui::TextDisabled("GPU timings and pixels are unavailable in CPU capture.");
		}

	private:
		void preview(const std::shared_ptr<TextureInterface>& texture) {
			// UI commands are recorded before scene submission. Hold the texture across
			// resizing, pipeline replacement and delayed presentation.
			if (texture) {
				mPreviewTextures.emplace_back(ImGui::GetFrameCount(), texture);
			}
			drawImage(texture);
		}

		void drawOutputs(GameRenderer& game, const RenderPassSnapshot& pass) {
			ImGui::SeparatorText("Live outputs");
			const auto count = pass.Outputs.size() + static_cast<size_t>(pass.PresentationOutput);
			if (!count) {
				ImGui::TextDisabled("No declared texture output.");
				return;
			}
			mSelectedOutput = std::min(mSelectedOutput, count - 1);
			const auto label = [&](size_t i) { return i < pass.Outputs.size() ? pass.Outputs[i].c_str() : "Presentation target"; };
			if (ImGui::BeginCombo("Output", label(mSelectedOutput))) {
				for (size_t i = 0; i < count; ++i) {
					if (ImGui::Selectable(label(i), i == mSelectedOutput)) {
						mSelectedOutput = i;
					}
				}
				ImGui::EndCombo();
			}
			ImGui::TextDisabled("Live pixels can be updated by later passes.");
			if (mSelectedOutput == pass.Outputs.size()) {
				if (mLive->EditorViewport) {
					preview(game.getEditorViewportTexture());
				}
				else {
					ImGui::TextDisabled("Window backbuffer preview unavailable.");
				}
				return;
			}
			const auto& name = pass.Outputs[mSelectedOutput];
			const auto& pipeline = static_cast<GameRendererInterface&>(game).getCurrentPipeline();
			if (pipeline.mAliasedTextures.contains(name)) {
				ImGui::TextDisabled("Aliased pass-local resource.");
				return;
			}
			const auto& descriptor = pipeline.mDescriptor;
			if (descriptor.Graph.Enabled && std::ranges::find(descriptor.Graph.Exports, name) == descriptor.Graph.Exports.end()
				&& std::ranges::none_of(descriptor.Textures, [&](const auto& texture) { return texture.Name == name && texture.History; })) {
				ImGui::TextDisabled("Resource is not exported by the render graph.");
				return;
			}
			const auto output = pipeline.mTextures.find(name);
			if (output == pipeline.mTextures.end()) {
				ImGui::TextDisabled("Texture output unavailable (may be a buffer).");
				return;
			}
			if (!mLive->EditorViewport && std::ranges::any_of(pipeline.mStages, [&](const auto& stage) {
					const auto& framebuffer = stage->mFrameBuffer;
					return stage->mDescriptor.IncludeEditorUI && framebuffer
						&& (framebuffer->getDepth() == output->second
							|| std::ranges::find(framebuffer->getTextures(), output->second) != framebuffer->getTextures().end());
				})) {
				ImGui::TextDisabled("Texture is an active ImGui composition attachment.");
				return;
			}
			preview(output->second);
		}

		std::shared_ptr<const RenderPassInspectionSnapshot> mLive;
		std::shared_ptr<const RenderPassInspectionSnapshot> mCaptured;
		std::deque<std::pair<int, std::shared_ptr<TextureInterface>>> mPreviewTextures;
		size_t mSelectedPass = 0;
		size_t mSelectedOutput = 0;
		size_t mSelectedEvent = 0;
	};

	auto diagnosticsWidget(void (DiagnosticsController::*draw)()) {
		return [draw](const UI::Node&, UI::Controller& binding) {
			if (auto* controller = dynamic_cast<DiagnosticsController*>(&binding)) {
				(controller->*draw)();
			}
			else {
				ImGui::TextDisabled("This widget requires the render_diagnostics controller.");
			}
		};
	}
}

void RenderDiagnostics::registerViews(UI::ViewHost& host) {
	mHost = &host;
	auto controller = std::make_shared<DiagnosticsController>();
	mController = controller;
	host.store.factories["render_diagnostics"] = [controller] { return controller; };
	host.registerWidget("passes.list", diagnosticsWidget(&DiagnosticsController::drawPassList));
	host.registerWidget("passes.details", diagnosticsWidget(&DiagnosticsController::drawPassDetails));
	host.registerWidget("frame.events", diagnosticsWidget(&DiagnosticsController::drawEventList));
	host.registerWidget("frame.details", diagnosticsWidget(&DiagnosticsController::drawEventDetails));
	host.manageWindow(inspectorPath);
	host.manageWindow(debuggerPath);
}

void RenderDiagnostics::draw() {
	if (!mHost) {
		return;
	}
	if (auto* controller = dynamic_cast<DiagnosticsController*>(mController.get())) {
		controller->beginFrame();
	}
	const auto drawWindow = [&](const char* path, bool inspect) {
		const auto found = mHost->store.windows.find(path);
		if (found == mHost->store.windows.end() || !found->second.instance || !found->second.instance->open) {
			return;
		}
		if (auto* controller = dynamic_cast<DiagnosticsController*>(found->second.instance->controller.get())) {
			if (inspect) {
				if (auto* game = activeRenderer()) {
					game->requestPassInspection();
				}
			}
			controller->refresh();
		}
		mHost->drawWindow(path);
	};
	drawWindow(inspectorPath, true);
	drawWindow(debuggerPath, false);
}

void RenderDiagnostics::showPassInspector() {
	if (mHost) {
		mHost->open(inspectorPath);
	}
}

void RenderDiagnostics::showFrameDebugger() {
	if (mHost) {
		mHost->open(debuggerPath);
	}
}
}
#endif
