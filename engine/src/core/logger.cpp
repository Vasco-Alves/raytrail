#include "raytrail/core/logger.hpp"
#include "raytrail/core/events.hpp"

namespace raytrail::logger {

	void info(const std::string& msg) {
		raytrail::get_event_bus().publish<raytrail::events::LogEvent>(msg, LogLevel::Info);
	}

	void warn(const std::string& msg) {
		raytrail::get_event_bus().publish<raytrail::events::LogEvent>(msg, LogLevel::Warning);
	}

	void error(const std::string& msg) {
		raytrail::get_event_bus().publish<raytrail::events::LogEvent>(msg, LogLevel::Error);
	}

} // namespace raytrail::logger