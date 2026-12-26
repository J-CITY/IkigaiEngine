#include "scriptApiDomains.h"

#include "coreModule/ecs/object.h"
#include "networkModule/messageSession.h"
#include "networkModule/networkRuntime.h"
#include "sceneModule/scene.h"
#include "utilsModule/serviceManager.h"
#include <bit>
#include <cmath>
#include <span>
#include <unordered_map>

namespace IKIGAI::SCRIPTING {
namespace {
	using Target = std::shared_ptr<ECS::Object>;
	using Bytes = std::vector<uint8_t>;
	constexpr size_t MaxPayload = 1100;

	// ScriptApiValue has no portable array type. On the wire we keep the order of fields:
	// 0 followed by a finite little-endian float32, 1 followed by a uint16 length and bytes.
	struct Message {
		NETWORK::MessageSession session;
		Bytes output {};
		bool valid = true;
		std::vector<float> numbers {};
		std::vector<std::string> strings {};

		explicit Message(NETWORK::NetworkRuntime& runtime)
			: session(runtime) { }

		bool decode(std::span<const uint8_t> data) {
			numbers.clear();
			strings.clear();
			while (!data.empty()) {
				if (data.front() == 0 && data.size() >= 5) {
					uint32_t bits = 0;
					for (unsigned i = 0; i < 4; ++i) {
						bits |= uint32_t(data[i + 1]) << (8 * i);
					}
					const float value = std::bit_cast<float>(bits);
					if (!std::isfinite(value)) {
						return false;
					}
					numbers.push_back(value);
					data = data.subspan(5);
				}
				else if (data.front() == 1 && data.size() >= 3) {
					const size_t size = data[1] | (data[2] << 8);
					if (size > data.size() - 3) {
						return false;
					}
					strings.emplace_back(reinterpret_cast<const char*>(data.data() + 3), size);
					data = data.subspan(size + 3);
				}
				else {
					return false;
				}
			}
			return true;
		}
	};

	// Both script runtimes and object disposal run on the scene thread. Never call a VM from the I/O thread.
	using Sessions = std::unordered_map<ECS::Object*, Message>;
	Sessions& sessions() {
		static Sessions objects;
		[[maybe_unused]] static const auto listener = ECS::Object::destroyedEvent.add([](ECS::Object& object) { objects.erase(&object); });
		return objects;
	}

	Message* find(const Target& owner) {
		auto& map = sessions();
		const auto it = map.find(owner.get());
		return it == map.end() ? nullptr : &it->second;
	}

	void close(Target owner) {
		sessions().erase(owner.get());
	}

	Message* open(const Target& owner, int port) {
		auto& object = RequireScriptTarget(owner);
		auto* scene = object.getScene();
		if (!scene || scene->isAuthoring() || port <= 0 || port > UINT16_MAX || !UTILS::ServiceManager::Check<NETWORK::NetworkRuntime>()) {
			return nullptr;
		}
		close(owner);
		return &sessions().try_emplace(&object, UTILS::ServiceManager::Get<NETWORK::NetworkRuntime>()).first->second;
	}

	bool host(Target owner, int port, int capacity) {
		auto* message = open(owner, port);
		return message && message->session.host(static_cast<uint16_t>(port), capacity);
	}

	bool join(Target owner, const std::string& address, int port) {
		auto* message = open(owner, port);
		return message && message->session.join(address, static_cast<uint16_t>(port));
	}

	void poll(Target owner) {
		if (auto* message = find(owner)) {
			message->session.poll();
		}
	}

	bool writeNumber(Target owner, float number) {
		auto* message = find(owner);
		if (!message || !message->valid) {
			return false;
		}
		if (message->output.size() + 5 > MaxPayload) {
			message->valid = false;
			return false;
		}
		message->output.push_back(0);
		const auto bits = std::bit_cast<uint32_t>(number);
		for (unsigned i = 0; i < 4; ++i) {
			message->output.push_back(static_cast<uint8_t>(bits >> (8 * i)));
		}
		return true;
	}

