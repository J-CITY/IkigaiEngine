#include "destructionRuntime.h"
#include "destructibleDefinition.h"
#include "fractureHierarchy.h"
#include "physicsModule/physicWorld.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace IKIGAI::DESTRUCTION {
namespace {
	std::size_t reservationBytes(const FractureMesh& mesh, unsigned maximumTriangles, bool concave) {
		// Includes source/output/cooked hulls, seams, cap and clipping scratch.
		// Concave work caps total output triangles and total convex child triangles across the whole result.
		const auto scratchFactor = concave ? 48 : 16;
		return meshBytes(mesh) + std::size_t(maximumTriangles) * 3 * (sizeof(FractureVertex) + 64) * scratchFactor;
	}
}
void RuntimeSettings::validate() const {
	if (!MaximumPendingPerObject || MaximumPendingPerObject > 1024 || !MaximumResults || MaximumResults > 4096 || !MaximumJobs || MaximumJobs > 16
		|| !MaximumOperationsPerFrame || MaximumOperationsPerFrame > 1024 || MaximumBodies < 2 || MaximumBodies > 1048576
		|| MaximumWorkingBytes < 65536 || MaximumWorkingBytes > std::size_t(1024) * 1024 * 1024 || MaximumGpuBytes < 65536
		|| MaximumGpuBytes > std::size_t(1024) * 1024 * 1024 || MaximumUploadBytesPerFrame < 65536 || MaximumUploadBytesPerFrame > MaximumGpuBytes
		|| !std::isfinite(MaximumMainThreadMilliseconds) || MaximumMainThreadMilliseconds <= 0 || MaximumMainThreadMilliseconds > 100
		|| !std::isfinite(ImpactCooldown) || ImpactCooldown < 0) {
		throw std::invalid_argument("Invalid scene Destruction runtime budgets");
	}
}
const char* requestStageName(RequestStage stage) {
	switch (stage) {
	case RequestStage::Queued:
		return "Queued";
	case RequestStage::Slicing:
		return "Slicing";
	case RequestStage::Cooking:
		return "Cooking";
	case RequestStage::Upload:
		return "Upload";
	case RequestStage::Ready:
		return "Ready";
	case RequestStage::Completed:
		return "Completed";
	}
	return "Unknown";
}
FractureJob::FractureJob(std::shared_ptr<FractureBudget> account, std::size_t reservation)
	: budget(std::move(account))
	, reservedBytes(reservation) {
	budget->bytes.fetch_add(reservedBytes);
	budget->jobs.fetch_add(1);
}
FractureJob::~FractureJob() {
	budget->bytes.fetch_sub(reservedBytes);
	budget->jobs.fetch_sub(1);
}
std::string FractureJob::errorMessage() const {
	switch (completion.Outcome) {
	case TASK::BackgroundOutcome::Rejected:
		return TASK::backgroundRejectionMessage(completion.Rejection);
	case TASK::BackgroundOutcome::Failed:
		if (completion.Exception) {
			try {
				std::rethrow_exception(completion.Exception);
			} catch (const std::exception& error) {
				return error.what();
			} catch (...) { }
		}
		return "Fracture preparation failed";
	case TASK::BackgroundOutcome::Cancelled:
		return "Fracture preparation cancelled";
	case TASK::BackgroundOutcome::Succeeded:
		return result.error;
	}
	return {};
}
struct DestructionRuntime::Library {
	struct Build {
		std::shared_ptr<const DestructibleDefinition> definition {};
		FractureHierarchy tree {};
		std::atomic<bool> cancelled { false };
		std::atomic<bool> ready { false };
		bool success = false;
	};
	unsigned depth = 0;
	std::size_t capacity = 0;
	std::map<const DestructibleDefinition*, std::pair<std::weak_ptr<const DestructibleDefinition>, FractureHierarchy>> entries {};
	std::deque<std::weak_ptr<const DestructibleDefinition>> pending {};
	std::shared_ptr<Build> active {};
	~Library() {
		if (active) {
			active->cancelled.store(true);
		}
	}
};
void DestructionRuntime::updateDebris(PHYSICS::PhysicWorld& world, std::span<const std::uint64_t> bodies, float dt) {
	const auto gravity = world.settings.gravity;
	// A render frame can span several physics ticks. Retain first contacts
	// until presentation and cap the queue even if no consumer is attached.
	if (landingSpeed > 0 && !bodies.empty()) {
		for (const auto& impact : world.impacts()) {
			if (landings.size() >= 64) {
				break;
			}
			if (impact.closingSpeed < landingSpeed || std::abs(impact.normal.y) < .65f) {
				continue;
			}
			const auto top = impact.normal.y > 0 ? impact.bodyB : impact.bodyA;
			const auto* lower = world.body(impact.normal.y > 0 ? impact.bodyA : impact.bodyB);
			if (lower && lower->type == PHYSICS::BodyType::Static && std::ranges::find(bodies, top) != bodies.end()) {
				landings.push_back(impact);
			}
		}
	}
	if (!stabilizeDebris || bodies.empty() || gravity.squareMagnitude() < 1e-8f) {
		mRestingDebris.clear();
		return;
	}
	// Contacts describe the last substep. An impact earlier in the tick is
	// insufficient evidence of support because the fragment may have bounced.
	const auto up = gravity * (-1.f / gravity.magnitude());
	std::map<PHYSICS::Id, PHYSICS::Id> supports {};
	for (const auto& contact : world.contacts()) {
		const auto* a = static_cast<const PHYSICS::Body*>(contact.body[0]);
		const auto* b = static_cast<const PHYSICS::Body*>(contact.body[1]);
		if (a->type == b->type) {
			continue;
		}
		const bool aStatic = a->type == PHYSICS::BodyType::Static;
		const auto* support = aStatic ? a : b;
		const auto* fragment = aStatic ? b : a;
		// The contact solver uses a B-to-A normal. Walls and ceilings cannot support debris.
		if (contact.contactNormal.dot(up) * (aStatic ? -1.f : 1.f) > .65f && support->getVelocity().squareMagnitude() < 1e-8f
			&& support->getRotation().squareMagnitude() < 1e-8f) {
			supports.try_emplace(fragment->id, support->id);
		}
	}
	std::erase_if(mRestingDebris, [&](const auto& entry) { return !world.body(entry.first); });
	for (const auto id : bodies) {
		auto* body = world.body(id);
		if (!body || body->type != PHYSICS::BodyType::Dynamic || !body->getCanSleep()) {
			mRestingDebris.erase(id);
			continue;
		}
		if (!body->getAwake() && world.settings.isolateStaticContacts) {
			// Sleeping bodies stop submitting static pairs. Check the support
			// handle and its local frame instead of repeating narrow phase.
			const auto found = mRestingDebris.find(id);
			if (found != mRestingDebris.end() && found->second.sleeping) {
				const auto& rest = found->second;
				const auto* base = world.body(rest.support);
				if (base && base->type == PHYSICS::BodyType::Static && (base->mask & body->layer) && (body->mask & base->layer)
					&& (base->getPointInWorldSpace(rest.position) - body->getPosition()).squareMagnitude() < 1.e-8f) {
					continue;
				}
			}
		}
		const auto support = supports.find(id);
		if (support == supports.end()) {
			mRestingDebris.erase(id);
			if (!body->getAwake()) {
				body->setAwake(true);
			}
			continue;
		}
		auto& rest = mRestingDebris[id];
		const auto velocity = body->getVelocity();
		const auto spin = body->getRotation();
		if (!rest.support || rest.sleeping || (body->getPosition() - rest.position).squareMagnitude() > .01f || velocity.squareMagnitude() > .64f
			|| spin.squareMagnitude() > 9.f) {
			rest = { support->second, body->getPosition() };
			continue;
		}
		// A resting slab can alternate between two adjacent bearing surfaces.
		rest.support = support->second;
		rest.duration += dt;
		// Damp residual solver motion only after remaining within 10 cm of a
		// contact for a sustained period. Keep the dynamic body and wake graph.
		if (rest.duration >= .2f && body->getAwake()) {
			const float damping = std::exp(-20.f * dt);
			body->setVelocity(velocity * damping);
			body->setRotation(spin * damping);
			if (rest.duration >= .5f && velocity.squareMagnitude() < .0625f && spin.squareMagnitude() < .25f) {
				body->setAwake(false);
			}
		}
		rest.sleeping = !body->getAwake();
		if (rest.sleeping) {
			rest.position = world.body(rest.support)->getPointInLocalSpace(body->getPosition());
		}
	}
}
void DestructionRuntime::configurePrefracture(unsigned depth, unsigned memoryMiB) {
	if (depth > 4 || memoryMiB > 256) {
		throw std::invalid_argument("Invalid prefracture limits");
	}
	const std::size_t capacity = std::size_t(memoryMiB) * 1024 * 1024;
	if (mLibrary && mLibrary->depth == depth && mLibrary->capacity == capacity) {
		return;
	}
	mLibrary.reset();
	statistics.hierarchyBytes = 0;
	statistics.hierarchyNodes = 0;
	discoverPrefracture = depth && capacity;
	if (discoverPrefracture) {
		mLibrary = std::make_unique<Library>();
		mLibrary->capacity = capacity;
		mLibrary->depth = depth;
	}
}
void DestructionRuntime::queuePrefracture(const std::shared_ptr<const DestructibleDefinition>& definition) {
	if (!mLibrary || !definition || statistics.hierarchyBytes >= mLibrary->capacity) {
		return;
	}
	auto& entry = mLibrary->entries[definition.get()];
	if (!entry.first.expired()) {
		return;
	}
	// Reloaded assets get a new definition. Never reuse data by path alone.
	statistics.hierarchyBytes -= entry.second.bytes;
	statistics.hierarchyNodes -= static_cast<unsigned>(entry.second.cuts.size());
	entry = { definition, {} };
	mLibrary->pending.emplace_back(definition);
}
void DestructionRuntime::advancePrefracture(const RuntimeSettings& settings) {
	discoverPrefracture = false;
	if (!mLibrary) {
		return;
	}
	auto& library = *mLibrary;
	if (library.active) {
		if (!library.active->ready.load(std::memory_order_acquire)) {
			return;
		}
		auto build = std::move(library.active);
		if (build->success) {
			statistics.hierarchyBytes += build->tree.bytes;
			statistics.hierarchyNodes += static_cast<unsigned>(build->tree.cuts.size());
			library.entries.at(build->definition.get()).second = std::move(build->tree);
		}
	}
	if (library.pending.empty() || budget->jobs.load() || statistics.hierarchyBytes >= library.capacity) {
		return;
	}
	auto definition = library.pending.front().lock();
	library.pending.pop_front();
	if (!definition) {
		return;
	}
	const auto triangles = definition->settings.MaximumTriangles;
	const bool concave = definition->concave.has_value();
	if (admission(definition->mesh, triangles, settings, concave) != Admission::Ready) {
		return;
	}
	const auto capacity = library.capacity - statistics.hierarchyBytes;
	const auto depth = library.depth;
	// One speculative worker at a time. Hold the normal scratch reservation
	// through completion, with a separate cap for persistent geometry.
	auto scratch = std::make_shared<FractureJob>(budget, reservationBytes(definition->mesh, triangles, concave));
	auto build = std::make_shared<Library::Build>();
	build->definition = std::move(definition);
	mExecutor(
		[build, capacity, depth](std::stop_token token) {
			const std::stop_callback stop(token, [&] { build->cancelled.store(true); });
			build->tree = prepareHierarchy(*build->definition, depth, capacity, build->cancelled);
		},
		[build, scratch](const TASK::BackgroundResult& result) {
			build->success = result.Outcome == TASK::BackgroundOutcome::Succeeded && !build->cancelled.load();
			build->ready.store(true, std::memory_order_release);
		});
	library.active = std::move(build);
}
DestructionRuntime::DestructionRuntime(Executor executor)
	: mExecutor(std::move(executor)) {
	if (!mExecutor) {
		throw std::invalid_argument("Destruction requires a CPU executor");
	}
}
DestructionRuntime::~DestructionRuntime() {
	for (auto& weak : mJobs) {
		if (auto job = weak.lock()) {
			job->cancelled.store(true);
		}
	}
}
DestructionRuntime::Admission DestructionRuntime::admission(
	const FractureMesh& mesh, unsigned maximumTriangles, const RuntimeSettings& settings, bool concave) const {
	const auto reservation = reservationBytes(mesh, maximumTriangles, concave);
	if (reservation > settings.MaximumWorkingBytes || statistics.topologyBytes > settings.MaximumWorkingBytes - reservation) {
		return Admission::ExceedsBudget;
	}
	if (budget->jobs.load() >= settings.MaximumJobs || budget->bytes.load() > settings.MaximumWorkingBytes - reservation - statistics.topologyBytes) {
		return Admission::Wait;
	}
	return Admission::Ready;
}
std::shared_ptr<FractureJob> DestructionRuntime::submit(
	FractureSnapshot snapshot, const RuntimeSettings& settings, const DestructibleDefinition* definition, std::uint32_t hierarchyNode) {
	const auto triangles = snapshot.concave ? snapshot.concave->slicing.maximumTriangles : snapshot.settings.maximumTriangles;
	if (admission(snapshot.mesh, triangles, settings, snapshot.concave.has_value()) != Admission::Ready) {
		return {};
	}
	auto job = std::make_shared<FractureJob>(budget, reservationBytes(snapshot.mesh, triangles, snapshot.concave.has_value()));
	job->snapshot = std::move(snapshot);
	std::erase_if(mJobs, [](const auto& weak) { return weak.expired(); });
	mJobs.push_back(job);
	if (definition && mLibrary && !job->snapshot.cutout) {
		const auto entry = mLibrary->entries.find(definition);
		if (entry != mLibrary->entries.end() && !entry->second.first.expired()) {
			const auto& cuts = entry->second.second.cuts;
			if (const auto prepared = cuts.find(hierarchyNode); prepared != cuts.end()) {
				// Rebind only live identity. Upload, body limits, support validation
				// and atomic replacement still follow the normal commit path.
				job->result = prepared->second;
				job->result.source = job->snapshot.piece;
				job->result.revision = job->snapshot.revision;
				job->snapshot = {};
				job->completion = { TASK::BackgroundOutcome::Succeeded, TASK::BackgroundRejection::None };
				job->stage.store(RequestStage::Cooking);
				job->done.store(true, std::memory_order_release);
				++statistics.submitted;
				++statistics.hierarchyHits;
				return job;
			}
		}
		++statistics.hierarchyMisses;
	}
	mExecutor(
		[job](std::stop_token stopToken) {
			const std::stop_callback stopCallback(stopToken, [&] { job->cancelled.store(true); });
			if (!job->cancelled.load()) {
				job->stage.store(RequestStage::Slicing);
				job->result = prepareFracture(job->snapshot, &job->cancelled, [&] { job->stage.store(RequestStage::Cooking); });
			}
		},
		[job](const TASK::BackgroundResult& completion) {
			job->completion = completion;
			switch (completion.Outcome) {
			case TASK::BackgroundOutcome::Rejected:
				job->result.status = SliceStatus::Busy;
				break;
			case TASK::BackgroundOutcome::Failed:
				job->result.status = SliceStatus::UnsupportedMesh;
				break;
			case TASK::BackgroundOutcome::Cancelled:
				job->result.status = SliceStatus::Cancelled;
				break;
			case TASK::BackgroundOutcome::Succeeded:
				if (job->cancelled.load()) {
					job->completion.Outcome = TASK::BackgroundOutcome::Cancelled;
					job->result.status = SliceStatus::Cancelled;
				}
				break;
			}
			if (job->completion.Outcome != TASK::BackgroundOutcome::Succeeded) {
				job->result.pieces.clear();
				job->stage.store(RequestStage::Completed);
			}
			job->snapshot = {};
			job->done.store(true, std::memory_order_release);
		});
	if (!job->done.load(std::memory_order_acquire) || job->completion.Outcome != TASK::BackgroundOutcome::Rejected) {
		++statistics.submitted;
	}
	return job;
}
bool DestructionRuntime::canPublish(const FractureJob& job) const {
	if (!job.done.load(std::memory_order_acquire)) {
		return false;
	}
	// Dispatch failures do not mutate the scene and can complete ahead of earlier work.
	if (job.completion.Outcome != TASK::BackgroundOutcome::Succeeded) {
		return true;
	}
	// Workers prepare in parallel, but upload and commit follow scene admission order.
	// A slow head can delay publication to a later fixed step.
	for (const auto& weak : mJobs) {
		const auto candidate = weak.lock();
		if (candidate && !candidate->cancelled.load() && candidate->stage.load() != RequestStage::Completed) {
			return candidate.get() == &job;
		}
	}
	return false;
}
bool DestructionRuntime::canFitGpuBytes(std::size_t bytes, const RuntimeSettings& settings) const {
	return bytes <= settings.MaximumGpuBytes && statistics.gpuBytes <= settings.MaximumGpuBytes - bytes
		&& statistics.gpuReservedBytes <= settings.MaximumGpuBytes - bytes - statistics.gpuBytes;
}
void DestructionRuntime::beginFrame() {
	operations = 0;
	statistics.uploadedBytes = 0;
	statistics.uploadMilliseconds = 0;
	statistics.commitMilliseconds = 0;
	statistics.mainThreadMilliseconds = 0;
	statistics.workingBytes = budget->bytes.load();
	statistics.activeJobs = budget->jobs.load();
}
}
