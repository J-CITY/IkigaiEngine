#pragma once
#include "editorWindow.h"
#ifdef USE_EDITOR
#include "taskModule/backgroundTicket.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
namespace IKIGAI::EDITOR {
class MenuBar : public EditorWindow {
public:
	virtual ~MenuBar() override = default;
	void draw() override;

private:
	bool mParticlesOpen = false;
	bool mRayTracingAvailable = false;
	void updateDemoAvailability(bool opened);
	std::vector<bool> mAvailable {};
	std::shared_ptr<std::vector<bool>> mPending {};
	std::optional<TASK::BackgroundTicket> mScan {};
	std::optional<uint64_t> mContentGeneration {};
};
}

#endif
