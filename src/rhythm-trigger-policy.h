#pragma once
#include <string_view>
// Shared optional JKPS event consumer contract (v1).
namespace mqr {
inline constexpr std::string_view noRhythmAction = "__jkps_no_action__";
inline std::string_view resolveRhythmAction(std::string_view specific, std::string_view fallback)
{
	auto chosen = specific.empty() ? fallback : specific;
	return chosen == noRhythmAction ? std::string_view{} : chosen;
}

class RhythmGate {
	int state_ = 0, mode_ = -1;

public:
	bool accept(int state, int mode, bool connected)
	{
		if (!connected || state < 1 || state > 7 || mode < -1 || mode > 3)
			return false;
		if (state == state_ && mode == mode_)
			return false;
		state_ = state;
		mode_ = mode;
		return true;
	}
	void reset()
	{
		state_ = 0;
		mode_ = -1;
	}
};
} // namespace mqr
