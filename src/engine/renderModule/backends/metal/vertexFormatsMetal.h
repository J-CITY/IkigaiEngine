#pragma once
#ifdef METAL_BACKEND
#include "../interface/vertexLayout.h"
#include <Metal/Metal.h>
namespace IKIGAI::RENDER {
inline MTLVertexFormat ToMetalVertexFormat(VertexFormat format) {
	static constexpr MTLVertexFormat formats[] = { MTLVertexFormatFloat, MTLVertexFormatFloat2, MTLVertexFormatFloat3, MTLVertexFormatFloat4,
		MTLVertexFormatInt, MTLVertexFormatInt2, MTLVertexFormatInt3, MTLVertexFormatInt4, MTLVertexFormatUInt, MTLVertexFormatUInt2,
		MTLVertexFormatUInt3, MTLVertexFormatUInt4, MTLVertexFormatUChar4Normalized, MTLVertexFormatChar4Normalized };
	GetVertexFormatInfo(format);
	return formats[static_cast<unsigned>(format)];
}
}
#endif
