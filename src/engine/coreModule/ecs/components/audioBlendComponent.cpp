#include "audioBlendComponent.h"
#include "audioComponent.h"
#include "coreModule/ecs/componentCatalog.h"
namespace IKIGAI::ECS {
namespace {
	const bool registered = ComponentCatalog::enroll<AudioBlendComponent>();
}
AudioBlendComponent::AudioBlendComponent(UTILS::Ref<Object> owner)
	: AudioBlendComponent(owner, Descriptor {}) { }
AudioBlendComponent::AudioBlendComponent(UTILS::Ref<Object> owner, const ComponentBase::Descriptor& descriptor)
	: ComponentBase(owner)
	, mSettings(static_cast<const Descriptor&>(descriptor))
	, mBlend(mSettings.Parameters, mSettings.Layers) {
	__NAME__ = GetComponentName<AudioBlendComponent>();
}
void AudioBlendComponent::onStart() {
	mSources.clear();
	for (const auto& layer : mSettings.Layers) {
		auto source = layer.source.empty() ? obj->shared_from_this() : obj->findUniqueChild(layer.source);
		if (!source || !source->getComponent<AudioComponent>()) {
			throw std::invalid_argument("Missing audio layer: " + layer.source);
		}
		mSources.emplace_back(source);
	}
	onLateUpdate({});
}
void AudioBlendComponent::onLateUpdate(std::chrono::duration<double> dt) {
	mBlend.advance(dt.count());
	for (size_t i = 0; i < mSources.size(); ++i) {
		if (auto child = mSources[i].lock()) {
			if (auto audio = child->getComponent<AudioComponent>(); audio && audio->res) {
				const auto mix = mBlend.mix(i);
				if (mix.gain != audio->res->gain || mix.pitch != audio->res->pitch) {
					AUDIO::AudioManagerAL::GetInstance().setModulation(*audio->res, mix.gain, mix.pitch);
				}
			}
		}
	}
}
}
