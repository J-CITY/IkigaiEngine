#include "decalEditor.h"
#ifdef USE_EDITOR
#include "coreModule/ecs/components/decalComponent.h"
#include <imgui.h>
#include <stdexcept>

namespace IKIGAI::EDITOR {
void DrawDecalEditor(ECS::DecalComponent& component) {
	ImGui::PushID(&component);
	auto value = component.getDescriptor();
	bool changed = ImGui::Checkbox("Enabled", &value.Enabled);
	changed |= ImGui::ColorEdit4("Linear tint and opacity", &value.Color.x);
	changed |= ImGui::DragFloat4("Atlas XYWH", &value.AtlasRect.x, .001f, 0.f, 1.f);
	const auto overrideFactor = [&](const char* label, float& factor) {
		ImGui::PushID(label);
		bool enabled = factor >= 0.f;
		if (ImGui::Checkbox(label, &enabled)) {
			factor = enabled ? .5f : -1.f;
			changed = true;
		}
		if (enabled) {
			ImGui::SameLine();
			changed |= ImGui::SliderFloat("##Value", &factor, 0.f, 1.f);
		}
		ImGui::PopID();
	};
	overrideFactor("Roughness", value.Roughness);
	overrideFactor("Metallic", value.Metallic);
	changed |= ImGui::SliderFloat("Normal strength", &value.NormalStrength, 0.f, 1.f);
	changed |= ImGui::DragFloat("Emission", &value.Emission, .05f, 0.f, 1000.f);
	changed |= ImGui::SliderFloat("Max angle", &value.MaxAngle, .1f, 90.f);
	changed |= ImGui::DragFloat("Fade distance", &value.FadeDistance, .1f, 0.f, 10000.f);
	changed |= ImGui::DragInt("Priority", &value.Priority);
	changed |= ImGui::SliderInt("Receiver channels", &value.Channels, 1, 7);
	if (changed) {
		try {
			component.setDescriptor(value);
		} catch (const std::invalid_argument& error) {
			ImGui::TextWrapped("%s", error.what());
		}
	}
	ImGui::PopID();
}
}
#endif
