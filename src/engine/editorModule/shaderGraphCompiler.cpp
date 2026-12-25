#include "shaderGraph.h"
#ifdef USE_EDITOR
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace IKIGAI::EDITOR::SHADER_GRAPH {
namespace {
	constexpr std::string_view cameraBlock = R"glsl(
layout(std140,set=0,binding=0) uniform EngineUBO {
    mat4 View; mat4 Projection; vec3 ViewPos; float Time;
    vec2 ViewportSize; float FPS; int FrameCount;
} engine_UBO;
layout(std140,set=0,binding=3) uniform FrameData {
    mat4 InvViewProjection; mat4 PreviousViewProjection; mat4 PreviousModel;
    vec4 CameraParams; vec4 FrameState;
} engine_Frame;
)glsl";

	// Scene and preview both provide these portable mesh attributes and engine blocks.
	std::string vertexShader() {
		return "#version 450\n" + std::string(cameraBlock) + R"glsl(
layout(location=0) in vec3 Position;
layout(location=1) in vec2 Texcoord;
layout(location=2) in vec3 Normal;
layout(location=3) in vec3 Tangent;
layout(location=4) in vec3 Bitangent;
layout(location=5) in ivec4 BoneIds;
layout(location=6) in vec4 Weights;
layout(std140,set=0,binding=2) uniform Bones { int use; mat4 bones[128]; } engine_Bones;
layout(std140,set=0,binding=10) uniform PreviousBones { int use; mat4 bones[128]; } engine_PreviousBones;
layout(push_constant) uniform Model { mat4 model; } engine_Model;
layout(location=0) out vec2 UV;
layout(location=1) out vec3 World;
layout(location=2) out mat3 TBN;
layout(location=5) out vec4 PreviousClip;
mat4 skinMatrix(bool previous) {
    if (previous ? engine_PreviousBones.use == 0 : engine_Bones.use == 0) return mat4(1.0);
    mat4 skin=mat4(0.0);
    float sum=0.0;
    for (int i=0; i<4; ++i) {
        if (BoneIds[i]>=0 && BoneIds[i]<128 && Weights[i]>0.0) {
            mat4 bone=previous ? engine_PreviousBones.bones[BoneIds[i]] : engine_Bones.bones[BoneIds[i]];
            skin+=bone*Weights[i]; sum+=Weights[i];
        }
    }
    return sum<1e-5 ? mat4(1.0) : skin/sum;
}
void main() {
    mat4 model=engine_Model.model*skinMatrix(false);
    vec4 world=model*vec4(Position,1.0);
    World=world.xyz;
    UV=Texcoord;
    mat3 normalMatrix=transpose(inverse(mat3(model)));
    TBN=mat3(normalize(normalMatrix*Tangent),normalize(normalMatrix*Bitangent),normalize(normalMatrix*Normal));
    PreviousClip=engine_Frame.PreviousViewProjection*engine_Frame.PreviousModel*skinMatrix(true)*vec4(Position,1.0);
    gl_Position=engine_UBO.Projection*engine_UBO.View*world;
}
)glsl";
	}

	std::string glslType(ValueType type) {
		switch (type) {
		case ValueType::Float:
			return "float";
		case ValueType::Vec2:
			return "vec2";
		case ValueType::Vec3:
			return "vec3";
		case ValueType::Vec4:
			return "vec4";
		case ValueType::Texture2D:
			return "sampler2D";
		}
		return {};
	}

	std::string floatLiteral(float value) {
		std::ostringstream out;
		out.imbue(std::locale::classic());
		out << std::scientific << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
		return out.str();
	}

	std::string literal(const Node& node) {
		const auto& value = node.value;
		if (node.type == ValueType::Float) {
			return floatLiteral(value.x);
		}
		std::string expression = glslType(node.type) + "(" + floatLiteral(value.x) + "," + floatLiteral(value.y);
		if (node.type == ValueType::Vec3 || node.type == ValueType::Vec4) {
			expression += "," + floatLiteral(value.z);
		}
		if (node.type == ValueType::Vec4) {
			expression += "," + floatLiteral(value.w);
		}
		return expression + ")";
	}

	std::string converted(const std::string& source, ValueType from, ValueType to) {
		if (from == to) {
			return source;
		}
		if (from == ValueType::Float) {
			return glslType(to) + "(" + source + ")";
		}
		if (to == ValueType::Vec3) {
			return "(" + source + ").xyz";
		}
		return "vec4(" + source + ",1.0)";
	}

	bool validIdentifier(std::string_view value) {
		const auto letter = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); };
		return !value.empty() && letter(value.front()) && value.find("__") == std::string_view::npos
			&& std::ranges::all_of(value, [&](char ch) { return letter(ch) || ch == '_' || (ch >= '0' && ch <= '9'); });
	}

	bool isOutput(NodeKind kind) {
		return kind == NodeKind::UnlitOutput || kind == NodeKind::PbrOutput;
	}
	bool hasNumericValue(NodeKind kind) {
		return kind == NodeKind::Constant || kind == NodeKind::Parameter;
	}

	bool finite(const MATH::Vector4f& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
	}

	RENDER::MaterialResource::UniformType uniformDefault(const Node& node) {
		const auto& value = node.value;
		switch (node.type) {
		case ValueType::Float:
			return value.x;
		case ValueType::Vec2:
			return MATH::Vector2f { value.x, value.y };
		case ValueType::Vec3:
			return MATH::Vector3f { value.x, value.y, value.z };
		case ValueType::Vec4:
			return value;
		case ValueType::Texture2D:
			return node.texture.empty() ? std::string("/textures/render-smoke/white.texture") : node.texture;
		}
		return 0.f;
	}

	struct CodeSection {
		struct Entry {
			uint32_t nodeId;
			std::string code;
		};
		std::vector<Entry> entries;

		void appendTo(std::string& target, std::map<uint32_t, uint32_t>& lineNodes) const {
			auto line = static_cast<uint32_t>(std::ranges::count(target, '\n') + 1);
			for (const auto& entry : entries) {
				target += "// Node " + std::to_string(entry.nodeId) + "\n";
				++line;
				for (const auto ch : entry.code) {
					if (ch == '\n') {
						lineNodes.emplace(line++, entry.nodeId);
					}
				}
				target += entry.code;
			}
		}
	};

	struct Build {
		const Graph& graph;
		CompileResult result;
		std::unordered_map<uint32_t, const Node*> nodes;
		std::map<std::pair<uint32_t, uint32_t>, const Link*> edges;
		std::unordered_set<uint32_t> generated;
		std::unordered_map<uint32_t, std::string> expressions;
		CodeSection uniforms;
		CodeSection samplers;
		CodeSection body;
		// Preserve the engine bindings, including previous bones, within the first 16 slots.
		static constexpr unsigned samplerBindings[] = { 5, 6, 7, 8, 9, 11, 12, 13 };
		unsigned samplerCount = 0;
		const Node* output = nullptr;

		void error(uint32_t id, std::string message) {
			result.diagnostics.push_back({ id, std::move(message) });
		}

		bool validate() {
			if (graph.version != 1) {
				error(0, "Unsupported shader graph version");
			}
			std::unordered_set<std::string> parameterNames;
			for (const auto& node : graph.nodes) {
				if (node.id == 0 || !nodes.emplace(node.id, &node).second) {
					error(node.id, "Invalid or duplicate node ID");
				}
				if (name(node.kind) == "Unknown" || name(node.type) == "Unknown") {
					error(node.id, "Unknown node kind or value type");
				}
				if (!std::isfinite(node.x) || !std::isfinite(node.y)) {
					error(node.id, "Node layout must use finite coordinates");
				}
				if (hasNumericValue(node.kind) && node.type != ValueType::Texture2D && !finite(node.value)) {
					error(node.id, "Value must be finite");
				}
				if ((node.kind == NodeKind::Constant || node.kind == NodeKind::Add || node.kind == NodeKind::Multiply)
					&& node.type == ValueType::Texture2D) {
					error(node.id, "This node requires a numeric type");
				}
				if (node.kind == NodeKind::Parameter && (!validIdentifier(node.name) || !parameterNames.insert(node.name).second)) {
					error(node.id, "Parameter names must be unique GLSL-style identifiers");
				}
				if (isOutput(node.kind)) {
					if (output) {
						error(node.id, "A graph requires exactly one output node");
					}
					else {
						output = &node;
					}
				}
			}
			if (!output) {
				error(0, "Graph has no output node");
			}
			Graph connected { graph.version, graph.nodes, {} };
			for (const auto& link : graph.links) {
				std::string reason;
				if (!canConnect(connected, link, reason)) {
					error(link.toNode, reason);
				}
				else {
					connected.links.push_back(link);
					edges.emplace(std::pair { link.toNode, link.toPort }, &link);
				}
			}
			return result.diagnostics.empty();
		}

		std::string input(const Node& node, uint32_t port, std::string fallback = {}) {
			const auto edge = edges.find({ node.id, port });
			if (edge == edges.end()) {
				if (fallback.empty()) {
					error(node.id, "Missing required input " + std::to_string(port));
				}
				return fallback;
			}
			const auto& source = *nodes.at(edge->second->fromNode);
			generate(source);
			const auto from = outputs(source).front().type;
			const auto targetPorts = inputs(node);
			const auto to = std::ranges::find(targetPorts, port, &Port::id)->type;
			return converted(expressions.at(source.id), from, to);
		}

		void generate(const Node& node) {
			if (!generated.insert(node.id).second) {
				return;
			}
			const std::string variable = "node_" + std::to_string(node.id);
			std::string expression;
			switch (node.kind) {
			case NodeKind::Constant:
				expression = literal(node);
				break;
			case NodeKind::Parameter: {
				const std::string parameter = "sg_" + node.name;
				if (node.type == ValueType::Texture2D) {
					if (samplerCount >= std::size(samplerBindings)) {
						error(node.id, "Shader graph supports up to eight connected texture parameters");
						expressions.emplace(node.id, parameter);
						return;
					}
					samplers.entries.push_back({ node.id,
						"layout(set=0,binding=" + std::to_string(samplerBindings[samplerCount++]) + ") uniform sampler2D " + parameter + ";\n" });
					result.material.Uniforms.emplace(parameter, uniformDefault(node));
					expressions.emplace(node.id, parameter);
					return;
				}
				uniforms.entries.push_back({ node.id, "    " + glslType(node.type) + " " + parameter + ";\n" });
				result.material.Uniforms.emplace("data_UBO" + parameter, uniformDefault(node));
				expression = "data_UBO." + parameter;
				break;
			}
			case NodeKind::UV:
				expression = "UV";
				break;
			case NodeKind::SampleTexture: {
				const auto texture = input(node, 1);
				const auto uv = input(node, 2, "UV");
				expression = "texture(" + texture + "," + uv + ")";
				break;
			}
			case NodeKind::ExtractR:
				expression = "(" + input(node, 1) + ").r";
				break;
			case NodeKind::ExtractG:
				expression = "(" + input(node, 1) + ").g";
				break;
			case NodeKind::ExtractB:
				expression = "(" + input(node, 1) + ").b";
				break;
			case NodeKind::ExtractA:
				expression = "(" + input(node, 1) + ").a";
				break;
			case NodeKind::UnpackNormal:
				// PBR Output applies the mesh TBN basis and normalizes the result.
				expression = "(" + input(node, 1) + ") * 2.0 - 1.0";
				break;
			case NodeKind::Add:
			case NodeKind::Multiply: {
				const auto left = input(node, 1);
				const auto right = input(node, 2);
				expression = left + (node.kind == NodeKind::Add ? " + " : " * ") + right;
				break;
			}
			default:
				return;
			}
			body.entries.push_back({ node.id, "    " + glslType(outputs(node).front().type) + " " + variable + " = " + expression + ";\n" });
			expressions.emplace(node.id, variable);
		}

		CompileResult build() {
			if (!validate()) {
				return std::move(result);
			}
			const bool pbr = output->kind == NodeKind::PbrOutput;
			const auto color = input(*output, 1, "vec4(1.0)");
			std::string fragment = "#version 450\n" + std::string(cameraBlock) + R"glsl(
layout(location=0) in vec2 UV;
layout(location=1) in vec3 World;
layout(location=2) in mat3 TBN;
layout(location=5) in vec4 PreviousClip;
)glsl";
			std::string ending;
			if (pbr) {
				const auto metallic = input(*output, 2, "0.0");
				const auto roughness = input(*output, 3, "0.5");
				const auto normal = input(*output, 4, "vec3(0.0,0.0,1.0)");
				fragment += R"glsl(
layout(location=0) out vec4 VelocityOut;
layout(location=1) out vec4 NormalOut;
layout(location=2) out vec4 AlbedoOut;
layout(location=3) out vec4 RoughOut;
)glsl";
				ending = "    vec4 base = " + color
					+ ";\n"
					  "    if (base.a < 0.5) discard;\n"
					  "    vec3 tangentNormal = "
					+ normal
					+ ";\n"
					  "    vec3 n = TBN*tangentNormal;\n"
					  "    n = dot(n,n)>1e-8 ? normalize(n) : normalize(TBN[2]);\n"
					  "    if (!gl_FrontFacing) n = -n;\n"
					  "    NormalOut = vec4(n,1.0);\n"
					  "    AlbedoOut = vec4(base.rgb,clamp("
					+ metallic
					+ ",0.0,1.0));\n"
					  "    RoughOut = vec4(clamp("
					+ roughness
					+ ",0.04,1.0),1.0,-(engine_UBO.View*vec4(World,1.0)).z,1.0);\n"
					  "    vec2 previous=PreviousClip.xy/max(abs(PreviousClip.w),1e-5)*sign(PreviousClip.w)*0.5+0.5;\n"
					  "    previous.y=mix(previous.y,1.0-previous.y,engine_Frame.CameraParams.w);\n"
					  "    VelocityOut=vec4(engine_Frame.FrameState.x>0.5 ? "
					  "gl_FragCoord.xy/engine_UBO.ViewportSize-previous-engine_Frame.FrameState.zw : vec2(0.0),0.0,1.0);\n";
			}
			else {
				fragment += "layout(location=0) out vec4 ColorOut;\n";
				ending = "    ColorOut = " + color + ";\n";
			}
			if (!result.diagnostics.empty()) {
				return std::move(result);
			}
			if (!uniforms.entries.empty()) {
				fragment += "layout(std140,set=0,binding=4) uniform GraphParameters {\n";
				uniforms.appendTo(fragment, result.fragmentNodeLines);
				fragment += "} data_UBO;\n";
			}
			samplers.appendTo(fragment, result.fragmentNodeLines);
			fragment += "void main() {\n";
			body.entries.push_back({ output->id, std::move(ending) });
			body.appendTo(fragment, result.fragmentNodeLines);
			fragment += "}\n";
			result.vertexSource = vertexShader();
			result.fragmentSource = std::move(fragment);
			result.material.IsDeferred = pbr;
			result.material.UseSurfaceGeometryShader = pbr;
			return std::move(result);
		}
	};
}

CompileResult compile(const Graph& graph) {
	return Build { graph }.build();
}
}
#endif
