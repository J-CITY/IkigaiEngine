#pragma once
#include "destructionRuntimeSettings.h"
#include "fracturePreparation.h"
#include "physicsModule/impactEvent.h"
#include "taskModule/backgroundTicket.h"
#include "utilsModule/serialization/jsonAdapters.h"
#include <atomic>
#include <deque>
#include <map>
#include <span>
#include <stop_token>

namespace IKIGAI::PHYSICS {
class PhysicWorld;
}

namespace IKIGAI::DESTRUCTION {
struct DestructibleDefinition;
enum class RequestStage { Queued, Slicing, Cooking, Upload, Ready, Completed };
const char* requestStageName(RequestStage stage);
struct RequestResult {
	std::uint64_t id = 0;
	std::uint64_t piece = 0;
	std::uint64_t generation = 0;
	RequestStage stage = RequestStage::Queued;
	SliceStatus status = SliceStatus::NoSplit;
	std::string error {};
	double latencyMilliseconds = 0;
	double slicingMilliseconds = 0;
	double cookingMilliseconds = 0;
};
struct RuntimeStatistics {
	std::size_t hierarchyBytes = 0;
	unsigned hierarchyNodes = 0;
	unsigned hierarchyHits = 0;
	unsigned hierarchyMisses = 0;
	std::uint64_t submitted = 0;
	std::uint64_t committed = 0;
	std::uint64_t rejected = 0;
	std::size_t workingBytes = 0;
	std::size_t topologyBytes = 0;
	std::size_t gpuBytes = 0;
	std::size_t gpuReservedBytes = 0;
	std::size_t uploadedBytes = 0;
	unsigned activeJobs = 0;
	double uploadMilliseconds = 0;
	double commitMilliseconds = 0;
	double mainThreadMilliseconds = 0;
};
struct FractureBudget {
	std::atomic<std::size_t> bytes { 0 };
	std::atomic<unsigned> jobs { 0 };
};
struct FractureJob {
	explicit FractureJob(std::shared_ptr<FractureBudget> account, std::size_t reservation);
	~FractureJob();
	std::string errorMessage() const;
	FractureSnapshot snapshot {};
	PreparedFracture result {};
	TASK::BackgroundResult completion {};
	std::atomic<RequestStage> stage { RequestStage::Queued };
	std::atomic<bool> cancelled { false };
	std::atomic<bool> done { false };
	std::shared_ptr<FractureBudget> budget {};
	std::size_t reservedBytes = 0;
};
// Bounded scene-local jobs on the engine's background executor; work owns no scene/component/world/GPU pointers.
class DestructionRuntime {
public:
	// The executor completes rejected work synchronously and accepted work exactly once.
	using Executor = std::function<void(std::function<void(std::stop_token)>, std::function<void(const TASK::BackgroundResult&)>)>;
	enum class Admission { Ready, Wait, ExceedsBudget };
	explicit DestructionRuntime(Executor executor);
	~DestructionRuntime();
	Admission admission(const FractureMesh& mesh, unsigned maximumTriangles, const RuntimeSettings& settings, bool concave = false) const;
	std::shared_ptr<FractureJob> submit(FractureSnapshot snapshot, const RuntimeSettings& settings,
		const DestructibleDefinition* definition = nullptr, std::uint32_t hierarchyNode = 0);
	void configurePrefracture(unsigned depth, unsigned memoryMiB);
	void queuePrefracture(const std::shared_ptr<const DestructibleDefinition>& definition);
	void advancePrefracture(const RuntimeSettings& settings);
	bool discoverPrefracture = false;
	bool stabilizeDebris = false;
	float landingSpeed = 0;
	std::vector<PHYSICS::ImpactEvent> landings {};
	void updateDebris(PHYSICS::PhysicWorld& world, std::span<const std::uint64_t> bodies, float dt);
	bool canPublish(const FractureJob& job) const;
	bool canFitGpuBytes(std::size_t bytes, const RuntimeSettings& settings) const;
	void beginFrame();
	std::size_t cursor = 0;
	unsigned operations = 0;
	RuntimeStatistics statistics {};
	std::shared_ptr<FractureBudget> budget = std::make_shared<FractureBudget>();

private:
	struct DebrisRest {
		std::uint64_t support = 0;
		MATH::Vector3f position {};
		float duration = 0;
		bool sleeping = false;
	};
	std::map<std::uint64_t, DebrisRest> mRestingDebris {};
	struct Library;
	std::unique_ptr<Library> mLibrary {};
	Executor mExecutor {};
	std::vector<std::weak_ptr<FractureJob>> mJobs {};
};
}