	bool writeString(Target owner, const std::string& text) {
		auto* message = find(owner);
		if (!message || !message->valid) {
			return false;
		}
		auto& bytes = message->output;
		if (bytes.size() + 3 + text.size() > MaxPayload) {
			message->valid = false;
			return false;
		}
		bytes.push_back(1);
		bytes.push_back(static_cast<uint8_t>(text.size()));
		bytes.push_back(static_cast<uint8_t>(text.size() >> 8));
		bytes.insert(bytes.end(), text.begin(), text.end());
		return true;
	}

	bool send(Target owner, int peer) {
		auto* message = find(owner);
		if (!message) {
			return false;
		}
		Bytes bytes;
		bytes.swap(message->output);
		// An overflow discards the entire message, never a valid-looking prefix.
		return std::exchange(message->valid, true) && !bytes.empty() && message->session.send(peer, std::move(bytes));
	}

	int receive(Target owner) {
		if (auto* message = find(owner)) {
			int sender = -1;
			Bytes bytes;
			while (message->session.receive(sender, bytes)) {
				if (message->decode(bytes)) {
					return sender;
				}
			}
			message->numbers.clear();
			message->strings.clear();
		}
		return -1;
	}
}

void RegisterNetworkScriptApi(UTILS::ReflectionManager& reflection) {
	RegisterScriptFunction(reflection, "NetHost", &host, { "owner", "port", "capacity" });
	RegisterScriptFunction(reflection, "NetJoin", &join, { "owner", "address", "port" });
	RegisterScriptFunction(reflection, "NetClose", &close, { "owner" });
	RegisterScriptFunction(reflection, "NetPoll", &poll, { "owner" });
	RegisterScriptFunction(
		reflection, "NetStatus",
		+[](Target owner) -> std::string {
			const auto* m = find(owner);
			return m ? m->session.status() : "CLOSED";
		},
		{ "owner" }, true);
	RegisterScriptFunction(
		reflection, "NetLocalId",
		+[](Target owner) {
			const auto* m = find(owner);
			return m ? m->session.localId() : -1;
		},
		{ "owner" }, true);
	RegisterScriptFunction(
		reflection, "NetPeerActive",
		+[](Target owner, int peer) {
			const auto* m = find(owner);
			return m && m->session.peerActive(peer);
		},
		{ "owner", "peer" }, true);
	RegisterScriptFunction(reflection, "NetWriteNumber", &writeNumber, { "owner", "value" });
	RegisterScriptFunction(reflection, "NetWriteString", &writeString, { "owner", "value" });
	RegisterScriptFunction(reflection, "NetSend", &send, { "owner", "peer" });
	RegisterScriptFunction(reflection, "NetReceive", &receive, { "owner" });
	RegisterScriptFunction(
		reflection, "NetNumberCount",
		+[](Target owner) {
			const auto* m = find(owner);
			return m ? static_cast<int>(m->numbers.size()) : 0;
		},
		{ "owner" }, true);
	RegisterScriptFunction(
		reflection, "NetStringCount",
		+[](Target owner) {
			const auto* m = find(owner);
			return m ? static_cast<int>(m->strings.size()) : 0;
		},
		{ "owner" }, true);
	RegisterScriptFunction(
		reflection, "NetReadNumber",
		+[](Target owner, int index) {
			const auto* m = find(owner);
			return m && static_cast<size_t>(index) < m->numbers.size() ? m->numbers[index] : 0.f;
		},
		{ "owner", "index" }, true);
	RegisterScriptFunction(
		reflection, "NetReadString",
		+[](Target owner, int index) -> std::string {
			const auto* m = find(owner);
			return m && static_cast<size_t>(index) < m->strings.size() ? m->strings[index] : std::string {};
		},
		{ "owner", "index" }, true);
}
}
