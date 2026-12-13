#pragma once

#ifdef TOOLS_ENABLED

#include "core/object/ref_counted.h"
#include "core/os/thread_safe.h"
#include "core/variant/variant.h"

#include <atomic>

// An editor readback ticket. The device owns the native transfer resources;
// the caller owns the decision of when to publish the staged bytes.
class IndependentBufferReadback : public RefCounted {
	GDCLASS(IndependentBufferReadback, RefCounted)

	friend class RenderingDevice;

	enum class State : uint8_t {
		NEW,
		QUEUED,
		SUBMITTED,
		FAILED,
		STAGED,
		STAGED_FALLBACK,
	};

	struct Resources;
	Resources *resources = nullptr;
	const PackedByteArray data;
	PackedByteArray staged;
	std::atomic<State> state{ State::NEW };
	SafeFlag fallback;

public:
	explicit IndependentBufferReadback(const PackedByteArray &p_data) :
			data(p_data) {}

	bool try_read(PackedByteArray &r_bytes) const {
		const State current = state.load(std::memory_order_acquire);
		if (fallback.is_set() || current == State::STAGED_FALLBACK) {
			r_bytes = data;
			return true;
		}
		if (current != State::STAGED) {
			return false;
		}
		r_bytes = staged;
		return true;
	}

	// A missing device can retire the logical ticket without touching native resources.
	void use_fallback() { fallback.set(); }
};

#endif // TOOLS_ENABLED
