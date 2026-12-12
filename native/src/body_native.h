#pragma once
#include <godot_cpp/classes/ref_counted.hpp>

// Home of the motion search (step 4). For now it only proves that the extension loads.
class BodyNative : public godot::RefCounted {
	GDCLASS(BodyNative, godot::RefCounted)

protected:
	static void _bind_methods();

public:
	int get_version() const { return 1; }
};
