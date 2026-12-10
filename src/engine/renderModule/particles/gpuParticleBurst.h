#pragma once
#include "particleModule/particles.h"
#include <optional>

namespace IKIGAI::RENDER {
class Renderer;
class TextureInterface;

// One world-space ballistic burst. Positions are reconstructed from its birth transform and fixed-step age.
class GpuParticleBurst {
public:
	static std::optional<GpuParticleBurst> create(const PARTICLES::Definition& definition, uint64_t seed, std::string& reason);
	void tick(double dt, const MATH::Matrix4f& transform);
	void restart(uint64_t seed);
	void stop(bool clear);
	void play();
	void pause();
	void resume();
	bool isComplete() const;
	bool isAlive() const;
	void prepare(Renderer& renderer);
	void draw(Renderer& renderer, const MATH::Matrix4f& view, const MATH::Matrix4f& projection, const std::shared_ptr<TextureInterface>& texture,
		const std::string& piece) const;
	MATH::Vector3f origin() const;

private:
	struct Program;
	struct Buffers;
	std::shared_ptr<const Program> mProgram = {};
	std::shared_ptr<Buffers> mBuffers = {};
	PARTICLES::State mState = PARTICLES::State::Playing;
	PARTICLES::State mResume = PARTICLES::State::Playing;
	MATH::Matrix4f mBirthTransform = MATH::Matrix4f::Identity;
	double mAccumulator = 0;
	uint64_t mTick = 0;
	uint64_t mNextCycle = 0;
	uint64_t mBirthTick = 0;
	uint64_t mSeed = 1;
	uint32_t mBurstKey = 0;
	float mLastLifetime = 0;
	bool mDirty = true;
};
}
