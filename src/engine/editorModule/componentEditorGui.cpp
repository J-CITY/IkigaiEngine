#ifdef USE_EDITOR
#include "componentEditorHooks.h"
#include "coreModule/gui/components/flexItemComponent.h"
#include "coreModule/gui/components/flexLayoutComponent.h"
#include "coreModule/gui/components/guiBindingComponent.h"
#include "coreModule/gui/components/guiComboBoxComponent.h"
#include "coreModule/gui/components/guiLocalizedTextComponent.h"
#include "coreModule/gui/components/guiSelectionComponent.h"
#include "coreModule/gui/components/guiStyleComponent.h"
#include "coreModule/gui/components/guiTextInputComponent.h"
#include "coreModule/gui/components/guiWidgetComponents.h"
#include "coreModule/gui/components/spriteComponent.h"
#include "coreModule/gui/components/vectorComponents.h"

namespace IKIGAI::EDITOR::detail {
void registerGuiComponentEditors(ComponentEditorRegistry& registry) {
	addComponentEditorHooks<ECS::FlexLayoutComponent, ECS::FlexItemComponent>(registry);
	addComponentEditorHooks<ECS::GuiBindingComponent, ECS::GuiThemeComponent, ECS::GuiStyleComponent>(registry);
	addComponentEditorHooks<ECS::GuiLocaleComponent, ECS::GuiLocalizedTextComponent, ECS::GuiSelectionComponent>(registry);
	addComponentEditorHooks<ECS::RootGuiComponent, ECS::SpriteComponent, ECS::SpriteAnimateComponent, ECS::SpriteParticleComponent,
		ECS::LabelComponent, ECS::SpineComponent, ECS::InteractionComponent, ECS::ClipComponent, ECS::ScrollComponent, ECS::LayoutComponent,
		ECS::SdfTextComponent, ECS::VectorShapeComponent, ECS::VectorPathComponent, ECS::VectorCanvasComponent>(registry);
	addComponentEditorHooks<ECS::CheckboxComponent, ECS::SliderComponent, ECS::ProgressBarComponent, ECS::LoadingSpinnerComponent,
		ECS::ScrollViewComponent, ECS::GuiTextInputComponent, ECS::GuiComboBoxComponent>(registry);
}
}
#endif
