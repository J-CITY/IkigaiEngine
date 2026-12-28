#pragma once
#include <chrono>
#include <memory>

#include "core.h"
#include "mathModule/math.h"
#include <utilsModule/ref.h>

namespace IKIGAI::CHEATS {
class CheatRender;
}
namespace IKIGAI {
namespace CORE {
	class App {
	public:
		explicit App(const PlatformStartup& platform, const std::string& initialScene = {});
		~App();
		void run();
		bool runMainLoop();
		[[nodiscard]] bool isRunning() const;
		void preUpdate(std::chrono::duration<double> dt);
		void update(std::chrono::duration<double> dt);
		void postUpdate(std::chrono::duration<double> dt);
		UTILS::Ref<Core> getCore();

	protected:
#if USE_CHEATS
		// The view host in Core may retain callbacks into the registry until shutdown.
		std::unique_ptr<CHEATS::CheatRender> mCheats {};
#endif
		Core core;
		GameModule mGame {};
		std::chrono::duration<double> m_fixedTimeAccumulator {};
		bool mPlayPausedAtFrameStart = false;
		bool mPlayStepThisFrame = false;
		bool mEditorViewportMode = false;
		bool mToggleEditorViewportMode = false;
		MATH::Vector2i mEditorViewportSize { 800, 600 };

	private:
		struct RenderTransformStaging;
		std::unique_ptr<RenderTransformStaging> mRenderTransformStaging;
	};
}
}
