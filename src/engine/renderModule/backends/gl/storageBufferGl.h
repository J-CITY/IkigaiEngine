#pragma once
#include "gpuMemoryGl.h"
#ifdef OPENGL_BACKEND
#include "renderModule/backends/interface/gpuFeatures.h"
#include "renderModule/backends/interface/storageBufferInterface.h"
namespace IKIGAI::RENDER {
class StorageBufferGl : public StorageBufferInterface {
public:
	using Id = unsigned;

	StorageBufferGl(const void* data, size_t sz, size_t stride, BufferUsage usage = BufferUsage::STORAGE);
	BufferUsage usage() const {
		return mUsage;
	}
	template <class T>
	StorageBufferGl(const std::vector<T>& vertices)
		: StorageBufferGl((void*)vertices.data(), vertices.size(), sizeof(T)) { }
	~StorageBufferGl() override;
	void setData(const void* data, size_t sz, size_t stride) override;
	void setSubData(const void* data, size_t sz, size_t offset) override;

	void bind() override { };
	void unbind() override { };

	Id getId() const;
	static unsigned bindingTarget();

private:
	Id mId = 0;
	BufferUsage mUsage = BufferUsage::STORAGE;
#if IKIGAI_ENABLE_MEMORY_TRACKING
	PROFILER::GpuAllocationToken mMemory;
#endif
	Id mBindId = 0;
};
}
#endif
