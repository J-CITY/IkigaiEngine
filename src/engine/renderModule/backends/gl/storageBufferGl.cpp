#include "storageBufferGl.h"
#ifdef OPENGL_BACKEND
#include <renderModule/backends/graphicsWrapper.hpp>

unsigned IKIGAI::RENDER::StorageBufferGl::bindingTarget() {
#if !defined(USING_GLES) && !defined(__APPLE__)
	return GLEW_VERSION_4_3 ? GL_SHADER_STORAGE_BUFFER : GL_UNIFORM_BUFFER;
#elif defined(IKIGAI_GL_HAS_SSBO)
	return GL_SHADER_STORAGE_BUFFER;
#elif defined(GL_UNIFORM_BUFFER)
	return GL_UNIFORM_BUFFER;
#else
	return 0;
#endif
}

IKIGAI::RENDER::StorageBufferGl::StorageBufferGl(const void* data, size_t sz, size_t stride, BufferUsage usage)
	: StorageBufferInterface(sz, stride)
	, mUsage(usage) {
	const auto target = bindingTarget();
	if (!target) {
		return;
	}
	glGenBuffers(1, &mId);
	if (mSizeByte > 0 || data) {
		StorageBufferGl::setData(data, sz, stride);
	}
}

IKIGAI::RENDER::StorageBufferGl::~StorageBufferGl() {
	if (mId) {
		glDeleteBuffers(1, &mId);
	}
}

void IKIGAI::RENDER::StorageBufferGl::setData(const void* data, size_t sz, size_t stride) {
	requireOwnerThread();
	const auto target = bindingTarget();
	if (!target || !mId) {
		return;
	}
	glBindBuffer(target, mId);
	mSize = sz;
	mStride = stride;
	mSizeByte = sz * stride;
	glBufferData(target, static_cast<GLsizeiptr>(mSizeByte), data, GL_DYNAMIC_DRAW);
#if IKIGAI_ENABLE_MEMORY_TRACKING
	TrackBufferMemoryGl(mMemory, target, mId, PROFILER::GpuResourceKind::StorageBuffer);
#endif
	glBindBuffer(target, 0);
}

void IKIGAI::RENDER::StorageBufferGl::setSubData(const void* data, size_t sz, size_t offset) {
	requireOwnerThread();
	const auto target = bindingTarget();
	if (!target || !mId) {
		return;
	}
	glBindBuffer(target, mId);
	glBufferSubData(target, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(sz), data);
	glBindBuffer(target, 0);
}

IKIGAI::RENDER::StorageBufferGl::Id IKIGAI::RENDER::StorageBufferGl::getId() const {
	return mId;
}

//void ShaderStorageBufferGl::bind(unsigned val) {
//#ifndef USING_GLES
//	mBindId = val;
//	glBindBufferBase(GL_SHADER_STORAGE_BUFFER, val, mId);
//#endif
//}
//
//void ShaderStorageBufferGl::unbind() {
//#ifndef USING_GLES
//	glBindBufferBase(GL_SHADER_STORAGE_BUFFER, mBindId, 0);
//#endif
//}

#endif
