#ifdef USE_EDITOR
#include "componentEditorHooks.h"
#include "coreModule/ecs/components/camera2DComponent.h"
#include "coreModule/ecs/components/light2DComponent.h"
#include "coreModule/ecs/components/nineSliceComponent.h"
#include "coreModule/ecs/components/parallaxLayerComponent.h"
#include "coreModule/ecs/components/shadowOccluder2DComponent.h"
#include "coreModule/ecs/components/sprite2DComponent.h"
#include "coreModule/ecs/components/tileMapComponent.h"

#include "coreModule/ecs/components/audioBlendComponent.h"
#include "coreModule/ecs/components/audioComponent.h"
#include "coreModule/ecs/components/reverbZoneComponent.h"
#include "coreModule/ecs/components/speechComponent.h"
#if USE_AI
#include "coreModule/ecs/components/behaviorTreeComponent.h"
#include "coreModule/ecs/components/blackboardComponent.h"
#include "coreModule/ecs/components/navMeshComponent.h"
#include "coreModule/ecs/components/navObstacleComponent.h"
#include "coreModule/ecs/components/perceptionComponent.h"
#include "coreModule/ecs/components/steeringComponent.h"
#include "coreModule/ecs/components/stimulusComponent.h"
#endif
#include "coreModule/ecs/components/directionalSpriteAnimationComponent.h"
#include "coreModule/ecs/components/directionalSpriteComponent.h"
#include "coreModule/ecs/components/inputComponent.h"
#include "coreModule/ecs/components/logicComponent.h"
#include "coreModule/ecs/components/propertyAnimationComponent.h"
#include "coreModule/ecs/components/spineDirectionalComponent.h"
#include "coreModule/ecs/components/variableContextComponent.h"
#if USE_IKIGAI_SCRIPT
#include "coreModule/ecs/components/ikigaiScriptComponent.h"
#endif
#if USE_LUA
#include "coreModule/ecs/components/scriptComponent.h"
#endif

namespace IKIGAI::EDITOR::detail {
void registerGameplayComponentEditors(ComponentEditorRegistry& registry) {
	addComponentEditorHooks<ECS::DirectionalSpriteComponent, ECS::DirectionalSpriteAnimationComponent>(registry);
	addComponentEditorHooks<ECS::SpineDirectionalComponent>(registry);
	addComponentEditorHooks<ECS::Sprite2DComponent, ECS::Camera2DComponent, ECS::ParallaxLayerComponent, ECS::NineSliceComponent,
		ECS::Light2DComponent, ECS::ShadowOccluder2DComponent, ECS::TileMapComponent>(registry);
	addComponentEditorHooks<ECS::AudioBlendComponent, ECS::ReverbZoneComponent, ECS::SpeechComponent>(registry);
	addComponentEditorHooks<ECS::AudioComponent, ECS::AudioListenerComponent,
#if USE_AI
		ECS::BehaviorTreeComponent, ECS::BlackboardComponent, ECS::NavMeshComponent, ECS::NavObstacleComponent, ECS::StimulusComponent,
		ECS::PerceptionComponent, ECS::SteeringComponent,
#endif
		ECS::InputComponent, ECS::LogicComponent, ECS::PropertyAnimationComponent, ECS::VariableContextComponent>(registry);
#if USE_IKIGAI_SCRIPT
	addComponentEditorHooks<ECS::IkigaiScriptComponent>(registry);
#endif
#if USE_LUA
	addComponentEditorHooks<ECS::ScriptComponent>(registry);
#endif
}
}
#endif
