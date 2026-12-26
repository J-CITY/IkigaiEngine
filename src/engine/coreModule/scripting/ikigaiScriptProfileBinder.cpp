#if USE_IKIGAI_SCRIPT
#include "ikigaiScriptBinder.h"

#include "resourceModule/playerProfile.h"
#include "utilsModule/log/loggerDefine.h"
#include "utilsModule/serialization/jsonValueAdaptor.h"
#include "utilsModule/serialization/strictJsonFields.h"
#include "utilsModule/serviceManager.h"
#include <algorithm>
#include <cmath>
#include <serdepp/serde.hpp>
#include <utility>

namespace IKIGAI::SCRIPTING {
using namespace IkigaiScript;
namespace {
	using Profile = RESOURCES::PlayerProfileService;
	using Json = nlohmann::json;
	constexpr size_t MaxSlotBytes = 4 * 1024 * 1024;

	struct ProfileSlot {
		int schemaVersion = 1;
		Json data {};
		template <class Context> static void serde(Context& context, ProfileSlot& slot) {
			serde::serde_struct(context, slot)
				.field(&ProfileSlot::schemaVersion, "schemaVersion", DATA::JsonIntegerRange<> { 1, 1, "Unsupported script profile schema" })
				.field(&ProfileSlot::data, "data");
		}
	};

	// Scripts share named slots in the selected profile. Never accept a filesystem path.
	std::string SlotPath(const std::string& key) {
		if (key.empty() || key.size() > 64 || key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) {
			throw std::invalid_argument("Expected a profile key of 1-64 lowercase letters, digits, '_' or '-'");
		}
		return "scripts/slot-" + key + ".json";
	}

	template <typename T> bool ValidNumber(T number) {
		return std::isfinite(number) && std::abs(number) <= std::numeric_limits<Float>::max();
	}

	Json Encode(const ValuePtr& data) {
		switch (data->getType()) {
		case Type::Bool:
			return data->getBool();
		case Type::Int:
			return data->getInt();
		case Type::String:
			return data->getString();
		case Type::Float:
			if (ValidNumber(data->getFloat())) {
				return data->getFloat();
			}
			break;
		case Type::Array:
			if (data->getArray().getType() == Type::Float) {
				const auto& numbers = data->getArray().getStdVector<Float>();
				if (std::ranges::all_of(numbers, ValidNumber<Float>)) {
					return numbers;
				}
			}
			break;
		default:
			break;
		}
		throw std::invalid_argument("Expected a Bool, Int, String, finite Float or Float array");
	}

	ValuePtr Decode(IkigaiScriptInterpreter& vm, const Json& data, const ValuePtr& fallback) {
		switch (fallback->getType()) {
		case Type::Bool:
			if (data.is_boolean()) {
				return vm.makeValue(data.get<bool>());
			}
			break;
		case Type::Int:
			if (data.is_number_unsigned() ? std::in_range<Int>(data.get<uint64_t>())
										  : data.is_number_integer() && std::in_range<Int>(data.get<int64_t>())) {
				return vm.makeValue(data.get<Int>());
			}
			break;
		case Type::String:
			if (data.is_string()) {
				return vm.makeValue(data.get<std::string>());
			}
			break;
		case Type::Float:
			if (data.is_number_float() && ValidNumber(data.get<double>())) {
				return vm.makeValue(data.get<Float>());
			}
			break;
		case Type::Array:
			if (fallback->getArray().getType() == Type::Float && data.is_array()) {
				std::vector<Float> numbers;
				numbers.reserve(data.size());
				for (const auto& item : data) {
					if (!item.is_number() || !ValidNumber(item.get<double>())) {
						throw std::invalid_argument("Invalid Float array");
					}
					numbers.push_back(item.get<Float>());
				}
				return vm.makeValue(Array(std::move(numbers)));
			}
			break;
		default:
			break;
		}
		throw std::invalid_argument("Profile slot type differs from default value");
	}
}

void IkigaiScriptBinder::bindPlayerProfile() {
	function("PlayerProfile", "GetId", [this](const Args&) {
		return value(UTILS::ServiceManager::Check<Profile>() ? UTILS::ServiceManager::Get<Profile>().selected() : std::string {});
	});
	function("PlayerProfile", "Load", [this](const Args& args) -> V {
		if (args.size() != 2) {
			throw std::invalid_argument("PlayerProfile.Load expects a key and a default value");
		}
		try {
			const auto path = SlotPath(read<std::string>(args[0]));
			if (!UTILS::ServiceManager::Check<Profile>()) {
				return args[1];
			}
			const auto& profiles = UTILS::ServiceManager::Get<Profile>();
			if (!profiles.profile().exists("data/" + path)) {
				return args[1];
			}
			const auto bytes = profiles.loadData(path);
			if (bytes.size() > MaxSlotBytes) {
				throw std::length_error("Profile slot too large");
			}
			auto json = Json::parse(bytes);
			return Decode(vm, serde::deserialize<ProfileSlot>(json).data, args[1]);
		} catch (const std::exception& error) {
			LOG_WARNING << "PlayerProfile.Load: " << error.what();
			return args[1];
		}
	});
	function("PlayerProfile", "Save", [this](const Args& args) {
		if (args.size() != 2) {
			throw std::invalid_argument("PlayerProfile.Save expects a key and a value");
		}
		try {
			const auto path = SlotPath(read<std::string>(args[0]));
			if (!UTILS::ServiceManager::Check<Profile>()) {
				return value(false);
			}
			const auto text = serde::serialize<Json>(ProfileSlot { .data = Encode(args[1]) }).dump();
			if (text.size() > MaxSlotBytes) {
				throw std::length_error("Profile slot too large");
			}
			auto commit = UTILS::ServiceManager::Get<Profile>().saveData(path, { reinterpret_cast<const uint8_t*>(text.data()), text.size() });
			// Web completes its IndexedDB sync on the event loop. Never block it.
			if (commit.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
				commit.get();
			}
			return value(true);
		} catch (const std::exception& error) {
			LOG_WARNING << "PlayerProfile.Save: " << error.what();
			return value(false);
		}
	});
}
}
#endif
